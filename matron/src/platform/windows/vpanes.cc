/*
 * the virtual arc, keyboard and crow on Windows, drawn by the macOS port's skins and used
 * the same way (platform/macos/sdl_bridge.cc):
 *  - ARC: drag round a knob or use the wheel to turn it; press its top (or right-click it)
 *    to push it. shift makes turns finer.
 *  - KEYS: a MIDI device, "Noodles keys". click a key (right-click latches it); with the
 *    window in front the computer keyboard plays it.
 *  - CROW: a simulated crow. drag an input or use the wheel to set its voltage, double-click
 *    for 0 V, right-click to hold it at 5 V.
 */
#include <cairo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <SDL2/SDL_syswm.h>
#include <windows.h>

#include "event_types.h"
#include "events.h"

#include "device_list.h"
#include "midi_ports.h"
#include "remote_win.h"
#include "varc_skin.h"
#include "vcrow_skin.h"
#include "vcrow_win.h"
#include "vgrid_win.h"
#include "vkeys_skin.h"
#include "vpanes.h"
#include "hw_norns.h"
#include "skin_theme.h"
#include "../../../../windows/vst3/drop_sample.h"
#include "../../../../windows/vst3/knob_menu.h"
#include "../../../../windows/vst3/remote_protocol.h"

namespace {

struct pane {
    SDL_Window *win;
    cairo_surface_t *canvas;
    SDL_Surface *surface;
    int w, h;
};

pane arc_pane, keys_pane, crow_pane;
Uint32 redraw_event;
SDL_atomic_t arc_pending, crow_pending;

//--- windows

enum side { RIGHT, BELOW, LEFT };

bool pane_open(pane *p, const char *title, int uw, int uh, SDL_Window *main_window, double scale, side where) {
    int w = (int)(uw * scale), h = (int)(uh * scale), x, y, mw, mh;
    SDL_GetWindowPosition(main_window, &x, &y);
    SDL_GetWindowSize(main_window, &mw, &mh);
    if (where == RIGHT) x += mw + 8;
    else if (where == LEFT) x -= w + 8;
    else x += (mw - w) / 2, y += mh + 32;
    SDL_Rect area;
    if (SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(main_window), &area) == 0) {
        if (w > area.w) h = h * area.w / w, w = area.w;
        if (h > area.h - 40) w = w * (area.h - 40) / h, h = area.h - 40;
        if (x + w > area.x + area.w) x = area.x + area.w - w;
        if (x < area.x) x = area.x;
        if (y + h > area.y + area.h) y = area.y + area.h - h;
        if (y < area.y + 32) y = area.y + 32;
    }
    p->win = SDL_CreateWindow(title, x, y, w, h, SDL_WINDOW_RESIZABLE);
    if (!p->win) fprintf(stderr, "window: %s: %s\n", title, SDL_GetError());
    return p->win != NULL;
}

void pane_free_canvas(pane *p) {
    if (p->surface) SDL_FreeSurface(p->surface);
    if (p->canvas) cairo_surface_destroy(p->canvas);
    p->surface = NULL;
    p->canvas = NULL;
    p->w = p->h = 0;
}

void pane_close(pane *p) {
    pane_free_canvas(p);
    if (p->win) SDL_DestroyWindow(p->win);
    p->win = NULL;
}

cairo_t *pane_begin(pane *p) {
    if (!p->win) return NULL;
    SDL_Surface *dst = SDL_GetWindowSurface(p->win);
    if (!dst) return NULL;
    if (!p->canvas || p->w != dst->w || p->h != dst->h) {
        pane_free_canvas(p);
        p->w = dst->w;
        p->h = dst->h;
        p->canvas = cairo_image_surface_create(CAIRO_FORMAT_RGB24, p->w, p->h);
        p->surface = SDL_CreateRGBSurfaceWithFormatFrom(cairo_image_surface_get_data(p->canvas), p->w, p->h, 32,
                                                        cairo_image_surface_get_stride(p->canvas),
                                                        SDL_PIXELFORMAT_RGB888);
    }
    return cairo_create(p->canvas);
}

void pane_end(pane *p, cairo_t *cr) {
    cairo_destroy(cr);
    cairo_surface_flush(p->canvas);
    SDL_BlitSurface(p->surface, NULL, SDL_GetWindowSurface(p->win), NULL);
    SDL_UpdateWindowSurface(p->win);
}

// from a device thread: redraw on the window thread
void post_redraw(void *ctx) {
    SDL_atomic_t *pending = (SDL_atomic_t *)ctx;
    if (SDL_AtomicSet(pending, 1) == 0) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = redraw_event;
        if (SDL_PushEvent(&ev) < 1) SDL_AtomicSet(pending, 0);
    }
}

double turn_factor(void) {
    return (SDL_GetModState() & KMOD_SHIFT) ? 0.25 : 1;
}

double wheel_steps(const SDL_MouseWheelEvent &w) {
    double dy = w.preciseY != 0 ? w.preciseY : w.y;
    return w.direction == SDL_MOUSEWHEEL_FLIPPED ? -dy : dy;
}

