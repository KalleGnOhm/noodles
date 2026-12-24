/*
 * The norns window on Windows: the device drawn by the macOS port's device_skin.c, with
 * keys, knobs, mouse wheel and computer keyboard. Implements the part of
 * platform/macos/sdl_bridge.h that the screen and the scripting layer use. The arc,
 * keyboard and crow windows are in vpanes.cc; the menu bar is not ported. GRID opens the virtual
 * grid, as on the Mac: click keys, drag across them, right-click (or ctrl-click) latches.
 */
#include <SDL2/SDL_syswm.h>
#include <cairo.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <vector>
#include <shellapi.h>

#include "device_list.h"
#include "device_skin.h"
#include "event_types.h"
#include "events.h"
#include "jack_client.h"
#include "grid_mirror.h"
#include "hw_norns.h"
#include "install_win.h"
#include "remote_win.h"
#include "../../../../windows/vst3/drop_sample.h"
#include "../../../../windows/vst3/knob_menu.h"
#include "send_win.h"
#include "settings_win.h"
#include <string>
#include "sdl_bridge.h"
#include "vgrid_skin.h"
#include "skin_theme.h"
#include "../../../../windows/vst3/knob_strip.h"
#include "../../../../windows/vst3/remote_protocol.h"
#include <dwmapi.h>
#include "vgrid_win.h"
#include "vpanes.h"
#include "window_keys.h"

static SDL_Window *the_window;
static cairo_surface_t *canvas, *oled;
static SDL_Surface *canvas_sdl;
static skin_geom_t geom;
static skin_state_t skin;
static window_keys_t keys;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t done_cond = PTHREAD_COND_INITIALIZER;
static Uint32 create_event, frame_event, show_event;
static SDL_Window *created;
static bool create_done;

// a screen frame is on its way to the window thread (under lock)
static bool frame_pending = false;

// oled_only: the rest of the device is still on the canvas from the last full draw. drawing all
// of it for every frame takes longer than a busy script's frame time: the frames then pile up,
// the clicks wait behind them and windows calls the window frozen
// a control shown from outside (the plugin turns a knob a hundred times a second): drawn once
// when what is waiting has been read, or the turns would queue behind the drawing
static bool stale;
static Uint32 drawn_at;

//--- the 16 CC knobs under the controls, as the plugin has them (the window thread). a turn is
// the same MIDI on "virtual" (lua/core/menu.lua), so PMAP and HARD work as they do there

static int knobs_open;           // shown after a click on the arrow in the corner
static double knobs[16];         // 0-1
static std::string knob_names[16];
static int drag_knob = -1;
static double knob_at;
static int knob_y;
static uint64_t names_at = ~0ull;
static Uint32 names_event;

// the strip's place: under the controls, centred with them
static double strip_scale(int w, int h, double *ox) {
    const double sx = (double)w / knob_strip::kWidth;
    const double sy = (double)h / (knobs_open ? knob_strip::kHeight : knob_strip::kSkin);
    const double s = sx < sy ? sx : sy;
    if (ox) *ox = (w - knob_strip::kWidth * s) / 2;
    return s;
}

// a mouse position in the strip's units
static void strip_point(int x, int y, float *u, float *v) {
    int w = 0, h = 0;
    SDL_GetWindowSize(the_window, &w, &h);
    double ox;
    const double s = strip_scale(w, h, &ox);
    *u = (float)((x - ox) / s);
    *v = (float)(y / s);
}

static void draw_strip(cairo_t *cr, int w, int h) {
    double ox;
    const double s = strip_scale(w, h, &ox);
    cairo_save(cr);
    cairo_rectangle(cr, 0, knob_strip::kSkin * s, w, h - knob_strip::kSkin * s);
    cairo_clip(cr);
    flat_rgb(cr, FLAT_BG, 1);
    cairo_paint(cr);
    cairo_translate(cr, ox, 0);
    cairo_scale(cr, s, s);
    for (int k = 0; k < 16; k++) knob_strip::knob(cr, k, knobs[k], knob_names[k]);
    cairo_restore(cr);
}

// what the plugin's and the module's windows draw from. apart from drawing our own window, which
// is too slow to set the pace of a knob turning in theirs
static void share_state(void) {
    skin_state_t shared = skin;
    shared.toast = NULL;
    remote_state(&shared, sizeof(shared), skin_style());
}

// what is on the canvas, to draw no more than has changed: all of it takes tens of ms, a knob a few
static struct {
    bool drawn, open;
    int style;
    skin_state_t st;
    double knobs[16];
    std::string names[16];
} shown;

// true if all that differs from the canvas is how far E1-E3 and VOLUME are turned (black look)
static bool only_turned(void) {
    if (!shown.drawn || !skin_out_knob() || skin.toast || shown.style != skin_style() || shown.open != knobs_open) {
        return false;
    }
    for (int k = 0; k < 16; k++) {
        if (shown.knobs[k] != knobs[k] || shown.names[k] != knob_names[k]) return false;
    }
    skin_state_t still;
    memcpy(&still, &skin, sizeof(still));
    memcpy(still.enc_ticks, shown.st.enc_ticks, sizeof(still.enc_ticks));
    still.out_level = shown.st.out_level;
    return !memcmp(&still, &shown.st, sizeof(still)) && memcmp(&skin, &shown.st, sizeof(skin));
}

static void run_lua(const char *line);

// which of GRID ARC KEYS CROW HARD XY are lit, for a controller that draws the
// button row itself (_norns.window_lit, set by a mod)
static int lit_told;

static void tell_lit(void) {
    const int lit = (skin.grid_open ? 1 : 0) | (skin.arc_open ? 2 : 0) | (skin.keys_open ? 4 : 0) |
                    (skin.crow_open ? 8 : 0) | (skin.hard ? 16 : 0) | (vpanes_xy_open() ? 32 : 0);
    if (lit == lit_told) return;
    lit_told = lit;
    char line[64];
    snprintf(line, sizeof(line), "if _norns.window_lit then _norns.window_lit(%d) end", lit);
    run_lua(line);
}

static void redraw(bool oled_only = false) {
    if (!the_window) return;
    if (!oled_only) tell_lit();
    if (!oled_only) stale = false, drawn_at = SDL_GetTicks();
    if (!oled_only) share_state(); // the plugin's window shows the same
    SDL_Surface *dst = SDL_GetWindowSurface(the_window);
    if (!dst) return;
    double ox;
    const double s = strip_scale(dst->w, dst->h, &ox);
    const int top = knobs_open ? (int)(knob_strip::kSkin * s) : dst->h; // the controls' share
    if (!canvas || cairo_image_surface_get_width(canvas) != dst->w ||
        cairo_image_surface_get_height(canvas) != dst->h || geom.w != dst->w || geom.h != top) {
        if (canvas_sdl) SDL_FreeSurface(canvas_sdl);
        if (canvas) cairo_surface_destroy(canvas);
        canvas = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dst->w, dst->h);
        canvas_sdl = SDL_CreateRGBSurfaceWithFormatFrom(cairo_image_surface_get_data(canvas), dst->w, dst->h, 32,
                                                        cairo_image_surface_get_stride(canvas),
                                                        SDL_PIXELFORMAT_RGB888);
        skin_geom(dst->w, top, &geom);
        oled_only = false;
        shown.drawn = false;
    }
    cairo_t *cr = cairo_create(canvas);
    const bool turned = !oled_only && only_turned();
    if (turned) {
        cairo_save(cr);
        for (int i = 0; i < 4; i++) {
            if (i < 3 ? skin.enc_ticks[i] == shown.st.enc_ticks[i] : skin.out_level == shown.st.out_level) continue;
            double x, y, r;
            skin_enc_circle(&geom, i, &x, &y, &r);
            cairo_rectangle(cr, floor(x - r), floor(y - r), ceil(2 * r), ceil(2 * r));
        }
        cairo_clip(cr);
        flat_rgb(cr, FLAT_BG, 1);
        cairo_paint(cr);
        skin_draw_static(cr, &geom);
        skin_draw_controls(cr, &geom, &skin);
        cairo_restore(cr);
    } else if (!oled_only) {
        skin_draw_static(cr, &geom);
        skin_draw_controls(cr, &geom, &skin);
        cairo_save(cr);
        cairo_translate(cr, ox, 0);
        cairo_scale(cr, s, s);
        knob_strip::arrow(cr, knobs_open);
        cairo_restore(cr);
        if (knobs_open) draw_strip(cr, dst->w, dst->h);
    }
    if (!oled_only) {
        shown.drawn = true, shown.open = knobs_open, shown.style = skin_style();
        memcpy(&shown.st, &skin, sizeof(skin));
        for (int k = 0; k < 16; k++) shown.knobs[k] = knobs[k], shown.names[k] = knob_names[k];
    }
    pthread_mutex_lock(&lock);
    frame_pending = false;
    if (oled) skin_draw_oled(cr, &geom, oled);
    pthread_mutex_unlock(&lock);
    cairo_destroy(cr);
    cairo_surface_flush(canvas);
    SDL_BlitSurface(canvas_sdl, NULL, dst, NULL);
    SDL_UpdateWindowSurface(the_window);
}

