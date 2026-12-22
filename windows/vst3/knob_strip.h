// the 16 CC knobs under the norns window and the arrow that shows them: the plugin's window and
// Noodles' own draw the same. in layout units, the window 1:1
#pragma once

#include <cairo.h>

#include <cmath>
#include <cstdio>
#include <string>

#include "device_skin.h"
#include "skin_theme.h"

struct knob_strip {
    static constexpr int kKnobs = 16, kSkin = SKIN_H + 2 * SKIN_MARGIN;
    static constexpr int kWidth = SKIN_W + 2 * SKIN_MARGIN, kHeight = kSkin + 280, kRadius = 30;
    static constexpr int kArrowX = kWidth - 50, kArrowY = kSkin - 48;

    static float knobX(int k) { return 111.f + (k % 8) * 118.f; }
    static float knobY(int k) { return kSkin + 82.f + (k / 8) * 112.f; }

    static int knobAt(float x, float y) {
        for (int k = 0; k < kKnobs; k++) {
            const float dx = x - knobX(k), dy = y - knobY(k);
            if (dx * dx + dy * dy <= (kRadius + 6.f) * (kRadius + 6.f)) return k;
        }
        return -1;
    }

    static bool onArrow(float x, float y) {
        return x >= kArrowX - 18 && x <= kArrowX + 18 && y >= kArrowY - 18 && y <= kArrowY + 18;
    }

    // down: there is more under here; up: put it away
    static void arrow(cairo_t *cr, bool open) {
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
    // a parameter's name over its knob, cut to the knob's room
    static void label(cairo_t *cr, double x, double y, std::string name) {
        cairo_select_font_face(cr, "Helvetica Neue", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 12);
        cairo_text_extents_t te;
        bool cut = false;
        for (;;) {
            cairo_text_extents(cr, (cut ? name + "..." : name).c_str(), &te);
            if (te.width <= 108 || name.empty()) break;
            do { // a whole UTF-8 character
                const unsigned char last = name.back();
                name.pop_back();
                if ((last & 0xc0) != 0x80) break;
            } while (!name.empty());
            cut = true;
        }
        text(cr, x, y, 12, (cut ? name + "..." : name).c_str(), FLAT_SOFT);
    }

    static void knob(cairo_t *cr, int k, double v, const std::string &name) {
        const double x = knobX(k), y = knobY(k), r = kRadius, pi = 3.14159265358979;
        const double from = pi * 0.75, sweep = pi * 1.5, a = from + sweep * v;
        char s[16];
        if (name.empty()) {
            snprintf(s, sizeof(s), "CC %d", k + 1);
            text(cr, x, y - r - 17, 12, s, FLAT_DIM);
        } else {
            label(cr, x, y - r - 17, name);
        }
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
};