//--- arc

// lua/core/startup.lua tells an arc from a grid by its name: "monome arc..."
const char ARC_NAME[] = "monome arc virtual";
const double ARC_TICKS_PER_TURN = 1024, ARC_DRAG_TICKS = 2, ARC_WHEEL_TICKS = 2;

vgrid_device_t *arc;
varc_geom_t arc_geom;
double arc_turns[VARC_RINGS], arc_acc[VARC_RINGS], arc_last;
sn_arc_dot_t arc_dots[VARC_RINGS];
uint32_t arc_pad_at; // when the X/Y pad or a CC knob last moved
int arc_pushed, arc_drag = -1;
bool arc_rack; // the Rack module wants the arc
bool arc_plugin; // the DAW plugin's window does

void arc_redraw(void) {
    SDL_AtomicSet(&arc_pending, 0);
    if (!arc) return;
    uint8_t ring[VARC_RINGS][VARC_LEDS];
    int intensity;
    vgrid_rings(arc, ring, &intensity);
    if (hw_state() == HW_ON) { // the hardware norns' script's
        hw_arc_read(ring);
        intensity = 15;
    }
    static_assert(sizeof ring == 256, "the module expects 4 x 64");
    for (int n = 0; n < VARC_RINGS; n++) sn_arc_follow(&arc_dots[n], &arc_turns[n], ring[n], SDL_GetTicks(), arc_pad_at);
    remote_arc(&ring[0][0], intensity, arc_turns);
    cairo_t *cr = pane_begin(&arc_pane);
    if (!cr) return;
    varc_skin_geom(arc_pane.w, arc_pane.h, VARC_RINGS, &arc_geom);
    varc_skin_draw(cr, &arc_geom, arc_pane.w, arc_pane.h, ring, intensity, arc_turns, arc_pushed);
    pane_end(&arc_pane, cr);
}

void arc_push(int n, int down) {
    int bit = 1 << n;
    if (!!(arc_pushed & bit) == !!down) return;
    arc_pushed ^= bit;
    if (hw_state() == HW_ON) hw_arc_key(n, down);
    else vgrid_enc_key(arc, n, down);
    arc_redraw();
}

void arc_turn(int n, double ticks) {
    arc_acc[n] += ticks;
    int t = (int)arc_acc[n];
    if (t) {
        arc_acc[n] -= t;
        if (hw_state() == HW_ON) hw_arc_turn(n, t);
        else vgrid_enc(arc, n, t);
        arc_turns[n] += t / ARC_TICKS_PER_TURN;
        arc_dots[n].turned = SDL_GetTicks();
        arc_redraw();
    }
}

// one virtual arc, seen by its window, the Rack module or both
void arc_unplug(void) {
    if (!arc) return;
    // norns lets go of the device first
    dev_list_remove(DEV_TYPE_MONOME, vgrid_path(arc));
    vgrid_close(arc);
    arc = NULL;
    remote_arc(NULL, 0, NULL);
}

void arc_plug(void) {
    if (hw_state() == HW_ON) hw_sim();
    if (arc) return;
    arc = vgrid_open_arc(ARC_NAME, VARC_RINGS, post_redraw, &arc_pending);
    dev_list_add(DEV_TYPE_MONOME, vgrid_path(arc), strdup(ARC_NAME), NULL);
    arc_redraw();
}

void arc_close(void) {
    if (arc) for (int n = 0; n < VARC_RINGS; n++) arc_push(n, 0);
    if (arc_drag >= 0) SDL_CaptureMouse(SDL_FALSE);
    arc_drag = -1;
    if (!arc_rack && !arc_plugin) arc_unplug();
    pane_close(&arc_pane);
}

void arc_open(SDL_Window *main_window, double scale) {
    int uw, uh;
    varc_skin_units(VARC_RINGS, &uw, &uh);
    if (!pane_open(&arc_pane, "Noodles arc", uw, uh, main_window, scale, BELOW)) return;
    arc_plug();
    arc_redraw();
}

// right click beside the rings: which knob of a MIDI controller turns each one
// (lua/core/menu.lua learns and keeps them)
void arc_midi_menu(void) {
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(arc_pane.win, &info)) return;
    HWND hwnd = info.info.win.window;
    HMENU menu = CreatePopupMenu();
    AppendMenuA(menu, MF_STRING | MF_GRAYED, 0, "MIDI: click, then turn or press the control");
    for (int n = 0; n < VARC_RINGS; n++) {
        HMENU ring = CreatePopupMenu();
        AppendMenuA(ring, MF_STRING, 10 + n, "Learn an endless (relative) knob");
        AppendMenuA(ring, MF_STRING, 20 + n, "Learn a normal knob");
        AppendMenuA(ring, MF_STRING, 30 + n, "Learn the push button");
        char name[16];
        snprintf(name, sizeof(name), "Ring %d", n + 1);
        AppendMenuA(menu, MF_POPUP, (UINT_PTR)ring, name);
    }
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuA(menu, MF_STRING, 1, "Back to CC 17-20 (turn) and 21-24 (push)");
    POINT at;
    GetCursorPos(&at);
    SetForegroundWindow(hwnd);
    const int picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, 0, hwnd, NULL);
    DestroyMenu(menu);
    if (!picked) return;
    char line[64];
    if (picked == 1) snprintf(line, sizeof(line), "_norns.arc_midi_reset()");
    else snprintf(line, sizeof(line), "_norns.arc_learn(%d, %d)", picked % 10 + 1, picked / 10);
    union event_data *ev = event_data_new(EVENT_EXEC_CODE_LINE);
    ev->exec_code_line.line = strdup(line);
    event_post(ev);
}