SDL_Window *sdl_bridge_create_window(const char *title, int, int) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = create_event;
    ev.user.data1 = (void *)title;
    pthread_mutex_lock(&lock);
    create_done = false;
    SDL_PushEvent(&ev);
    while (!create_done) pthread_cond_wait(&done_cond, &lock);
    pthread_mutex_unlock(&lock);
    return created;
}

// norns' own picture, kept while the window shows the hardware's
static Uint32 own[64][128];
static bool mirroring; // under lock

// under lock: rows of 128 pixels onto the window's screen
static void set_oled(const Uint32 *pixels) {
    if (!oled) oled = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 128, 64);
    cairo_surface_flush(oled);
    unsigned char *to = cairo_image_surface_get_data(oled);
    for (int y = 0; y < 64; y++) memcpy(to + y * cairo_image_surface_get_stride(oled), pixels + y * 128, 128 * 4);
    cairo_surface_mark_dirty(oled);
}

// unlocks, and has the window thread draw
static void show_frame(void) {
    bool queued = frame_pending; // it will draw this newer picture
    frame_pending = true;
    pthread_mutex_unlock(&lock);
    if (queued) return;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = frame_event;
    if (SDL_PushEvent(&ev) < 1) {
        pthread_mutex_lock(&lock);
        frame_pending = false;
        pthread_mutex_unlock(&lock);
    }
}

// matron's screen thread: copy the frame, let the window thread draw it
void sdl_bridge_present(SDL_Window *, SDL_Surface *src) {
    pthread_mutex_lock(&lock);
    SDL_ConvertPixels(128, 64, src->format->format, src->pixels, src->pitch, SDL_PIXELFORMAT_RGB888, own, 128 * 4);
    if (mirroring) { // the hardware's picture stays, here and in the plugin
        pthread_mutex_unlock(&lock);
        return;
    }
    remote_frame((const unsigned char *)own, 128 * 4); // the plugin and the Rack module show it
    set_oled(&own[0][0]);
    show_frame();
}

// the hardware's screen (the network's thread)
static void hw_screen(const unsigned char *level) {
    static Uint32 pixels[64 * 128];
    for (int i = 0; i < 64 * 128; i++) pixels[i] = level[i] * 0x111111u; // 0-15 to grey
    pthread_mutex_lock(&lock);
    if (hw_state() != HW_ON) {
        pthread_mutex_unlock(&lock);
        return;
    }
    mirroring = true;
    remote_frame((const unsigned char *)pixels, 128 * 4);
    set_oled(pixels);
    show_frame();
}

// the process ends right after; the window goes with it
void sdl_bridge_destroy_window(SDL_Window *) {
}

void sdl_bridge_show_control(int kind, int n, int value) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = show_event;
    ev.user.code = kind;
    ev.user.data1 = (void *)(intptr_t)n;
    ev.user.data2 = (void *)(intptr_t)value;
    SDL_PushEvent(&ev);
}

// post_key and post_enc are this window's mouse and keyboard: with "Control the hardware
// norns" on, they go there, as do the plugin's and the Rack module's (remote_control).
// post_*_here: this norns whatever HARD says
static void post_key_here(int n, int z) {
    union event_data *ev = event_data_new(EVENT_KEY);
    ev->key.n = n;
    ev->key.val = z;
    event_post(ev);
}

static void post_key(int n, int z) {
    if (hw_state() != HW_ON) {
        post_key_here(n, z);
        return;
    }
    hw_key(n, z);
    // this norns does not hear of it, so the drawn key is pressed here
    if (n >= 1 && n <= 3) skin.key_down[n - 1] = z != 0;
    redraw();
}

// the grid to mirror: with HARD on, the hardware norns' script's; else a real one plugged in here
static bool far_read(int *cols, int *rows, uint8_t level[16][16], int *intensity) {
    if (hw_state() != HW_ON) return grid_mirror_read(cols, rows, level, intensity);
    if (cols) *cols = 16;
    if (rows) *rows = 8;
    if (level) hw_grid_read(level);
    if (intensity) *intensity = 15;
    return true;
}

static void far_key(int x, int y, int down) {
    if (hw_state() == HW_ON) hw_grid_key(x, y, down);
    else grid_mirror_key(x, y, down);
}

//--- the virtual grid window (the window thread, except grid_changed)

static SDL_Window *grid_window;
static cairo_surface_t *grid_canvas;
static SDL_Surface *grid_canvas_sdl;
static vgrid_device_t *vgrid;
static vgrid_geom_t grid_geom;
static uint8_t grid_held[VGRID_MAX][VGRID_MAX];
static int grid_size;                            // 1-3: 64, 128, 256 (vgrid_sizes); 0 = not read yet
static int grid_cols, grid_rows;                 // of the plugged device, unturned
static bool grid_rack;                           // the module "Noodles Grid" wants one
static bool grid_plugin;                         // the plugin's window shows one
static bool grid_mirroring;                      // a real grid is in: this is its mirror
static int grid_own_size;                        // the window's size choice meanwhile
static int grid_mouse_c = -1, grid_mouse_r = -1; // key held by the left button
static int grid_turn;                            // the rotation the window is drawn for
// TURN: quarter turns added by hand, for scripts that draw sideways for a grid held upright
static int grid_user_turn = -1;                  // -1 = not read yet
static SDL_Rect grid_turn_button;
static SDL_atomic_t grid_pending;
static Uint32 grid_event;

// whichever thread wrote the LEDs: one redraw request at a time
static void grid_changed(void *) {
    if (SDL_AtomicSet(&grid_pending, 1) == 0) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = grid_event;
        if (SDL_PushEvent(&ev) < 1) SDL_AtomicSet(&grid_pending, 0);
    }
}

// for the Rack module, as the device has them
static void publish_grid(void) {
    uint8_t level[VGRID_MAX][VGRID_MAX];
    int cols = grid_cols, rows = grid_rows, intensity;
    if (grid_mirroring) {
        if (!far_read(&cols, &rows, level, &intensity)) return;
    } else if (vgrid) {
        vgrid_levels(vgrid, level, &intensity);
    } else {
        return;
    }
    static_assert(sizeof(level) == 256, "the module expects 16 x 16");
    remote_grid(cols, rows, &level[0][0], intensity);
}

