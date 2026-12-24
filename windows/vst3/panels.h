// what is in the plugin's grid, arc and X/Y pad windows (popout.h). Noodles shares what is lit (remote_protocol.h) and takes the presses and
// turns, as it does for the Rack modules. everything here is in pixels of the window
#pragma once

#include <windows.h>

#include <cairo.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>

#include "knob_params.h"
#include "remote_protocol.h"
#include "skin_theme.h"
#include "varc_skin.h"
#include "vgrid_skin.h"

class Panels {
  public:
    enum { NONE, GRID, ARC, XY };
    int which = NONE;

    std::function<void(int kind, int n, int value)> send;

    // something to draw since the last time. also asks, now and then, for what is shown
    bool changed() {
        if (which == NONE) return false;
        if (which == XY) {
            with<sn_follow_t>(SN_FOLLOW_NAME, [&](const sn_follow_t *f) {
                follow_.each(*f, [&](int i, int v) {
                    if (i >= 16 && i < 18) at_[i - 16] = v / 16383.0, dirty_ = true;
                    if (i >= 18 && i - 18 != depth_) amount_[i - 18] = v, dirty_ = true;
                });
            });
        }
        if ((which == GRID || which == ARC) && GetTickCount() - asked_ > 1000) {
            asked_ = GetTickCount(); // again, in case Noodles has started since
            send(which == GRID ? SN_GRID_PLUG : SN_ARC_PLUG, 1, 1);
        }
        const uint32_t now = frame();
        return dirty_ || now != drawn_;
    }

    void show(int panel) {
        release();
        which = panel;
        asked_ = 0;
        follow_ = sn_follower();
        dirty_ = true;
    }

    // the X/Y slots' names, from the parameter list
    void names(const sn_params &p) {
        for (int i = 0; i < 6; i++) {
            if (slot_[i] != p.xy[i]) slot_[i] = p.xy[i], dirty_ = true;
            if (amount_[i] != p.xy_amount[i] && i != depth_) amount_[i] = p.xy_amount[i], dirty_ = true;
        }
    }

    void paint(cairo_t *cr, int w, int h) {
        w_ = w, h_ = h;
        dirty_ = false;
        drawn_ = frame();
        flat_rgb(cr, FLAT_BG, 1);
        cairo_paint(cr);
        if (which == GRID) paintGrid(cr);
        else if (which == ARC) paintArc(cr);
        else if (which == XY) paintXY(cr);
    }

    // a press. menu: set to the X/Y slot (0-5) whose parameter is to be picked
    void down(float x, float y, bool right, bool twice, int *menu) {
        *menu = -1;
        if (which == GRID) {
            if (!right) {
                const int size = vgrid_skin_hit_size(&grid_, x, y);
                if (size) {
                    release();
                    send(SN_GRID_PLUG, 2, size);
                    return;
                }
            }
            int c, r;
            if (!vgrid_skin_hit(&grid_, x, y, &c, &r)) return;
            if (right) { // holds the key until it is clicked again
                const bool on = !(held_[r][c] & VGRID_HELD_LATCH);
                held_[r][c] ^= VGRID_HELD_LATCH;
                send(SN_GRID_KEY, c + r * 16, on);
            } else {
                press(c, r);
            }
            dirty_ = true;
        } else if (which == ARC) {
            const int n = varc_skin_hit(&arc_, x, y);
            if (n < 0) return;
            if (right) {
                push_ = n;
                send(SN_ARC_KEY, n, 1);
            } else {
                turn_ = n;
                lastY_ = y;
            }
            dirty_ = true;
        } else if (which == XY) {
            const int slot = slotAt(x, y);
            if (slot >= 0) {
                // right: which parameter. left: drag its amount, double click for all of it
                if (right || slot_[slot].empty()) {
                    *menu = slot;
                } else {
                    depth_ = slot;
                    if (twice) amount_[slot] = 100;
                    from_ = x - y;
                    told_ = -1;
                    dirty_ = true;
                }
            } else if (!right && x >= padX_ && x <= padX_ + pad_ && y >= padY_ && y <= padY_ + pad_) {
                if (twice) {
                    moveTo(0.5, 0.5);
                } else {
                    moving_ = true;
                    move(x, y, false);
                }
            }
        }
    }

    void move(float x, float y, bool shift) {
        if (which == GRID && mouseC_ >= 0) {
            int c, r;
            if (vgrid_skin_hit(&grid_, x, y, &c, &r) && (c != mouseC_ || r != mouseR_)) {
                lift();
                press(c, r);
                dirty_ = true;
            }
        } else if (which == ARC && turn_ >= 0) {
            acc_ += (lastY_ - y) / (arc_.s > 0 ? arc_.s : 1) * 2 * (shift ? 0.25 : 1);
            lastY_ = y;
            turn((int)acc_);
        } else if (which == XY && depth_ >= 0) { // right and up: more
            double a = amount_[depth_] + (x - y - from_) * 100 / slotW_;
            amount_[depth_] = a < 0 ? 0 : a > 100 ? 100 : a;
            from_ = x - y;
            dirty_ = true;
            const int now = (int)lrint(amount_[depth_]); // heard while it is dragged
            if (now != told_ && GetTickCount() - toldAt_ >= 50) {
                send(SN_XY_DEPTH, depth_ + 1, now);
                told_ = now;
                toldAt_ = GetTickCount();
            }
        } else if (which == XY && moving_) {
            const double run = pad_ - 2 * dot_;
            if (run > 0) moveTo((x - padX_ - dot_) / run, 1 - (y - padY_ - dot_) / run);
        }
    }