// left drag on a knob turns it, up for clockwise; right button (or ctrl + left) pushes it
void arc_button(const SDL_MouseButtonEvent &b) {
    int n = varc_skin_hit(&arc_geom, b.x, b.y);
    bool down = b.type == SDL_MOUSEBUTTONDOWN;
    if (n < 0 && down && b.button == SDL_BUTTON_RIGHT) {
        arc_midi_menu();
        return;
    }
    if (b.button == SDL_BUTTON_LEFT && down && !(SDL_GetModState() & KMOD_CTRL)) {
        if (n >= 0 && arc_drag < 0) {
            arc_drag = n;
            arc_last = b.y;
            SDL_CaptureMouse(SDL_TRUE);
        }
    } else if (b.button == SDL_BUTTON_LEFT && !down && arc_drag >= 0) {
        arc_drag = -1;
        SDL_CaptureMouse(SDL_FALSE);
    } else if (down && n >= 0) {
        arc_push(n, 1);
    } else if (!down) {
        for (int i = 0; i < VARC_RINGS; i++) arc_push(i, 0);
    }
}

void arc_motion(const SDL_MouseMotionEvent &m) {
    if (arc_drag < 0) return;
    double up = (arc_last - m.y) / (arc_geom.s > 0 ? arc_geom.s : 1);
    arc_last = m.y;
    arc_turn(arc_drag, up * ARC_DRAG_TICKS * turn_factor());
}

//--- keys

bool keys_on;
vkeys_state_t vk;
vkeys_geom_t keys_geom;
int keys_mouse = -1;
int keys_sounding[VKEYS_N];
char keys_labels[VKEYS_N][16];

void keys_redraw(void) {
    cairo_t *cr = keys_on ? pane_begin(&keys_pane) : NULL;
    if (!cr) return;
    vkeys_skin_geom(keys_pane.w, keys_pane.h, &keys_geom);
    vkeys_skin_draw(cr, &keys_geom, keys_pane.w, keys_pane.h, &vk);
    pane_end(&keys_pane, cr);
}

void keys_send(int status, int d1, int d2) {
    unsigned char m[3] = {(unsigned char)status, (unsigned char)d1, (unsigned char)d2};
    noodles_keys_send(m, sizeof m);
}

void keys_hold(int k, int bit, int velocity) {
    if (vk.held[k] == 0) {
        int note = vkeys_note(&vk, k);
        if (note >= 0 && note <= 127) {
            keys_send(0x90, note, velocity < 1 ? 1 : (velocity > 127 ? 127 : velocity));
            keys_sounding[k] = note;
        }
    }
    vk.held[k] |= bit;
}

// the note ends when the last hold lets go
void keys_release(int k, int bits) {
    if (vk.held[k] == 0) return;
    vk.held[k] &= ~bits;
    if (vk.held[k] == 0 && keys_sounding[k] >= 0) {
        keys_send(0x80, keys_sounding[k], 0);
        keys_sounding[k] = -1;
    }
}

void keys_release_all(int bits) {
    for (int k = 0; k < VKEYS_N; k++) keys_release(k, bits);
}

const int KEYS_ALL = VKEYS_HELD_MOUSE | VKEYS_HELD_LATCH | VKEYS_HELD_TYPED;

void keys_control(int c) {
    if (c == VK_OCT_DOWN || c == VK_OCT_UP) {
        int o = vk.octave + (c == VK_OCT_UP ? 1 : -1);
        if (o >= VKEYS_OCT_MIN && o <= VKEYS_OCT_MAX) {
            keys_release_all(KEYS_ALL);
            keys_mouse = -1;
            vk.octave = o;
        }
    } else if (c == VK_VEL_DOWN) {
        vk.velocity = vk.velocity > 20 ? vk.velocity - 10 : 10;
    } else if (c == VK_VEL_UP) {
        vk.velocity = vk.velocity < 117 ? vk.velocity + 10 : 127;
    } else if (c == VK_LATCH) {
        vk.latch = !vk.latch;
        if (!vk.latch) keys_release_all(VKEYS_HELD_LATCH);
    }
    keys_redraw();
}

void keys_close(void) {
    keys_release_all(KEYS_ALL);
    Sleep(20); // let the note-offs through before the device goes
    dev_list_remove(DEV_TYPE_MIDI, KEYS_MIDI_PATH);
    keys_on = false;
    keys_mouse = -1;
    pane_close(&keys_pane);
}