// a key of the grid as it lies, unturned
static void grid_device_key(int x, int y, int down) {
    if (grid_mirroring) far_key(x, y, down);
    else if (vgrid) vgrid_key(vgrid, x, y, down);
}

// the size as the script sees it: rows and columns change places on a quarter turn
static void grid_shape(int *cols, int *rows) {
    *cols = vgrid_sizes[grid_size][grid_turn & 1];
    *rows = vgrid_sizes[grid_size][!(grid_turn & 1)];
}

// keys are held and drawn as the script sees them; the device knows the unturned ones
static void grid_send(int c, int r, int down) {
    int x, y;
    vgrid_win_turned(grid_turn, vgrid_sizes[grid_size][0], vgrid_sizes[grid_size][1], c, r, &x, &y);
    grid_device_key(x, y, down);
}

// the script turned the grid: let go of what is held and stand the window the same way
static void grid_follow_turn(void) {
    // a mirror lies as the real grid does; only TURN turns it
    int turn = ((grid_mirroring ? 0 : vgrid_win_rotation()) + grid_user_turn) & 3;
    if (turn == grid_turn) return;
    for (int r = 0; r < VGRID_MAX; r++) {
        for (int c = 0; c < VGRID_MAX; c++) {
            if (grid_held[r][c]) grid_send(c, r, 0);
        }
    }
    memset(grid_held, 0, sizeof(grid_held));
    grid_mouse_c = grid_mouse_r = -1;
    bool quarter = (turn ^ grid_turn) & 1;
    grid_turn = turn;
    if (quarter) {
        int cols, rows, w, h, x, y;
        grid_shape(&cols, &rows);
        vgrid_skin_units(cols, rows, &w, &h);
        double s = geom.s > 0 ? geom.s : 1;
        w = (int)(w * s);
        h = (int)(h * s);
        SDL_Rect area;
        SDL_GetWindowPosition(grid_window, &x, &y);
        if (SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(grid_window), &area) == 0) {
            if (h > area.h - 40) { // a tall grid on a small screen
                w = w * (area.h - 40) / h;
                h = area.h - 40;
            }
            int mx, my, mw, mh;
            SDL_GetWindowPosition(the_window, &mx, &my);
            SDL_GetWindowSize(the_window, &mw, &mh);
            if (rows > cols && mx + mw + w <= area.x + area.w) {
                x = mx + mw, y = my; // a tall grid stands beside the norns, if there is room
            } else if (rows > cols && mx - w >= area.x) {
                x = mx - w, y = my;
            } else if (rows <= cols) {
                x = mx + (mw - w) / 2, y = my + mh + 32;
            }
            if (y + h > area.y + area.h) y = area.y + area.h - h;
            if (y < area.y + 32) y = area.y + 32;
        }
        SDL_SetWindowSize(grid_window, w, h);
        SDL_SetWindowPosition(grid_window, x, y);
    }
}

static void grid_redraw(void) {
    SDL_AtomicSet(&grid_pending, 0);
    publish_grid();
    if (!grid_window || (!vgrid && !grid_mirroring)) return;
    grid_follow_turn();
    SDL_Surface *dst = SDL_GetWindowSurface(grid_window);
    if (!dst) return;
    if (!grid_canvas || grid_canvas_sdl->w != dst->w || grid_canvas_sdl->h != dst->h) {
        if (grid_canvas_sdl) SDL_FreeSurface(grid_canvas_sdl);
        if (grid_canvas) cairo_surface_destroy(grid_canvas);
        grid_canvas = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dst->w, dst->h);
        grid_canvas_sdl = SDL_CreateRGBSurfaceWithFormatFrom(cairo_image_surface_get_data(grid_canvas), dst->w, dst->h,
                                                             32, cairo_image_surface_get_stride(grid_canvas),
                                                             SDL_PIXELFORMAT_RGB888);
    }
    int cols, rows;
    grid_shape(&cols, &rows);
    vgrid_skin_geom(dst->w, dst->h, cols, rows, &grid_geom);
    uint8_t device[VGRID_MAX][VGRID_MAX], level[VGRID_MAX][VGRID_MAX] = {};
    int intensity;
    if (grid_mirroring) {
        if (!far_read(NULL, NULL, device, &intensity)) return;
    } else {
        vgrid_levels(vgrid, device, &intensity);
    }
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int x, y;
            vgrid_win_turned(grid_turn, vgrid_sizes[grid_size][0], vgrid_sizes[grid_size][1], c, r, &x, &y);
            level[r][c] = device[y][x];
        }
    }
    cairo_t *cr = cairo_create(grid_canvas);
    vgrid_skin_draw(cr, &grid_geom, dst->w, dst->h, level, intensity, grid_held, grid_size);
    // TURN, at the right end of the size switch's row
    int uw, uh;
    vgrid_skin_units(cols, rows, &uw, &uh);
    double k = grid_geom.s, bw = 64 * k, bh = 26 * k;
    double bx = grid_geom.ox + (uw - 18) * k - bw, by = dst->h - grid_geom.oy - 39 * k - bh / 2;
    grid_turn_button = {(int)bx, (int)by, (int)bw, (int)bh};
    cairo_new_path(cr);
    cairo_arc(cr, bx + bw - 5 * k, by + 5 * k, 5 * k, -3.14159265358979 / 2, 0);
    cairo_arc(cr, bx + bw - 5 * k, by + bh - 5 * k, 5 * k, 0, 3.14159265358979 / 2);
    cairo_arc(cr, bx + 5 * k, by + bh - 5 * k, 5 * k, 3.14159265358979 / 2, 3.14159265358979);
    cairo_arc(cr, bx + 5 * k, by + 5 * k, 5 * k, 3.14159265358979, 1.5 * 3.14159265358979);
    cairo_close_path(cr);
    if (skin_style() == SKIN_STYLE_FLAT) flat_rgb(cr, FLAT_FACE, 1);
    else cairo_set_source_rgb(cr, 0.19, 0.20, 0.21);
    cairo_fill(cr);
    cairo_select_font_face(cr, "Segoe UI", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 12 * k);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, "TURN", &ext);
    cairo_set_source_rgb(cr, 0.86, 0.87, 0.88);
    cairo_move_to(cr, bx + (bw - ext.width) / 2 - ext.x_bearing, by + (bh - ext.height) / 2 - ext.y_bearing);
    cairo_show_text(cr, "TURN");
    cairo_destroy(cr);
    cairo_surface_flush(grid_canvas);
    SDL_BlitSurface(grid_canvas_sdl, NULL, dst, NULL);
    SDL_UpdateWindowSurface(grid_window);
}

// the size choice, in the norns home (run.ps1 sets HOME), in the file the Mac uses
static void grid_setting(const char *name, int *value, bool save) {
    const char *home = getenv("HOME");
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", home ? home : ".", name);
    FILE *f = fopen(path, save ? "w" : "r");
    if (!f) return;
    int read;
    if (save) fprintf(f, "%d\n", *value);
    else if (fscanf(f, "%d", &read) == 1) *value = read;
    fclose(f);
}

// one virtual grid, seen by its window, the Rack module or both
static void unplug_grid(void) {
    if (!vgrid) return;
    // norns lets go of the device first
    dev_list_remove(DEV_TYPE_MONOME, vgrid_path(vgrid));
    vgrid_close(vgrid);
    vgrid = NULL;
    remote_grid(0, 0, NULL, 0);
}

static void plug_grid(int cols, int rows) {
    if (vgrid && cols == grid_cols && rows == grid_rows) return;
    unplug_grid();
    grid_cols = cols;
    grid_rows = rows;
    vgrid = vgrid_open("virtual grid", cols, rows, grid_changed, NULL);
    dev_list_add(DEV_TYPE_MONOME, vgrid_path(vgrid), strdup("virtual grid"), NULL);
    grid_changed(NULL);
}

