// the plugin's picture: the norns window as SoftNorns draws it (device_skin.c, with the state
// and screen SoftNorns shares), and the 16 knobs under it. mouse handling for the norns part.
// no VST here, so that it can be drawn to a picture by itself
#pragma once

#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "device_skin.h"
#include "remote_protocol.h"
#include "skin_theme.h"

class RemoteView {
  public:
    // layout units: the norns window at 1:1, the knobs' strip under it
    static constexpr int kKnobs = 16, kSkin = SKIN_H + 2 * SKIN_MARGIN;
    static constexpr int kWidth = SKIN_W + 2 * SKIN_MARGIN, kHeight = kSkin + 280, kRadius = 30;

    // the knobs' strip is shown after a click on the arrow in the corner
    bool open = false;
    int height() const { return open ? kHeight : kSkin; }

    static float knobX(int k) { return 111.f + (k % 8) * 118.f; }
    static float knobY(int k) { return kSkin + 82.f + (k / 8) * 112.f; }

    RemoteView() {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        sock_ = socket(AF_INET, SOCK_DGRAM, 0);
        oled_ = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 128, 64);
        scale(1);
    }
    ~RemoteView() {
        release();
        cairo_surface_destroy(oled_);
        if (sock_ != INVALID_SOCKET) closesocket(sock_);
        WSACleanup();
    }

    void scale(float s) {
        scale_ = s;
        skin_geom((int)(kWidth * s), (int)(kSkin * s), &geom_);
    }

    static bool running() { return held(SN_RUNNING_NAME); }

    // start "Start SoftNorns.exe" unless it or norns runs already
    static void launch() {
        static DWORD last = 0;
        if (running() || held(SN_LAUNCHER_NAME) || (last && GetTickCount() - last < 15000)) return;
        char path[MAX_PATH];
        DWORD size = sizeof(path);
        if (RegGetValueA(HKEY_CURRENT_USER, SN_REG_KEY, SN_REG_VALUE, RRF_RT_REG_SZ, NULL, path, &size) != 0) return;
        last = GetTickCount();
        ShellExecuteA(NULL, "open", path, NULL, NULL, SW_SHOWMINNOACTIVE);
    }

    // something new to draw since the last paint
    bool changed() {
        uint32_t frame = 0;
        with_screen([&](const sn_screen_t *s) { frame = s->frame; });
        return frame != drawn_ || running() != wasRunning_;
    }

    // the whole picture, cr in pixels; knobs: 16 values 0-1
    void paint(cairo_t *cr, const double *knobs, unsigned buffer) {
        skin_state_t st;
        memset(&st, 0, sizeof(st));
        int style = SKIN_STYLE_FLAT;
        wasRunning_ = running();
        bool screen = false;
        if (wasRunning_) {
            with_screen([&](const sn_screen_t *s) {
                static_assert(sizeof(skin_state_t) <= sizeof(s->state), "state too large");
                drawn_ = s->frame;
                style = s->style;
                memcpy(&st, s->state, sizeof(st));
                st.toast = NULL;
                cairo_surface_flush(oled_);
                unsigned char *data = cairo_image_surface_get_data(oled_);
                for (int y = 0; y < 64; y++) {
                    memcpy(data + y * cairo_image_surface_get_stride(oled_), s->pixels[y], sizeof(s->pixels[y]));
                }
                cairo_surface_mark_dirty(oled_);
                screen = true;
            });
        }
        skin_set_style(style);
        st.hover = SKIN_NONE;

        flat_rgb(cr, FLAT_BG, 1);
        cairo_paint(cr);
        cairo_save(cr);
        cairo_rectangle(cr, 0, 0, geom_.w, geom_.h);
        cairo_clip(cr);
        skin_draw_static(cr, &geom_);
        skin_draw_controls(cr, &geom_, &st);
        if (screen) skin_draw_oled(cr, &geom_, oled_);
        cairo_restore(cr);

        cairo_save(cr);
        cairo_scale(cr, scale_, scale_);
        if (!screen) text(cr, 302, 482, 16, "SoftNorns is not running - click here to start it", FLAT_SOFT);
        char line[48];
        snprintf(line, sizeof(line), "SAFETY BUFFER  %u", buffer);
        arrow(cr);
        if (open) {
            text(cr, kWidth - 110, kSkin + 12, 13, line, FLAT_DIM);
            for (int k = 0; k < kKnobs; k++) knob(cr, k, knobs[k]);
        }
        cairo_restore(cr);
    }

    // x, y in pixels from here on
    bool onArrow(float x, float y) const {
        float dx = x / scale_ - kArrowX, dy = y / scale_ - kArrowY;
        return dx >= -18 && dx <= 18 && dy >= -18 && dy <= 18;
    }

    bool onBuffer(float x, float y) const {
        float ux = x / scale_, uy = y / scale_;
        return open && ux >= kWidth - 210 && uy >= kSkin - 4 && uy <= kSkin + 22;
    }

    // true: the press was for the norns part of the window
    bool down(float x, float y, bool twice) {
        if (y >= kSkin * scale_) return false;
        int c = skin_hit(&geom_, x, y);
        if (!running()) {
            float ux = (x - geom_.ox) / geom_.s, uy = (y - geom_.oy) / geom_.s;
            if (ux >= 77 && ux <= 494 && uy >= 356 && uy <= 576) launch(); // the screen
        } else if (c >= SKIN_K1 && c <= SKIN_K3) {
            key_ = c - SKIN_K1 + 1;
            send(SN_KEY, key_, 1);
        } else if (c >= SKIN_E1 && c <= SKIN_E3) {
            drag_ = c - SKIN_E1 + 1;
            last_ = (y - x) / geom_.s; // up and right turn clockwise
        } else if (c == SKIN_FADER) {
            if (twice) {
                send(SN_RESET, 0, 0);
            } else {
                fader_ = true;
                fader(y);
            }
        } else if (c != SKIN_NONE) {
            send(SN_CLICK, c, 0);
        }
        return true;
    }

    void move(float x, float y) {
        if (fader_) fader(y);
        if (!drag_) return;
        int steps = (int)((last_ - (y - x) / geom_.s) / 5);
        if (steps) {
            last_ -= steps * 5;
            send(SN_ENC, drag_, steps);
        }
    }

    bool holding() const { return key_ || drag_ || fader_; }

    void release() {
        if (key_) send(SN_KEY, key_, 0);
        key_ = drag_ = 0;
        fader_ = false;
    }

    bool wheel(float x, float y, int notches) {
        if (y >= kSkin * scale_) return false;
        int c = skin_hit(&geom_, x, y);
        if (c == SKIN_FADER || c == SKIN_MUTE) {
            send(SN_STEP, 0, notches);
        } else {
            send(SN_ENC, c >= SKIN_E1 && c <= SKIN_E3 ? c - SKIN_E1 + 1 : skin_nearest_enc(&geom_, x, y), notches);
        }
        return true;
    }

  private:
    static constexpr int kArrowX = kWidth - 50, kArrowY = kSkin - 48;

    // down: there is more under here; up: put it away
    void arrow(cairo_t *cr) const {
        const double up = open ? -1 : 1;
        cairo_new_path(cr);
        cairo_move_to(cr, kArrowX - 9, kArrowY - 4 * up);
        cairo_line_to(cr, kArrowX, kArrowY + 5 * up);
        cairo_line_to(cr, kArrowX + 9, kArrowY - 4 * up);
        cairo_set_line_width(cr, 3);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        flat_rgb(cr, open ? FLAT_ACCENT : FLAT_SOFT, 1);
        cairo_stroke(cr);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    }

    static void text(cairo_t *cr, double x, double y, double size, const char *s, unsigned rgb) {
        cairo_select_font_face(cr, "Segoe UI", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, size);
        cairo_text_extents_t te;
        cairo_text_extents(cr, s, &te);
        cairo_move_to(cr, x - te.width / 2 - te.x_bearing, y - te.height / 2 - te.y_bearing);
        flat_rgb(cr, rgb, 1);
        cairo_show_text(cr, s);
    }

    // a CC knob: the scale lit up to the value, 270 degrees from bottom left
    static void knob(cairo_t *cr, int k, double v) {
        const double x = knobX(k), y = knobY(k), r = kRadius, pi = 3.14159265358979;
        const double from = pi * 0.75, sweep = pi * 1.5, a = from + sweep * v;
        char s[16];
        snprintf(s, sizeof(s), "CC %d", k + 1);
        text(cr, x, y - r - 17, 12, s, FLAT_DIM);
        cairo_set_line_width(cr, 3);
        cairo_new_path(cr);
        cairo_arc(cr, x, y, r + 5, from, from + sweep);
        flat_rgb(cr, FLAT_LINE, 1);
        cairo_stroke(cr);
        if (v > 0) {
            cairo_arc(cr, x, y, r + 5, from, a);
            flat_rgb(cr, FLAT_ACCENT, 1);
            cairo_stroke(cr);
        }
        cairo_pattern_t *p = cairo_pattern_create_linear(0, y - r, 0, y + r);
        cairo_pattern_add_color_stop_rgb(p, 0, 0.27, 0.27, 0.30);
        cairo_pattern_add_color_stop_rgb(p, 1, 0.13, 0.13, 0.15);
        cairo_new_path(cr);
        cairo_arc(cr, x, y, r, 0, 2 * pi);
        cairo_set_source(cr, p);
        cairo_fill(cr);
        cairo_pattern_destroy(p);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_move_to(cr, x + cos(a) * r * 0.4, y + sin(a) * r * 0.4);
        cairo_line_to(cr, x + cos(a) * r * 0.8, y + sin(a) * r * 0.8);
        flat_rgb(cr, FLAT_ACCENT, 1);
        cairo_stroke(cr);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
        snprintf(s, sizeof(s), "%.1f", v * 127);
        text(cr, x, y + r + 16, 12, s, FLAT_TEXT);
    }

    static bool held(const char *name) {
        HANDLE h = OpenMutexA(SYNCHRONIZE, FALSE, name);
        if (h) CloseHandle(h);
        return h != NULL;
    }

    // opened for each look, so that nothing of a closed SoftNorns stays behind
    template <class F> static void with_screen(F use) {
        HANDLE map = OpenFileMappingA(FILE_MAP_READ, FALSE, SN_SCREEN_NAME);
        if (!map) return;
        if (const void *p = MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(sn_screen_t))) {
            use((const sn_screen_t *)p);
            UnmapViewOfFile(p);
        }
        CloseHandle(map);
    }

    void fader(float y) { send(SN_FADER, 0, (int)lrint(skin_fader_value(&geom_, y) * 1000)); }

    void send(int kind, int n, int value) {
        sn_control_t c = {(uint8_t)kind, (uint8_t)n, (int16_t)value};
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(SN_REMOTE_PORT);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sendto(sock_, (const char *)&c, sizeof(c), 0, (sockaddr *)&addr, sizeof(addr));
    }

    SOCKET sock_ = INVALID_SOCKET;
    cairo_surface_t *oled_ = NULL;
    skin_geom_t geom_ = {};
    float scale_ = 1, last_ = 0;
    uint32_t drawn_ = 0;
    bool wasRunning_ = false, fader_ = false;
    int key_ = 0, drag_ = 0;
};