void keys_open(SDL_Window *main_window, double scale) {
    int uw, uh;
    vkeys_skin_units(&uw, &uh);
    if (!pane_open(&keys_pane, "Noodles keys", uw, uh, main_window, scale, LEFT)) return;
    if (!vk.velocity) vk.octave = 3, vk.velocity = 100;
    memset(vk.held, 0, sizeof vk.held);
    for (int k = 0; k < VKEYS_N; k++) {
        keys_sounding[k] = -1;
        int usage = vkeys_typed_usage(k);
        vk.typed_label[k] = NULL;
        if (usage < 0) continue;
        // the letter printed on this key of the user's keyboard layout
        const char *name = SDL_GetKeyName(SDL_GetKeyFromScancode((SDL_Scancode)usage));
        if (name && name[0] && strlen(name) < sizeof keys_labels[k]) {
            strcpy(keys_labels[k], name);
            vk.typed_label[k] = keys_labels[k];
        }
    }
    vk.hover = vk.button_down = VK_NONE;
    keys_on = true;
    dev_list_add(DEV_TYPE_MIDI, KEYS_MIDI_PATH, strdup(KEYS_MIDI_NAME), NULL);
    keys_redraw();
}

void keys_button(const SDL_MouseButtonEvent &b) {
    int key = -1, vel = 0;
    int c = vkeys_skin_hit(&keys_geom, b.x, b.y, &key, &vel);
    bool right = b.button == SDL_BUTTON_RIGHT || (SDL_GetModState() & KMOD_CTRL);
    if (b.type == SDL_MOUSEBUTTONDOWN) {
        if (c != VK_KEY) {
            if (c != VK_NONE && b.button == SDL_BUTTON_LEFT) vk.button_down = c;
        } else if (right || vk.latch) {
            if (vk.held[key] & VKEYS_HELD_LATCH) keys_release(key, VKEYS_HELD_LATCH);
            else keys_hold(key, VKEYS_HELD_LATCH, vel);
        } else if (b.button == SDL_BUTTON_LEFT && keys_mouse < 0) {
            keys_hold(key, VKEYS_HELD_MOUSE, vel);
            keys_mouse = key;
        }
        keys_redraw();
        return;
    }
    if (b.button != SDL_BUTTON_LEFT) return;
    if (vk.button_down != VK_NONE) {
        int down = vk.button_down;
        vk.button_down = VK_NONE;
        if (c == down) keys_control(c);
    }
    if (keys_mouse >= 0) {
        keys_release(keys_mouse, VKEYS_HELD_MOUSE);
        keys_mouse = -1;
    }
    keys_redraw();
}

void keys_motion(const SDL_MouseMotionEvent &m) {
    int key = -1, vel = 0;
    int c = vkeys_skin_hit(&keys_geom, m.x, m.y, &key, &vel);
    if (keys_mouse >= 0) {
        // dragging across keys plays them one after the other
        if (c == VK_KEY && key != keys_mouse) {
            keys_release(keys_mouse, VKEYS_HELD_MOUSE);
            keys_hold(key, VKEYS_HELD_MOUSE, vel);
            keys_mouse = key;
            keys_redraw();
        }
        return;
    }
    int hover = c == VK_KEY ? VK_KEY + key : c;
    if (hover != vk.hover) {
        vk.hover = hover;
        keys_redraw();
    }
}

void keys_typed(const SDL_KeyboardEvent &k) {
    if (k.repeat) return;
    bool down = k.type == SDL_KEYDOWN;
    int control = VK_NONE;
    int key = vkeys_typed((int)k.keysym.scancode, &control);
    if (control != VK_NONE) {
        if (down) keys_control(control);
    } else if (key >= 0 && key < VKEYS_N) {
        if (down) keys_hold(key, VKEYS_HELD_TYPED, vk.velocity);
        else keys_release(key, VKEYS_HELD_TYPED);
        keys_redraw();
    }
}

//--- crow

const char CROW_NAME[] = "crow (virtual)";
// volts per pixel of drag and per wheel notch; right-click holds an input at the gate voltage
const double CROW_DRAG_VOLTS = 0.05, CROW_WHEEL_VOLTS = 0.1, CROW_GATE_VOLTS = 5;

vcrow_device_t *crow;
vcrow_geom_t crow_geom;
double crow_knob[VCROW_INPUTS];
int crow_held, crow_drag = -1;

void crow_redraw(void) {
    SDL_AtomicSet(&crow_pending, 0);
    cairo_t *cr = crow ? pane_begin(&crow_pane) : NULL;
    if (!cr) return;
    vcrow_skin_geom(crow_pane.w, crow_pane.h, &crow_geom);
    static vcrow_view_t view;
    vcrow_view(crow, &view);
    vcrow_skin_draw(cr, &crow_geom, crow_pane.w, crow_pane.h, &view, crow_held);
    pane_end(&crow_pane, cr);
}