static void release_grid_keys(void) {
    for (int r = 0; r < VGRID_MAX; r++) {
        for (int k = 0; k < VGRID_MAX; k++) {
            if (grid_held[r][k]) grid_send(k, r, 0);
        }
    }
    memset(grid_held, 0, sizeof(grid_held));
    grid_mouse_c = grid_mouse_r = -1;
}

// which grid the window and the module show: the real one's mirror if one is plugged in,
// else a virtual one of their own
static void grid_sync(void) {
    int cols = 0, rows = 0;
    const bool wanted = grid_window || grid_rack || grid_plugin;
    if (wanted && hw_state() == HW_ON) hw_sim();
    const bool real = wanted && far_read(&cols, &rows, NULL, NULL);
    if (real != grid_mirroring) {
        release_grid_keys();
        grid_mirroring = real;
        if (real) {
            unplug_grid();
            vgrid_win_set_rotation(0);
            grid_own_size = grid_size;
        } else {
            grid_size = grid_own_size;
            remote_grid(0, 0, NULL, 0);
        }
    }
    if (real) {
        // the window takes the real grid's size
        if (grid_window) grid_size = cols * rows > 128 ? 3 : cols * rows > 64 ? 2 : 1;
    } else if (!wanted) {
        unplug_grid();
    } else if (grid_window) {
        plug_grid(vgrid_sizes[grid_size][0], vgrid_sizes[grid_size][1]);
    } else if (!vgrid) {
        plug_grid(16, 8); // alone, the module's is a 128
    }
}

static void close_grid(void) {
    if (!grid_window) return;
    release_grid_keys();
    if (grid_mirroring) grid_size = grid_own_size;
    SDL_DestroyWindow(grid_window);
    grid_window = NULL;
    skin.grid_open = 0;
    grid_sync();
}

static void open_grid(void) {
    if (!grid_size) {
        int keys = 128;
        grid_setting(".vgrid-size", &keys, false);
        grid_size = keys == 64 ? 1 : keys == 256 ? 3 : 2;
    }
    int cols = vgrid_sizes[grid_size][0], rows = vgrid_sizes[grid_size][1];
    int w, h, x, y, mw, mh;
    vgrid_skin_units(cols, rows, &w, &h);
    double s = geom.s > 0 ? geom.s : 1; // as large as the norns is drawn
    w = (int)(w * s);
    h = (int)(h * s);
    // under the norns window, or over its lower part if the screen ends first
    SDL_GetWindowPosition(the_window, &x, &y);
    SDL_GetWindowSize(the_window, &mw, &mh);
    SDL_Rect area;
    int at = y + mh + 32;
    if (SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(the_window), &area) == 0 && at + h > area.y + area.h) {
        at = area.y + area.h - h > area.y + 32 ? area.y + area.h - h : area.y + 32;
    }
    grid_window = SDL_CreateWindow("Noodles grid", x + (mw - w) / 2, at, w, h, SDL_WINDOW_RESIZABLE);
    if (!grid_window) {
        fprintf(stderr, "window: virtual grid: %s\n", SDL_GetError());
        return;
    }
    if (grid_user_turn < 0) {
        int turn = 0;
        grid_setting(".vgrid-turn", &turn, false);
        grid_user_turn = turn & 3;
    }
    grid_turn = 0;
    grid_own_size = grid_size;
    skin.grid_open = 1;
    grid_sync();
    grid_redraw();
}

static bool grid_key_at(int x, int y, int *c, int *r) {
    return vgrid_skin_hit(&grid_geom, x, y, c, r);
}

static void grid_press(int c, int r) {
    if (grid_held[r][c] == 0) grid_send(c, r, 1);
}

// the left button lets go of c,r: up unless it is latched
static void grid_let_go(int c, int r) {
    grid_held[r][c] &= ~VGRID_HELD_MOUSE;
    if (grid_held[r][c] == 0) grid_send(c, r, 0);
}

static void grid_button(const SDL_MouseButtonEvent *b) {
    int c, r;
    bool down = b->type == SDL_MOUSEBUTTONDOWN;
    if (b->button == SDL_BUTTON_LEFT && down && grid_mouse_c < 0) {
        SDL_Point at = {b->x, b->y};
        if (SDL_PointInRect(&at, &grid_turn_button)) {
            grid_user_turn = (grid_user_turn + 1) & 3;
            grid_setting(".vgrid-turn", &grid_user_turn, true);
            grid_redraw();
            return;
        }
        int size = vgrid_skin_hit_size(&grid_geom, b->x, b->y);
        if (size && grid_mirroring) return; // it is as big as the real one
        if (size) {
            // unplugged and plugged in again at that size
            if (size != grid_size) {
                static const int keys[4] = {0, 64, 128, 256};
                close_grid();
                grid_size = size;
                int n = keys[size];
                grid_setting(".vgrid-size", &n, true);
                open_grid();
                redraw();
            }
            return;
        }
    }
    bool hit = grid_key_at(b->x, b->y, &c, &r);
    bool ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
    if (b->button == SDL_BUTTON_LEFT && !down && grid_mouse_c >= 0) {
        grid_let_go(grid_mouse_c, grid_mouse_r);
        grid_mouse_c = grid_mouse_r = -1;
    } else if (b->button == SDL_BUTTON_LEFT && !ctrl && down && hit && grid_mouse_c < 0) {
        // a latched key taken by the left button is let go on release
        grid_press(c, r);
        grid_held[r][c] = VGRID_HELD_MOUSE;
        grid_mouse_c = c;
        grid_mouse_r = r;
    } else if ((b->button == SDL_BUTTON_RIGHT || ctrl) && down && hit) {
        if (grid_held[r][c] & VGRID_HELD_LATCH) {
            grid_held[r][c] &= ~VGRID_HELD_LATCH;
            if (grid_held[r][c] == 0) grid_send(c, r, 0);
        } else {
            grid_press(c, r);
            grid_held[r][c] |= VGRID_HELD_LATCH;
        }
    }
    grid_redraw();
}

// dragging across keys plays them one after the other
static void grid_motion(const SDL_MouseMotionEvent *m) {
    int c, r;
    if (grid_mouse_c < 0 || !grid_key_at(m->x, m->y, &c, &r) || (c == grid_mouse_c && r == grid_mouse_r)) return;
    grid_let_go(grid_mouse_c, grid_mouse_r);
    grid_press(c, r);
    grid_held[r][c] |= VGRID_HELD_MOUSE;
    grid_mouse_c = c;
    grid_mouse_r = r;
    grid_redraw();
}

// the events that belong to the grid window; false: not one of them
static bool grid_handle(const SDL_Event &ev) {
    if (ev.type == grid_event) {
        grid_sync();
        grid_redraw();
        return true;
    }
    if (!grid_window) return false;
    Uint32 id = SDL_GetWindowID(grid_window);
    if (ev.type == SDL_WINDOWEVENT && ev.window.windowID == id) {
        if (ev.window.event == SDL_WINDOWEVENT_CLOSE) {
            close_grid();
            redraw(); // GRID goes dark
        } else {
            grid_redraw();
        }
    } else if ((ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP) && ev.button.windowID == id) {
        grid_button(&ev.button);
    } else if (ev.type == SDL_MOUSEMOTION && ev.motion.windowID == id) {
        grid_motion(&ev.motion);
    } else if (ev.type == SDL_MOUSEWHEEL && ev.wheel.windowID == id) {
        // nothing on a grid turns
    } else {
        return false;
    }
    return true;
}

static void post_enc_here(int n, int delta) {
    union event_data *ev = event_data_new(EVENT_ENC);
    ev->enc.n = n;
    ev->enc.delta = delta;
    event_post(ev);
}