    bool wheel(float x, float y, int notches) {
        if (which != ARC) return false;
        const int n = varc_skin_hit(&arc_, x, y);
        if (n < 0) return false;
        const int was = turn_;
        turn_ = n;
        turn(notches * 2);
        turn_ = was;
        return true;
    }

    bool holding() const { return mouseC_ >= 0 || turn_ >= 0 || push_ >= 0 || moving_ || depth_ >= 0; }

    // the mouse button came up. latched grid keys stay
    void up() {
        if (mouseC_ >= 0) lift(), dirty_ = true;
        if (push_ >= 0) send(SN_ARC_KEY, push_, 0), push_ = -1, dirty_ = true;
        turn_ = -1;
        moving_ = false;
        if (depth_ >= 0) send(SN_XY_DEPTH, depth_ + 1, (int)lrint(amount_[depth_])), depth_ = -1, dirty_ = true;
    }

    // the panel goes away: let go of everything
    void release() {
        up();
        for (int r = 0; r < VGRID_MAX; r++) {
            for (int c = 0; c < VGRID_MAX; c++) {
                if (held_[r][c] & VGRID_HELD_LATCH) send(SN_GRID_KEY, c + r * 16, 0);
                held_[r][c] = 0;
            }
        }
    }

  private:
    // Noodles' shared memory: opened for each look, as the screen is
    template <class T, class F> static void with(const char *name, F use) {
        HANDLE map = OpenFileMappingA(FILE_MAP_READ, FALSE, name);
        if (!map) return;
        if (const void *p = MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(T))) {
            use((const T *)p);
            UnmapViewOfFile(p);
        }
        CloseHandle(map);
    }

    uint32_t frame() {
        uint32_t f = 0;
        if (which == GRID) with<sn_grid_t>(SN_GRID_NAME, [&](const sn_grid_t *g) { f = g->frame; });
        if (which == ARC) with<sn_arc_t>(SN_ARC_NAME, [&](const sn_arc_t *a) { f = a->frame; });
        return f;
    }

    void paintGrid(cairo_t *cr) {
        uint8_t level[VGRID_MAX][VGRID_MAX] = {};
        int cols = 16, rows = 8, intensity = 15;
        with<sn_grid_t>(SN_GRID_NAME, [&](const sn_grid_t *g) {
            if (g->cols <= 0 || g->rows <= 0) return;
            cols = g->cols > VGRID_MAX ? VGRID_MAX : g->cols;
            rows = g->rows > VGRID_MAX ? VGRID_MAX : g->rows;
            intensity = g->intensity;
            memcpy(level, g->level, sizeof(level));
        });
        vgrid_skin_geom(w_, h_, cols, rows, &grid_);
        vgrid_skin_draw(cr, &grid_, w_, h_, level, intensity, held_, cols * rows > 128 ? 3 : cols * rows > 64 ? 2 : 1);
    }

    void paintArc(cairo_t *cr) {
        uint8_t ring[VARC_RINGS][VARC_LEDS] = {};
        int intensity = 15;
        with<sn_arc_t>(SN_ARC_NAME, [&](const sn_arc_t *a) {
            for (int n = 0; n < VARC_RINGS; n++) turns_[n] = a->turn[n]; // as in Noodles
            if (!a->plugged) return;
            intensity = a->intensity;
            memcpy(ring, a->level, sizeof(ring));
        });
        varc_skin_geom(w_, h_, VARC_RINGS, &arc_);
        varc_skin_draw(cr, &arc_, w_, h_, ring, intensity, turns_, push_ >= 0 ? 1 << push_ : 0);
    }

    // laid out as in Noodles' own window: the square pad, X's and Y's slots under it
    void paintXY(cairo_t *cr) {
        const double s = w_ / 420.0 < h_ / 560.0 ? w_ / 420.0 : h_ / 560.0, ox = (w_ - 420 * s) / 2;
        pad_ = 380 * s, padY_ = 20 * s, padX_ = ox + 20 * s, dot_ = 11 * s;
        slotW_ = 186 * s, slotH_ = 32 * s;
        flat_rgb(cr, FLAT_FACE, 1);
        cairo_rectangle(cr, padX_, padY_, pad_, pad_);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 1.0, 0.69, 0.25);
        cairo_new_path(cr);
        cairo_arc(cr, padX_ + dot_ + at_[0] * (pad_ - 2 * dot_), padY_ + dot_ + (1 - at_[1]) * (pad_ - 2 * dot_),
                  dot_, 0, 2 * 3.14159265358979);
        cairo_fill(cr);
        cairo_select_font_face(cr, "Helvetica Neue", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        for (int axis = 0; axis < 2; axis++) {
            flat_rgb(cr, FLAT_SOFT, 1);
            text(cr, slotX(axis), slotY(0) - 12 * s, slotW_, axis ? "Y" : "X", 13 * s);
            for (int n = 0; n < 3; n++) {
                const std::string &name = slot_[axis * 3 + n];
                flat_rgb(cr, FLAT_FACE, 1);
                cairo_rectangle(cr, slotX(axis), slotY(n), slotW_, slotH_);
                cairo_fill(cr);
                // the amount: a bar from the middle, the whole slot at 100
                const int i = axis * 3 + n;
                const double bar = name.empty() ? 0 : slotW_ * amount_[i] / 100;
                char percent[8];
                snprintf(percent, sizeof(percent), "%d%%", (int)lrint(amount_[i]));
                const char *label = i == depth_ ? percent : name.empty() ? "click to assign" : name.c_str();
                flat_rgb(cr, name.empty() ? FLAT_DIM : FLAT_TEXT, 1);
                text(cr, slotX(axis) + 6 * s, slotY(n) + slotH_ * 0.65, slotW_ - 12 * s, label, 13 * s);
                if (bar > 0) { // dark letters on the lit part
                    cairo_save(cr);
                    cairo_rectangle(cr, slotX(axis) + (slotW_ - bar) / 2, slotY(n), bar, slotH_);
                    cairo_clip(cr);
                    flat_rgb(cr, FLAT_ACCENT, 1);
                    cairo_paint(cr);
                    flat_rgb(cr, FLAT_BG, 1);
                    text(cr, slotX(axis) + 6 * s, slotY(n) + slotH_ * 0.65, slotW_ - 12 * s, label, 13 * s);
                    cairo_restore(cr);
                }
            }
        }
    }

    static void text(cairo_t *cr, double x, double y, double w, const char *s, double size) {
        cairo_save(cr);
        cairo_rectangle(cr, x, y - size - 2, w, size + 8);
        cairo_clip(cr);
        cairo_set_font_size(cr, size);
        cairo_text_extents_t te;
        cairo_text_extents(cr, s, &te);
        cairo_move_to(cr, te.width < w ? x + (w - te.width) / 2 - te.x_bearing : x, y);
        cairo_show_text(cr, s);
        cairo_restore(cr);
    }

    double slotX(int axis) const { return padX_ + axis * (pad_ - slotW_); }
    double slotY(int n) const { return padY_ + pad_ + pad_ * 40 / 380 + n * (slotH_ + pad_ * 4 / 380); }

    int slotAt(float x, float y) const {
        for (int i = 0; i < 6; i++) {
            const double sx = slotX(i / 3), sy = slotY(i % 3);
            if (x >= sx && x <= sx + slotW_ && y >= sy && y <= sy + slotH_) return i;
        }
        return -1;
    }

    // only the way that moved is sent: the other's parameters stay as they are
    void moveTo(double x, double y) {
        const double to[2] = {x < 0 ? 0 : x > 1 ? 1 : x, y < 0 ? 0 : y > 1 ? 1 : y};
        for (int axis = 0; axis < 2; axis++) {
            const int value = (int)lrint(to[axis] * 10000);
            if (value != (int)lrint(at_[axis] * 10000)) send(SN_XY, axis + 1, value);
            at_[axis] = to[axis];
        }
        dirty_ = true;
    }

    void press(int c, int r) {
        mouseC_ = c, mouseR_ = r;
        held_[r][c] |= VGRID_HELD_MOUSE;
        send(SN_GRID_KEY, c + r * 16, 1);
    }

    void lift() {
        held_[mouseR_][mouseC_] &= ~VGRID_HELD_MOUSE;
        if (!held_[mouseR_][mouseC_]) send(SN_GRID_KEY, mouseC_ + mouseR_ * 16, 0);
        mouseC_ = mouseR_ = -1;
    }

    void turn(int ticks) {
        if (turn_ < 0 || !ticks) return;
        acc_ -= ticks;
        send(SN_ARC_ENC, turn_, ticks);
        dirty_ = true;
    }

    int w_ = 0, h_ = 0;
    uint32_t drawn_ = 0;
    DWORD asked_ = 0;
    bool dirty_ = true;

    vgrid_geom_t grid_ = {};
    uint8_t held_[VGRID_MAX][VGRID_MAX] = {};
    int mouseC_ = -1, mouseR_ = -1;

    varc_geom_t arc_ = {};
    double turns_[VARC_RINGS] = {}, acc_ = 0;
    float lastY_ = 0;
    int turn_ = -1, push_ = -1;

    std::string slot_[6];
    double amount_[6] = {100, 100, 100, 100, 100, 100}, from_ = 0;
    int depth_ = -1; // whose amount is being dragged
    int told_ = -1;  // what Noodles has heard of it,
    DWORD toldAt_ = 0; // and when
    sn_follower follow_;
    double at_[2] = {0.5, 0.5};
    double padX_ = 0, padY_ = 0, pad_ = 0, dot_ = 0, slotW_ = 0, slotH_ = 0;
    bool moving_ = false;
};