void crow_close(void) {
    dev_list_remove(DEV_TYPE_CROW, vcrow_path(crow));
    vcrow_close(crow);
    crow = NULL;
    pane_close(&crow_pane);
    crow_held = 0;
    crow_drag = -1;
}

void crow_open(SDL_Window *main_window, double scale) {
    // the firmware is norns' own lua/core/crow/virtual.lua, in the norns home
    const char *home = getenv("HOME");
    std::string lua_dir = std::string(home ? home : ".") + "/norns/lua";
    int uw, uh;
    vcrow_skin_units(&uw, &uh);
    if (!pane_open(&crow_pane, "Noodles crow", uw, uh, main_window, scale, RIGHT)) return;
    crow = vcrow_open(lua_dir.c_str(), post_redraw, &crow_pending);
    if (!crow) {
        fprintf(stderr, "window: virtual crow failed\n");
        pane_close(&crow_pane);
        return;
    }
    for (int n = 0; n < VCROW_INPUTS; n++) vcrow_set_input(crow, n, crow_knob[n]);
    dev_list_add(DEV_TYPE_CROW, vcrow_path(crow), strdup(CROW_NAME), NULL);
    crow_redraw();
}

void crow_set(int n, double v) {
    crow_knob[n] = v < -5 ? -5 : (v > 10 ? 10 : v);
    if (!(crow_held & (1 << n))) vcrow_set_input(crow, n, crow_knob[n]);
    crow_redraw();
}

void crow_button(const SDL_MouseButtonEvent &b) {
    if (b.type == SDL_MOUSEBUTTONUP) {
        if (crow_drag >= 0 && b.button == SDL_BUTTON_LEFT) {
            crow_drag = -1;
            SDL_CaptureMouse(SDL_FALSE);
        }
        if (crow_held) {
            for (int n = 0; n < VCROW_INPUTS; n++) {
                if (crow_held & (1 << n)) vcrow_set_input(crow, n, crow_knob[n]);
            }
            crow_held = 0;
            crow_redraw();
        }
        return;
    }
    int n = vcrow_skin_hit(&crow_geom, b.x, b.y);
    if (n < 0) return;
    if (b.button == SDL_BUTTON_LEFT && !(SDL_GetModState() & KMOD_CTRL)) {
        if (b.clicks >= 2) {
            crow_set(n, 0);
        } else if (crow_drag < 0) {
            crow_drag = n;
            SDL_CaptureMouse(SDL_TRUE);
        }
    } else if (!(crow_held & (1 << n))) {
        crow_held |= 1 << n;
        vcrow_set_input(crow, n, CROW_GATE_VOLTS);
        crow_redraw();
    }
}

//--- the X/Y pad: each way turns up to three of the script's parameters (lua/core/menu.lua)

pane xy_pane;
const int XY_W = 420, XY_H = 560, XY_PAD = 380, XY_EDGE = 20;
const int XY_DOT = 11, XY_RUN = XY_PAD - 2 * XY_DOT; // the dot stays inside the pad
const int XY_SLOT_Y = 440, XY_SLOT_H = 32, XY_SLOT_W = 186;
double xy_at[2] = {0.5, 0.5}; // 0-1, x from the left, y from the bottom
double xy_sent[2] = {0.5, 0.5};
bool xy_drag;
int xy_slot = -1;           // whose amount is being dragged
double xy_from, xy_amount;  // where the drag began, and the amount now
int xy_told;                // what norns has heard of it,
Uint32 xy_told_at;          // and when
Uint32 xy_sent_at;
sn_params xy_params;
uint64_t xy_read_at = ~0ull;

void xy_lua(const char *line) {
    union event_data *ev = event_data_new(EVENT_EXEC_CODE_LINE);
    ev->exec_code_line.line = strdup(line);
    event_post(ev);
}

// where the pad is inside the window: the drawing is scaled to fit and centred
double xy_scale(double *ox) {
    int w = 0, h = 0;
    SDL_GetWindowSize(xy_pane.win, &w, &h);
    const double s = w / (double)XY_W < h / (double)XY_H ? w / (double)XY_W : h / (double)XY_H;
    *ox = (w - XY_W * s) / 2;
    return s;
}

void xy_text(cairo_t *cr, double x, double y, double w, const char *text, double size) {
    cairo_save(cr);
    cairo_rectangle(cr, x, y - size - 2, w, size + 8);
    cairo_clip(cr);
    cairo_set_font_size(cr, size);
    cairo_text_extents_t te;
    cairo_text_extents(cr, text, &te);
    cairo_move_to(cr, te.width < w ? x + (w - te.width) / 2 - te.x_bearing : x, y);
    cairo_show_text(cr, text);
    cairo_restore(cr);
}