static void post_enc(int n, int delta) {
    if (hw_state() != HW_ON) {
        post_enc_here(n, delta);
        return;
    }
    if (n > 10) {
        hw_nudge(n - 10, delta); // handle_key turns the drawn knob
    } else {
        hw_enc(n, delta);
        if (n >= 1 && n <= 3) skin.enc_ticks[n - 1] += delta;
        redraw();
    }
}

// K1-K3 and E1-E3 from the plugin's window (remote_win.c's thread)
static void remote_control(int kind, int n, int value) {
    if (kind == 1) { // SN_KEY
        if (hw_state() == HW_ON) hw_key(n, value != 0);
        else post_key_here(n, value != 0);
        sdl_bridge_show_control(SDL_BRIDGE_SHOW_KEY, n, value != 0);
    } else if (kind == 2) { // SN_ENC
        if (hw_state() == HW_ON) hw_enc(n, value);
        else post_enc_here(n, value);
        sdl_bridge_show_control(SDL_BRIDGE_SHOW_ENC, n, value);
    } else {
        sdl_bridge_show_control(100 + kind, n, value); // REMOTE
    }
}

void sdl_bridge_arc_follow(void) {
    vpanes_arc_follow();
}

double sdl_bridge_arc_dot(int ring) {
    return vpanes_arc_dot(ring);
}

// _norns.window_remote: a controller run by a mod presses and turns as the plugin's window does
void sdl_bridge_remote(int kind, int n, int value) {
    remote_control(kind, n, value);
}

static void post_window_button(int n) {
    union event_data *ev = event_data_new(EVENT_WINDOW_BUTTON);
    ev->key.n = n;
    ev->key.val = 1;
    event_post(ev);
}

// the capture channel (1, 2, ...) that feeds one side of crone's input, 0 if none
static int heard(const char *port) {
    int ch = 0;
    const char **peers = jack_client_get_port_connections(port);
    for (int i = 0; peers && peers[i] && !ch; i++) sscanf(peers[i], "system:capture_%d", &ch);
    if (peers) jack_client_free_port_list(peers);
    return ch;
}

// right-click on MIC: which of the interface's inputs to hear (lua/core/menu.lua)
static void input_menu(void) {
    int count = 0, ch;
    const char **ports = jack_client_get_output_ports();
    for (int i = 0; ports && ports[i]; i++) {
        if (sscanf(ports[i], "system:capture_%d", &ch) == 1 && ch > count) count = ch;
    }
    if (ports) jack_client_free_port_list(ports);

    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(the_window, &info)) return;
    HWND hwnd = info.info.win.window;

    const int left = heard("crone:input_1"), right = heard("crone:input_2");
    HMENU menu = CreatePopupMenu(), mono = CreatePopupMenu();
    char label[64];
    AppendMenuA(menu, MF_STRING | (left ? 0 : MF_CHECKED), 7, "Off");
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    // ids as menu.lua reads them; a button number is one byte
    if (count > 155) count = 155;
    for (int i = 1; i + 1 <= count; i += 2) {
        snprintf(label, sizeof(label), "Inputs %d-%d", i, i + 1);
        AppendMenuA(menu, MF_STRING | (left == i && right == i + 1 ? MF_CHECKED : 0), 10 + (i + 1) / 2, label);
    }
    for (int i = 1; i <= count; i++) {
        snprintf(label, sizeof(label), "Input %d", i);
        AppendMenuA(mono, MF_STRING | (left == i && right == i ? MF_CHECKED : 0), 100 + i, label);
    }
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuA(menu, MF_POPUP, (UINT_PTR)mono, "One input on both sides");

    POINT at;
    GetCursorPos(&at);
    SetForegroundWindow(hwnd);
    int picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, 0, hwnd, NULL);
    DestroyMenu(menu); // and the submenu with it
    if (picked) post_window_button(picked);
}

static int held_key, drag_enc, drag_x, drag_y;
static double drag_acc;
static bool drag_fader;
static double fader_from; // the OUT knob: the level, not yet rounded to 0-1, as it is dragged

// the OUT fader and MUTE: lua/core/menu.lua owns the level and shows it back
static void run_lua(const char *line) {
    union event_data *ev = event_data_new(EVENT_EXEC_CODE_LINE);
    ev->exec_code_line.line = strdup(line);
    event_post(ev);
}

static Uint32 far_until; // the plugin or module is turning VOLUME: norns' late answers are old news

// draw false: for the plugin's turns, which come faster than a window is drawn
static void fader_set(double value, bool draw = true) {
    skin.out_level = value;
    skin.out_muted = 0;
    if (draw) redraw();
    else stale = true, share_state(); // next_event draws when it has caught up
    char line[64];
    // thousandths, so that no locale puts a comma in the number
    snprintf(line, sizeof(line), "_norns.output_fader(%d / 1000)", (int)(skin.out_level * 1000 + 0.5));
    run_lua(line);
}

static void fader_to(int y) {
    fader_set(skin_fader_value(&geom, y));
}

// the title bar follows the style, on every window of this thread
static BOOL CALLBACK title_bar(HWND hwnd, LPARAM) {
    BOOL dark = skin_style() == SKIN_STYLE_FLAT;
    DwmSetWindowAttribute(hwnd, 20 /* immersive dark mode */, &dark, sizeof(dark));
    SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return TRUE;
}

static void title_bars(void) {
    EnumThreadWindows(GetCurrentThreadId(), title_bar, 0);
}

static void button_press(int c);

// right-click beside the controls: black or the aluminium of the hardware
static void look_menu(void) {
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(the_window, &info)) return;
    HWND hwnd = info.info.win.window;
    const bool black = skin_style() == SKIN_STYLE_FLAT;
    HMENU menu = CreatePopupMenu();
    AppendMenuA(menu, MF_STRING | (black ? MF_CHECKED : 0), 1, "Black");
    AppendMenuA(menu, MF_STRING | (black ? 0 : MF_CHECKED), 2, "Aluminium");
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuA(menu, MF_STRING, 3, "Soundcard setup...");
    POINT at;
    GetCursorPos(&at);
    SetForegroundWindow(hwnd);
    int picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, 0, hwnd, NULL);
    DestroyMenu(menu);
    if (!picked) return;
    if (picked == 3) {
        button_press(SKIN_SETUP);
        return;
    }
    skin_set_style(picked == 1 ? SKIN_STYLE_FLAT : SKIN_STYLE_DEVICE);
    int style = skin_style();
    grid_setting(".skin", &style, true);
    title_bars();
    redraw();
    grid_redraw();
    vpanes_redraw();
}

// the window grows downwards for the knobs, at the size the controls have
static void fit_window(void) {
    if (!the_window || (SDL_GetWindowFlags(the_window) & SDL_WINDOW_MAXIMIZED)) return;
    int w, h, x, y;
    SDL_GetWindowSize(the_window, &w, &h);
    const double s = (double)w / knob_strip::kWidth;
    h = (int)lrint(s * (knobs_open ? knob_strip::kHeight : knob_strip::kSkin));
    SDL_SetWindowSize(the_window, w, h);
    SDL_Rect screen;
    SDL_GetWindowPosition(the_window, &x, &y);
    if (SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(the_window), &screen) == 0 &&
        y + h > screen.y + screen.h) {
        const int up = screen.y + screen.h - h;
        SDL_SetWindowPosition(the_window, x, up > screen.y + 32 ? up : screen.y + 32);
    }
}

static void turn_knob(int k, double v) {
    v = floor((v < 0 ? 0 : v > 1 ? 1 : v) * 16383 + 0.5) / 16383;
    if (v == knobs[k]) return;
    knobs[k] = v;
    char line[64];
    snprintf(line, sizeof(line), "_norns.window_knob(%d, %d)", k + 1, (int)lrint(v * 16383));
    run_lua(line);
    stale = true;
}

// the names over the knobs follow norns: true when they have changed
static bool follow_names(void) {
    const std::wstring home = sn_home();
    const uint64_t at = sn_params::written(home);
    if (at == names_at) return false;
    sn_params now;
    if (at && !now.read(home)) return false; // being written: next time
    names_at = at;
    bool differ = false;
    for (int k = 0; k < 16; k++) {
        differ = differ || knob_names[k] != now.knob[k];
        knob_names[k] = now.knob[k];
    }
    return differ;
}

static Uint32 look_for_names(Uint32 every, void *) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = names_event;
    SDL_PushEvent(&ev);
    return every;
}

static void knob_menu(int k) {
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(the_window, &info)) return;
    const std::wstring home = sn_home();
    const uint64_t before = sn_params::written(home);
    run_lua("_norns.knob_params()");
    for (int i = 0; i < 50 && sn_params::written(home) == before; i++) Sleep(10);
    Sleep(10); // all of it
    sn_params p;
    p.read(home);
    const int picked = sn_knob_menu(info.info.win.window, k, p, true);
    if (picked >= 0) {
        char line[64];
        snprintf(line, sizeof(line), "_norns.knob_assign(%d, %d)", k + 1, picked);
        run_lua(line);
    }
}

// the arrow and the knobs take their clicks before the controls do
static bool knobs_handle(const SDL_Event &ev) {
    if (!the_window) return false;
    const Uint32 id = SDL_GetWindowID(the_window);
    float u, v;
    if (ev.type == names_event) {
        static int since_poll; // every 3 s: what the hardware norns runs now (HARD)
        if (hw_state() == HW_ON && ++since_poll >= 10) {
            since_poll = 0;
            run_lua("if _norns.hw_poll then _norns.hw_poll() end");
        }
        if (follow_names()) stale = true;
        vpanes_names();
        return true;
    }
    if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.windowID == id) {
        strip_point(ev.button.x, ev.button.y, &u, &v);
        const int k = knobs_open ? knob_strip::knobAt(u, v) : -1;
        if (ev.button.button == SDL_BUTTON_LEFT && knob_strip::onArrow(u, v)) {
            knobs_open = !knobs_open;
            grid_setting(".knobs", &knobs_open, true);
            fit_window();
            redraw();
            return true;
        }
        if (k >= 0 && ev.button.button == SDL_BUTTON_LEFT) {
            drag_knob = k;
            knob_at = knobs[k];
            knob_y = ev.button.y;
            return true;
        }
        if (k >= 0 && ev.button.button == SDL_BUTTON_RIGHT) {
            knob_menu(k);
            return true;
        }
        return knobs_open && v >= knob_strip::kSkin; // nothing else down there
    }
    if (ev.type == SDL_MOUSEMOTION && drag_knob >= 0) {
        int w = 0, h = 0;
        SDL_GetWindowSize(the_window, &w, &h);
        const double units = (knob_y - ev.motion.y) / strip_scale(w, h, NULL);
        knob_y = ev.motion.y;
        knob_at += units / ((SDL_GetModState() & KMOD_SHIFT) ? 1600.0 : 160.0);
        knob_at = knob_at < 0 ? 0 : knob_at > 1 ? 1 : knob_at;
        turn_knob(drag_knob, knob_at);
        return true;
    }
    if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT && drag_knob >= 0) {
        drag_knob = -1;
        return true;
    }
    if (ev.type == SDL_MOUSEWHEEL && ev.wheel.windowID == id && ev.wheel.y && knobs_open) {
        int x, y;
        SDL_GetMouseState(&x, &y);
        strip_point(x, y, &u, &v);
        const int k = knob_strip::knobAt(u, v);
        if (k < 0) return v >= knob_strip::kSkin;
        turn_knob(k, knobs[k] + ev.wheel.y * ((SDL_GetModState() & KMOD_SHIFT) ? 0.125 : 4) / 127.0);
        return true;
    }
    return false;
}

static void button_down(int x, int y, int clicks) {
    int c = skin_hit(&geom, x, y);
    if (c == SKIN_FADER) {
        if (clicks >= 2) {
            run_lua("_norns.output_reset()"); // double click: 0 dB
        } else {
            drag_fader = true;
            SDL_CaptureMouse(SDL_TRUE);
            if (skin_out_knob()) { // turned like the encoders: a click alone changes nothing
                fader_from = skin.out_level;
                drag_x = x;
                drag_y = y;
            } else {
                fader_to(y);
            }
        }
    } else if (c >= SKIN_K1 && c <= SKIN_K3) {
        held_key = c - SKIN_K1 + 1;
        post_key(held_key, 1);
    } else if (c >= SKIN_E1 && c <= SKIN_E3) {
        drag_enc = c - SKIN_E1 + 1;
        drag_acc = 0;
        drag_x = x;
        drag_y = y;
        SDL_CaptureMouse(SDL_TRUE);
    } else {
        button_press(c);
    }
}

// the buttons that act on a click, here and in the plugin's window
static void button_press(int c) {
    if (c == SKIN_SETUP) {
        SDL_SysWMinfo info;
        SDL_VERSION(&info.version);
        std::string controller;
        int script = 0;
        const bool restart =
            SDL_GetWindowWMInfo(the_window, &info) && settings_menu(info.info.win.window, &controller, &script);
        if (script == 1) run_lua("_norns.send_loaded_script()");
        if (script == 2) get_script();
        if (script == 3) hw_switch(hw_state() == HW_OFF);
        if (script == 4) install_script();
        if (!controller.empty()) {
            // a long bracket, so that no name needs escaping
            run_lua(("_norns.midi_controller([==[" + controller + "]==])").c_str());
        }
        if (restart) {
            SDL_Event quit; // the launcher starts Noodles again
            SDL_zero(quit);
            quit.type = SDL_QUIT;
            SDL_PushEvent(&quit);
        }
    } else if (c == SKIN_HARD) {
        hw_switch(hw_state() == HW_OFF);
    } else if (c == SKIN_MUTE) {
        run_lua("_norns.output_mute()");
    } else if (c >= SKIN_PAGE1 && c <= SKIN_PAGE4) {
        if (hw_state() == HW_ON) hw_page(c - SKIN_PAGE1 + 1);
        else post_window_button(c - SKIN_PAGE1 + 1);
    } else if (c == SKIN_MANUAL) {
        // the guide run.ps1 names; lua's own manual button is the Mac's
        const char *manual = getenv("NORNS_MANUAL");
        if (manual) ShellExecuteA(NULL, "open", manual, NULL, NULL, SW_SHOWNORMAL);
    } else if (c == SKIN_GRID) {
        if (grid_window) close_grid();
        else open_grid();
        title_bars();
        redraw();
    } else if (c == SKIN_ARC || c == SKIN_KEYS || c == SKIN_CROW || c == SKIN_XY) {
        vpanes_toggle(c, the_window, geom.s > 0 ? geom.s : 1);
        vpanes_lit(&skin);
        if (c == SKIN_XY) shown.drawn = false; // its light is not in skin
        title_bars();
        redraw();
    } else if (c == SKIN_MIC) {
        post_window_button(6); // lua/core/menu.lua: live input on or off
    } else if (c == SKIN_MAIDEN) {
        ShellExecuteA(NULL, "open", "http://127.0.0.1:5000/maiden", NULL, NULL, SW_SHOWNORMAL);
    }
}