void xy_redraw(void) {
    cairo_t *cr = pane_begin(&xy_pane);
    if (!cr) return;
    double ox;
    const double s = xy_scale(&ox);
    flat_rgb(cr, FLAT_BG, 1);
    cairo_paint(cr);
    cairo_translate(cr, ox, 0);
    cairo_scale(cr, s, s);
    cairo_select_font_face(cr, "Helvetica Neue", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);

    flat_rgb(cr, FLAT_FACE, 1);
    cairo_rectangle(cr, XY_EDGE, XY_EDGE, XY_PAD, XY_PAD);
    cairo_fill(cr);
    const double x = XY_EDGE + XY_DOT + xy_at[0] * XY_RUN, y = XY_EDGE + XY_DOT + (1 - xy_at[1]) * XY_RUN;
    cairo_set_source_rgb(cr, 1.0, 0.69, 0.25);
    cairo_arc(cr, x, y, XY_DOT, 0, 2 * M_PI);
    cairo_fill(cr);

    for (int axis = 0; axis < 2; axis++) {
        const double left = XY_EDGE + axis * (XY_PAD - XY_SLOT_W);
        flat_rgb(cr, FLAT_SOFT, 1);
        xy_text(cr, left, XY_SLOT_Y - 12, XY_SLOT_W, axis ? "Y" : "X", 13);
        for (int n = 0; n < 3; n++) {
            const int slot = axis * 3 + n, top = XY_SLOT_Y + n * (XY_SLOT_H + 4);
            flat_rgb(cr, FLAT_FACE, 1);
            cairo_rectangle(cr, left, top, XY_SLOT_W, XY_SLOT_H);
            cairo_fill(cr);
            const bool has = !xy_params.xy[slot].empty();
            // the amount: a bar from the middle, the whole slot at 100
            const double amount = slot == xy_slot ? xy_amount : xy_params.xy_amount[slot];
            const double bar = has ? XY_SLOT_W * amount / 100 : 0;
            char percent[8];
            snprintf(percent, sizeof(percent), "%d%%", (int)lrint(amount));
            const char *label = slot == xy_slot ? percent : has ? xy_params.xy[slot].c_str() : "click to assign";
            flat_rgb(cr, has ? FLAT_TEXT : FLAT_DIM, 1);
            xy_text(cr, left + 6, top + 21, XY_SLOT_W - 12, label, 13);
            if (bar > 0) { // dark letters on the lit part
                cairo_save(cr);
                cairo_rectangle(cr, left + (XY_SLOT_W - bar) / 2, top, bar, XY_SLOT_H);
                cairo_clip(cr);
                flat_rgb(cr, FLAT_ACCENT, 1);
                cairo_paint(cr);
                flat_rgb(cr, FLAT_BG, 1);
                xy_text(cr, left + 6, top + 21, XY_SLOT_W - 12, label, 13);
                cairo_restore(cr);
            }
        }
    }
    pane_end(&xy_pane, cr);
}

// the slot names follow norns
void xy_follow(void) {
    if (!xy_pane.win) return;
    const std::wstring home = sn_home();
    const uint64_t at = sn_params::written(home);
    if (at == xy_read_at) return;
    if (at && !xy_params.read(home)) return;
    xy_read_at = at;
    xy_redraw();
}

// only the way that moved is sent: the other's parameters stay as they are
void xy_send(bool now) {
    if (!now && SDL_GetTicks() - xy_sent_at < 15) return;
    char x[16] = "nil", y[16] = "nil", line[64];
    if (xy_at[0] != xy_sent[0]) snprintf(x, sizeof(x), "%.5f", xy_at[0]);
    if (xy_at[1] != xy_sent[1]) snprintf(y, sizeof(y), "%.5f", xy_at[1]);
    if (xy_at[0] == xy_sent[0] && xy_at[1] == xy_sent[1]) return;
    xy_sent[0] = xy_at[0];
    xy_sent[1] = xy_at[1];
    xy_sent_at = SDL_GetTicks();
    snprintf(line, sizeof(line), "_norns.xy(%s, %s)", x, y);
    xy_lua(line);
}

void xy_move(int mx, int my) {
    double ox;
    const double s = xy_scale(&ox);
    double x = ((mx - ox) / s - XY_EDGE - XY_DOT) / XY_RUN, y = 1 - (my / s - XY_EDGE - XY_DOT) / XY_RUN;
    xy_at[0] = x < 0 ? 0 : x > 1 ? 1 : x;
    xy_at[1] = y < 0 ? 0 : y > 1 ? 1 : y;
    xy_send(false);
    xy_redraw();
}

void xy_menu(int slot) {
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(xy_pane.win, &info)) return;
    const std::wstring home = sn_home();
    const uint64_t before = sn_params::written(home);
    xy_lua("_norns.knob_params()");
    for (int i = 0; i < 50 && sn_params::written(home) == before; i++) Sleep(10);
    Sleep(10); // all of it
    sn_params p;
    p.read(home);
    // the knob menu, with this slot in the place of knob 1
    p.knob[0] = p.xy[slot];
    for (sn_param &q : p.list) q.knob = q.index == p.xy_index[slot] ? 1 : 0;
    wchar_t head[32];
    swprintf(head, 32, L"%c, slot %d", slot < 3 ? L'X' : L'Y', slot % 3 + 1);
    const int picked = sn_knob_menu(info.info.win.window, 0, p, true, head);
    if (picked < 0) return;
    char line[64];
    snprintf(line, sizeof(line), "_norns.xy_assign(%d, %d)", slot + 1, picked);
    xy_lua(line);
}