// coming back to any Noodles window brings the others with it. they keep their order, none of
// them takes the keyboard, and a minimized one stays down
static void raise_all(Uint32 focused) {
    std::vector<HWND> ours; // top first
    EnumThreadWindows(GetCurrentThreadId(), [](HWND h, LPARAM list) -> BOOL {
        char cls[32] = "";
        GetClassNameA(h, cls, sizeof(cls));
        if (IsWindowVisible(h) && !IsIconic(h) && !strcmp(cls, "SDL_app")) ((std::vector<HWND> *)list)->push_back(h);
        return TRUE;
    }, (LPARAM)&ours);
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    SDL_Window *win = SDL_GetWindowFromID(focused);
    if (!win || !SDL_GetWindowWMInfo(win, &info)) return;
    const UINT stay = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    for (size_t i = ours.size(); i-- > 0;) {
        if (ours[i] != info.info.win.window) SetWindowPos(ours[i], HWND_TOP, 0, 0, 0, 0, stay);
    }
    SetWindowPos(info.info.win.window, HWND_TOP, 0, 0, 0, 0, stay);
}

static void button_up(void) {
    if (held_key) post_key(held_key, 0);
    held_key = 0;
    if (drag_enc || drag_fader) SDL_CaptureMouse(SDL_FALSE);
    drag_enc = 0;
    drag_fader = false;
}

static void handle_key(const SDL_KeyboardEvent *k) {
    window_key_event_t out;
    if (!window_keys_process(&keys, (int)k->keysym.scancode, k->type == SDL_KEYDOWN, k->repeat,
                             (k->keysym.mod & KMOD_ALT) != 0, (k->keysym.mod & KMOD_SHIFT) != 0, &out)) {
        return;
    }
    // WK_HID (typing) needs the keyboard device, not ported yet
    if (out.kind == WK_KEY) post_key(out.n, out.value);
    else if (out.kind == WK_ENC) {
        // one press is one step (lua/core/norns.lua); the drawn knob turns here
        post_enc(out.n + 10, out.value);
        skin.enc_ticks[out.n - 1] += out.value;
        redraw();
    }
}

static Uint32 hw_event;

// any thread
static void hw_changed(int now, bool failed) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = hw_event;
    ev.user.code = now;
    ev.user.data1 = (void *)(intptr_t)failed;
    SDL_PushEvent(&ev);
}

// the hardware script's parameters, for the knobs (lua/core/menu.lua)
static void hw_list(const char *text) {
    const std::string line = "_norns.hw_params([==[" + std::string(text) + "]==])";
    run_lua(line.c_str());
}

static int own_page; // this norns' menu page, while the buttons show the hardware's

static void show_hw(int now, bool failed) {
    run_lua("_norns.hw_changed()");
    skin.page = now == HW_ON ? hw_page_read() : own_page; // the lit page button
    grid_sync();
    grid_changed(NULL);
    vpanes_hw();
    if (now != HW_ON) {
        pthread_mutex_lock(&lock);
        if (mirroring) { // back to our own picture
            set_oled(&own[0][0]);
            remote_frame((const unsigned char *)own, 128 * 4);
        }
        mirroring = false;
        pthread_mutex_unlock(&lock);
    }
    skin.hard = now; // the HARD button's led
    SDL_SetWindowTitle(the_window, now == HW_ON ? "Noodles - controlling the hardware norns" : "Noodles");
    redraw();
    if (failed) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Noodles",
                                 "The hardware norns is not answering, so the knobs and keys are back with Noodles.\n\n"
                                 "Check that it is switched on and on the same Wi-Fi.",
                                 the_window);
    }
}

//--- audio files dropped on the window: copied to dust/audio/dropped, where scripts find them

static Uint32 note_event;
static char drop_note[160];
static int note_count; // only the newest note's timer takes it away

static Uint32 note_over(Uint32, void *which) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = note_event;
    ev.user.data1 = which;
    SDL_PushEvent(&ev);
    return 0;
}

static void take_drop(const char *path) {
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    std::wstring from(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, path, -1, &from[0], n);
    const wchar_t *home = _wgetenv(L"HOME");
    if (sn_take_drop(home ? home : L".", from, drop_note, sizeof(drop_note))) run_lua("_norns.load_dropped()");
    skin.toast = drop_note;
    SDL_AddTimer(4000, note_over, (void *)(intptr_t)++note_count);
    redraw();
}

// kinds above this are the plugin's clicks (SN_*), brought to the window thread
static const int REMOTE = 100;

static void handle_show(int kind, int n, int value) {
    if (kind == REMOTE + 3) { // SN_CLICK
        if (n == 0) { // say again what is lit
            lit_told = -1;
            tell_lit();
        }
        if ((n >= SKIN_PAGE1 && n <= SKIN_MANUAL) || n == SKIN_MUTE || n == SKIN_SETUP || n == SKIN_HARD ||
            n == SKIN_XY) {
            button_press(n);
        }
        return;
    } else if (kind == REMOTE + 4) { // SN_FADER
        fader_set(value < 0 ? 0 : value > 1000 ? 1 : value / 1000.0, false);
        far_until = SDL_GetTicks() + 500;
        return;
    } else if (kind == REMOTE + 5) { // SN_STEP
        char line[48];
        snprintf(line, sizeof(line), "_norns.output_step(%d)", value);
        run_lua(line);
        return;
    } else if (kind == REMOTE + 6) { // SN_RESET
        run_lua("_norns.output_reset()");
        return;
    } else if (kind == REMOTE + 8) { // SN_GRID_KEY
        const int x = n & 15, y = n >> 4;
        int cols = grid_cols, rows = grid_rows;
        if (grid_mirroring) far_read(&cols, &rows, NULL, NULL);
        if (x < cols && y < rows) grid_device_key(x, y, value != 0);
        return;
    } else if (kind == REMOTE + 18) { // a mod's controller moved a knob (n 1-16) or X, Y (17, 18)
        if (n < 1 || n > SN_FOLLOWS) return;
        const int v = value < 0 ? 0 : value > 16383 ? 16383 : value;
        if (n <= 16) knobs[n - 1] = v / 16383.0; // shown only: the mod has told norns itself
        else if (n <= 18) vpanes_xy_follow(n - 17, v / 16383.0);
        else vpanes_xy_amount(n - 19, v);
        remote_follow(n - 1, v);
        stale = true;
        return;
    } else if (kind == REMOTE + 16) { // SN_XY
        char line[48];
        const double v = value < 0 ? 0 : value > 10000 ? 1 : value / 10000.0;
        if (n == 1) snprintf(line, sizeof(line), "_norns.xy(%.4f, nil)", v);
        else snprintf(line, sizeof(line), "_norns.xy(nil, %.4f)", v);
        run_lua(line);
        return;
    } else if (kind == REMOTE + 17) { // SN_XY_MAP
        char line[48];
        if (n < 1 || n > 6) return;
        snprintf(line, sizeof(line), "_norns.xy_assign(%d, %d)", n, value);
        run_lua(line);
        return;
    } else if (kind == REMOTE + 19) { // SN_XY_DEPTH
        char line[48];
        if (n < 1 || n > 6) return;
        snprintf(line, sizeof(line), "_norns.xy_amount(%d, %d)", n, value);
        run_lua(line);
        return;
    } else if (kind == REMOTE + 9) { // SN_GRID_PLUG
        if (n == 2) { // the plugin's size switch
            if (value < 1 || value > 3 || grid_mirroring) return;
            grid_size = value;
            if (!grid_window) plug_grid(vgrid_sizes[value][0], vgrid_sizes[value][1]);
            else return; // the window has its own switch
        } else if (n == 1) {
            if (grid_plugin) return; // asked again
            grid_plugin = true;
        } else {
            grid_rack = value != 0;
        }
        grid_sync();
        grid_changed(NULL); // show it straight away
        return;
    } else if (kind == REMOTE + 10) { // SN_ARC_ENC
        vpanes_arc_turn(n, value);
        return;
    } else if (kind == REMOTE + 11) { // SN_ARC_KEY
        vpanes_arc_push(n, value != 0);
        return;
    } else if (kind == REMOTE + 12) { // SN_ARC_PLUG
        if (n == 1) vpanes_arc_plugin();
        else vpanes_arc_rack(value != 0);
        return;
    } else if (kind == REMOTE + 13) { // SN_DROPPED
        run_lua("_norns.load_dropped()");
        return;
    } else if (kind == REMOTE + 14) { // SN_PARAMS
        char line[48];
        snprintf(line, sizeof(line), "_norns.knob_params(%d)", n ? n : 1);
        run_lua(line);
        return;
    } else if (kind == REMOTE + 15) { // SN_MAP
        char line[64];
        snprintf(line, sizeof(line), "_norns.knob_assign(%d, %d)", n, value);
        run_lua(line);
        return;
    } else if (kind == REMOTE + 7) { // SN_NUDGE: as handle_key does
        if (hw_state() == HW_ON) hw_nudge(n, value);
        else post_enc_here(n + 10, value);
        skin.enc_ticks[n - 1] += value;
        stale = true;
        share_state();
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_PAGE) {
        own_page = n;
        if (hw_state() != HW_ON) skin.page = n;
    } else if (kind == SDL_BRIDGE_SHOW_OUT) {
        if (!drag_fader && SDL_GetTicks() >= far_until) { // while held it is where the mouse is
            skin.out_level = n / 1000.0;
            skin.out_muted = value != 0;
        }
    } else if (kind == SDL_BRIDGE_SHOW_MIC) {
        skin.input = n;
    } else if (n >= 1 && n <= 3 && kind == SDL_BRIDGE_SHOW_KEY) {
        skin.key_down[n - 1] = value != 0;
    } else if (n >= 1 && n <= 3 && kind == SDL_BRIDGE_SHOW_ENC) {
        skin.enc_ticks[n - 1] += value;
    } else {
        return;
    }
    stale = true;
    share_state();
}

static int next_event(SDL_Event *ev) {
    if (stale && (!SDL_PollEvent(NULL) || SDL_GetTicks() - drawn_at > 40)) {
        redraw();
        // counted from the end: a redraw slower than 40 ms (a big window) would otherwise be done
        // after every event, and a turned knob's steps would pile up behind it
        drawn_at = SDL_GetTicks();
    }
    return SDL_WaitEvent(ev);
}

void sdl_bridge_init(void) {
    window_keys_init(&keys);
    // no typing keyboard yet, so the computer keys always drive K1-3 / E1-3
    keys.norns_mode = 1;
    skin.input = SKIN_INPUT_OFF;
    // black unless aluminium was picked
    int style = SKIN_STYLE_FLAT;
    grid_setting(".skin", &style, false);
    skin_set_style(style);
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) fprintf(stderr, "window: SDL_Init failed: %s\n", SDL_GetError());
    create_event = SDL_RegisterEvents(7);
    note_event = create_event + 5;
    names_event = create_event + 6;
    grid_setting(".knobs", &knobs_open, false);
    SDL_InitSubSystem(SDL_INIT_TIMER);
    SDL_AddTimer(300, look_for_names, NULL);
    hw_event = create_event + 4;
    hw_listen(hw_changed, hw_screen, hw_list);
    grid_event = create_event + 3;
    frame_event = create_event + 1;
    show_event = create_event + 2;
    vpanes_init();
    grid_mirror_listen(grid_changed);
    hw_sim_listen([]() { grid_changed(NULL); }, vpanes_arc_changed);
    hw_page_listen([]() {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = hw_event;
        ev.user.code = -1; // only its page changed
        SDL_PushEvent(&ev);
    });
    remote_init(remote_control);
}

// the window thread; returns when the window is closed
void sdl_bridge_run(void) {
    SDL_Event ev;
    while (next_event(&ev)) {
        if (grid_handle(ev)) continue;
        if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
            raise_all(ev.window.windowID);
        }
        if (knobs_handle(ev)) continue;
        if (vpanes_handle(ev)) {
            skin_state_t was = skin;
            vpanes_lit(&skin);
            // closed by its own window: the button goes dark
            if (was.arc_open != skin.arc_open || was.keys_open != skin.keys_open || was.crow_open != skin.crow_open) {
                redraw();
            }
            continue;
        }
        // with the grid open, closing the norns window is not yet SDL_QUIT
        if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_CLOSE) return;
        if (ev.type == SDL_DROPFILE) {
            take_drop(ev.drop.file);
            SDL_free(ev.drop.file);
        } else if (ev.type == note_event) {
            if ((intptr_t)ev.user.data1 == note_count) {
                skin.toast = NULL;
                redraw();
            }
        } else if (ev.type == hw_event) {
            if (ev.user.code >= 0) {
                show_hw(ev.user.code, ev.user.data1 != NULL);
            } else if (hw_state() == HW_ON) {
                skin.page = hw_page_read();
                redraw();
            }
        } else if (ev.type == create_event) {
            int w, h;
            skin_units(&w, &h);
            SDL_Window *win = SDL_CreateWindow("Noodles", SDL_WINDOWPOS_CENTERED,
                                               SDL_WINDOWPOS_CENTERED, w, h, SDL_WINDOW_RESIZABLE);
            pthread_mutex_lock(&lock);
            the_window = created = win;
            create_done = true;
            pthread_cond_signal(&done_cond);
            pthread_mutex_unlock(&lock);
            title_bars();
            fit_window(); // open last time
            redraw();
        } else if (ev.type == frame_event) {
            redraw(true);
        } else if (ev.type == show_event) {
            handle_show(ev.user.code, (int)(intptr_t)ev.user.data1, (int)(intptr_t)ev.user.data2);
        } else if (ev.type == SDL_WINDOWEVENT) {
            redraw();
        } else if (ev.type == SDL_QUIT) {
            return;
        } else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
            handle_key(&ev.key);
        } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
            button_down(ev.button.x, ev.button.y, ev.button.clicks);
        } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_RIGHT) {
            int c = skin_hit(&geom, ev.button.x, ev.button.y);
            if (c == SKIN_MIC) input_menu();
            else if (c == SKIN_NONE) look_menu();
        } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
            button_up();
        } else if (ev.type == SDL_MOUSEMOTION && drag_fader) {
            if (!skin_out_knob()) {
                fader_to(ev.motion.y);
                continue;
            }
            // up and right are louder; 200 units from silence to full
            fader_from += ((ev.motion.x - drag_x) - (ev.motion.y - drag_y)) / (geom.s > 0 ? geom.s : 1) / 200.0;
            fader_from = fader_from < 0 ? 0 : fader_from > 1 ? 1 : fader_from;
            drag_x = ev.motion.x;
            drag_y = ev.motion.y;
            if (fader_from != skin.out_level) fader_set(fader_from);
        } else if (ev.type == SDL_MOUSEMOTION && drag_enc) {
            // up and right turn clockwise
            drag_acc += ((ev.motion.x - drag_x) - (ev.motion.y - drag_y)) / (geom.s > 0 ? geom.s : 1);
            drag_x = ev.motion.x;
            drag_y = ev.motion.y;
            int ticks = (int)(drag_acc / 5.0);
            if (ticks) {
                drag_acc -= ticks * 5.0;
                post_enc(drag_enc, ticks);
            }
        } else if (ev.type == SDL_MOUSEWHEEL && ev.wheel.y) {
            int x, y;
            SDL_GetMouseState(&x, &y);
            int c = skin_hit(&geom, x, y);
            if (c == SKIN_FADER || c == SKIN_MUTE) {
                char line[48];
                snprintf(line, sizeof(line), "_norns.output_step(%d)", ev.wheel.y);
                run_lua(line);
                continue;
            }
            post_enc(c >= SKIN_E1 && c <= SKIN_E3 ? c - SKIN_E1 + 1 : skin_nearest_enc(&geom, x, y), ev.wheel.y);
        }
    }
}