void xy_button(const SDL_MouseButtonEvent &b) {
    double ox;
    const double s = xy_scale(&ox);
    const double u = (b.x - ox) / s, v = b.y / s;
    if (b.type == SDL_MOUSEBUTTONUP) {
        if (xy_slot >= 0 && b.button == SDL_BUTTON_LEFT) {
            char line[64];
            snprintf(line, sizeof(line), "_norns.xy_amount(%d, %d)", xy_slot + 1, (int)lrint(xy_amount));
            xy_lua(line);
            xy_params.xy_amount[xy_slot] = (int)lrint(xy_amount);
            xy_slot = -1;
            SDL_CaptureMouse(SDL_FALSE);
            xy_redraw();
        }
        if (xy_drag && b.button == SDL_BUTTON_LEFT) {
            xy_drag = false;
            SDL_CaptureMouse(SDL_FALSE);
            xy_send(true);
        }
        return;
    }
    if (v >= XY_SLOT_Y) {
        const int n = (int)((v - XY_SLOT_Y) / (XY_SLOT_H + 4));
        const int axis = u < XY_W / 2 ? 0 : 1;
        if (n < 0 || n >= 3 || u < XY_EDGE || u > XY_EDGE + XY_PAD) return;
        const int slot = axis * 3 + n;
        // right: which parameter. left: drag its amount, double click for all of it
        if (b.button == SDL_BUTTON_RIGHT || xy_params.xy[slot].empty()) {
            xy_menu(slot);
        } else if (b.button == SDL_BUTTON_LEFT) {
            xy_slot = slot;
            xy_amount = b.clicks >= 2 ? 100 : xy_params.xy_amount[slot];
            xy_from = u - v;
            xy_told = -1;
            SDL_CaptureMouse(SDL_TRUE);
            xy_redraw();
        }
    } else if (b.button == SDL_BUTTON_LEFT && v <= XY_EDGE * 2 + XY_PAD) {
        if (b.clicks >= 2) { // double click: the middle
            xy_at[0] = xy_at[1] = 0.5;
            xy_send(true);
            xy_redraw();
            return;
        }
        xy_drag = true;
        SDL_CaptureMouse(SDL_TRUE);
        xy_move(b.x, b.y);
    }
}

void xy_close(void) {
    if (xy_drag || xy_slot >= 0) SDL_CaptureMouse(SDL_FALSE);
    xy_drag = false;
    xy_slot = -1;
    pane_close(&xy_pane);
    skin_set_xy(0);
}

void xy_open(SDL_Window *main_window, double scale) {
    if (!pane_open(&xy_pane, "Noodles XY", XY_W, XY_H, main_window, scale, LEFT)) return;
    skin_set_xy(1);
    xy_read_at = ~0ull;
    xy_follow();
    xy_redraw();
}

//--- events

Uint32 id_of(const pane &p) {
    return p.win ? SDL_GetWindowID(p.win) : 0;
}

Uint32 window_of(const SDL_Event &ev) {
    switch (ev.type) {
    case SDL_WINDOWEVENT: return ev.window.windowID;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP: return ev.button.windowID;
    case SDL_MOUSEMOTION: return ev.motion.windowID;
    case SDL_MOUSEWHEEL: return ev.wheel.windowID;
    case SDL_KEYDOWN:
    case SDL_KEYUP: return ev.key.windowID;
    default: return 0;
    }
}

} // namespace

void vpanes_init(void) {
    redraw_event = SDL_RegisterEvents(1);
}

void vpanes_toggle(int button, SDL_Window *main_window, double scale) {
    if (button == SKIN_ARC) {
        if (arc_pane.win) arc_close();
        else arc_open(main_window, scale);
    } else if (button == SKIN_KEYS) {
        if (keys_on) keys_close();
        else keys_open(main_window, scale);
    } else if (button == SKIN_CROW) {
        if (crow) crow_close();
        else crow_open(main_window, scale);
    } else if (button == SKIN_XY) {
        if (xy_pane.win) xy_close();
        else xy_open(main_window, scale);
    }
}

void vpanes_arc_rack(bool wanted) {
    arc_rack = wanted;
    if (wanted) arc_plug();
    else if (!arc_pane.win && !arc_plugin) arc_unplug();
}

void vpanes_arc_plugin(void) {
    if (arc_plugin && arc) return; // asked again
    arc_plugin = true;
    arc_plug();
}

void vpanes_arc_turn(int ring, int ticks) {
    if (arc && ring >= 0 && ring < VARC_RINGS) arc_turn(ring, ticks);
}

void vpanes_arc_follow(void) {
    arc_pad_at = SDL_GetTicks();
}

double vpanes_arc_dot(int ring) {
    return ring >= 0 && ring < VARC_RINGS ? arc_turns[ring] : 0;
}

void vpanes_arc_push(int ring, bool down) {
    if (arc && ring >= 0 && ring < VARC_RINGS) arc_push(ring, down);
}

void vpanes_redraw(void) {
    arc_redraw();
    keys_redraw();
    crow_redraw();
    xy_redraw();
}

void vpanes_xy_follow(int axis, double v) {
    if (axis < 0 || axis > 1) return;
    xy_at[axis] = xy_sent[axis] = v;
    if (xy_pane.win) xy_redraw();
}

void vpanes_xy_amount(int slot, int percent) {
    if (slot < 0 || slot > 5 || slot == xy_slot) return;
    xy_params.xy_amount[slot] = percent;
    if (xy_pane.win) xy_redraw();
}

bool vpanes_xy_open(void) {
    return xy_pane.win != NULL;
}

void vpanes_names(void) {
    xy_follow();
}

void vpanes_lit(skin_state_t *skin) {
    skin->arc_open = arc_pane.win != NULL;
    skin->keys_open = keys_on;
    skin->crow_open = crow != NULL;
}

bool vpanes_handle(const SDL_Event &ev) {
    if (ev.type == redraw_event) {
        if (SDL_AtomicGet(&arc_pending)) arc_redraw();
        if (SDL_AtomicGet(&crow_pending)) crow_redraw();
        return true;
    }
    Uint32 id = window_of(ev);
    if (!id) return false;
    if (id == id_of(xy_pane)) {
        if (ev.type == SDL_WINDOWEVENT) {
            if (ev.window.event == SDL_WINDOWEVENT_CLOSE) xy_close();
            else xy_redraw();
        } else if (ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP) {
            xy_button(ev.button);
        } else if (ev.type == SDL_MOUSEMOTION) {
            if (xy_drag) xy_move(ev.motion.x, ev.motion.y);
            if (xy_slot >= 0) { // right and up: more
                double ox;
                const double s = xy_scale(&ox), at = (ev.motion.x - ox) / s - ev.motion.y / s;
                xy_amount += (at - xy_from) * 100 / XY_SLOT_W;
                xy_amount = xy_amount < 0 ? 0 : xy_amount > 100 ? 100 : xy_amount;
                xy_from = at;
                // heard while it is dragged, some 20 times a second
                const int now = (int)lrint(xy_amount);
                if (now != xy_told && SDL_GetTicks() - xy_told_at >= 50) {
                    char line[64];
                    snprintf(line, sizeof(line), "_norns.xy_amount(%d, %d)", xy_slot + 1, now);
                    xy_lua(line);
                    xy_told = now;
                    xy_told_at = SDL_GetTicks();
                }
                xy_redraw();
            }
        } else {
            return false;
        }
        return true;
    }
    bool a = id == id_of(arc_pane), k = id == id_of(keys_pane), c = id == id_of(crow_pane);
    if (!a && !k && !c) return false;
    if (ev.type == SDL_WINDOWEVENT) {
        if (ev.window.event == SDL_WINDOWEVENT_CLOSE) {
            vpanes_toggle(a ? SKIN_ARC : (k ? SKIN_KEYS : SKIN_CROW), NULL, 1);
        } else if (k && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            keys_release_all(VKEYS_HELD_MOUSE | VKEYS_HELD_TYPED); // the ups will not arrive
            keys_mouse = -1;
            keys_redraw();
        } else if (a) {
            arc_redraw();
        } else if (k) {
            keys_redraw();
        } else {
            crow_redraw();
        }
    } else if (ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP) {
        if (a) arc_button(ev.button);
        else if (k) keys_button(ev.button);
        else crow_button(ev.button);
    } else if (ev.type == SDL_MOUSEMOTION) {
        if (a) {
            arc_motion(ev.motion);
        } else if (k) {
            keys_motion(ev.motion);
        } else if (crow_drag >= 0) {
            // up or right is more
            crow_set(crow_drag,
                     crow_knob[crow_drag] + (ev.motion.xrel - ev.motion.yrel) * CROW_DRAG_VOLTS * turn_factor());
        }
    } else if (ev.type == SDL_MOUSEWHEEL && !k) {
        int x, y;
        SDL_GetMouseState(&x, &y);
        double dy = wheel_steps(ev.wheel) * turn_factor();
        int n = a ? varc_skin_hit(&arc_geom, x, y) : vcrow_skin_hit(&crow_geom, x, y);
        if (n >= 0) {
            if (a) arc_turn(n, dy * ARC_WHEEL_TICKS);
            else crow_set(n, crow_knob[n] + dy * CROW_WHEEL_VOLTS);
        }
    } else if ((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) && k) {
        keys_typed(ev.key);
    } else {
        return false; // keys over the arc or crow drive norns, as over the norns window
    }
    return true;
}

void vpanes_hw(void) {
    if (!arc) return;
    if (hw_state() == HW_ON) hw_sim();
    arc_redraw();
}

void vpanes_arc_changed(void) {
    post_redraw(&arc_pending);
}
