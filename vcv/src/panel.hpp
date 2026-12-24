// the norns part of the module: screen, keys, encoders, buttons and VOLUME, drawn in the black
// look of Noodles and working like its window. positions in mm
#pragma once

#include <rack.hpp>

#include <cmath>

#include "skin_theme.h" // the colours
#include "view.h"
#include <cstring>
#include <vector>

struct NornsPanel : rack::widget::OpaqueWidget {
    std::string note; // about a file dropped on the module
    double noteUntil = 0;

    static constexpr float SCREEN_X = 6, SCREEN_Y = 42, SCREEN_W = 76, SCREEN_H = 40;
    static const int BIG = 3;
    std::vector<uint8_t> big;
    static constexpr float MARGIN = 2.5f; // black round the picture, which is twice as wide as high
    // mm in one layout unit of the Noodles window: its knobs and keys are drawn in those
    static constexpr float UNIT = 0.17f;
    struct Spot {
        int id;
        float x, y, w, h; // centre and size
        const char *label;
    };

    static const int CC_BUTTON = 100; // the module's own: not one of norns'
    bool inRack = false; // false: the picture in the module browser
    bool has[4] = {};    // CC, grid, arc, XY are in the rack: their buttons are lit
    int want = 0;        // and the one just pressed, for the widget to add or remove
    NornsView view = {};
    uint32_t frame = 0;
    bool running = false;
    int image = -1;
    uint32_t imageFrame = 0;

    int held = SKIN_NONE; // what the mouse holds
    rack::math::Vec at;   // and where the pointer is
    float turned = 0;
    int typed[4] = {}; // the computer key holding K1-K3 down

    // true: one of norns' computer keys, and used
    bool type(int key, int action, int mods) {
        if (!inRack || !running || (mods & (GLFW_MOD_CONTROL | GLFW_MOD_ALT | GLFW_MOD_SUPER))) return false;
        int code = key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER ? SN_CODE_ENTER
                 : key == GLFW_KEY_ESCAPE ? SN_CODE_ESC : key == GLFW_KEY_BACKSPACE ? SN_CODE_BACKSPACE
                 : key == GLFW_KEY_UP ? SN_CODE_UP : key == GLFW_KEY_DOWN ? SN_CODE_DOWN
                 : key == GLFW_KEY_LEFT ? SN_CODE_LEFT : key == GLFW_KEY_RIGHT ? SN_CODE_RIGHT
                 : key >= GLFW_KEY_SPACE && key <= GLFW_KEY_Z ? key : 0;
        int n = 0, dir = 0, kind = sn_computer_key(code, &n, &dir);
        if (!kind) return false;
        if (kind == SN_NUDGE) {
            if (action != GLFW_RELEASE) view_send(SN_NUDGE, n, mods & GLFW_MOD_SHIFT ? dir * 5 : dir);
        } else if (action == GLFW_PRESS) {
            typed[n] = key;
            view_send(SN_KEY, n, 1);
        }
        return true;
    }

    static const Spot *spots(int *n) {
        static const Spot s[] = {
            // 4, 5 and 4 with HARD, from the screen's left edge to VOLUME's right. CC stands in for$
            // norns has MIC (the module has IN L and IN R), here after ARC. CC, GRID, ARC and XY put their
            // module beside this one
            {SKIN_PAGE1 + 0, 11.00f, 14.00f, 10.00f, 7.60f, "MIX"},
            {SKIN_PAGE1 + 1, 21.50f, 14.00f, 10.00f, 7.60f, "TAPE"},
            {SKIN_PAGE1 + 2, 32.00f, 14.00f, 10.00f, 7.60f, "HOME"},
            {SKIN_PAGE1 + 3, 42.50f, 14.00f, 10.00f, 7.60f, "PARAMS"},
            {CC_BUTTON, 76.20f, 14.00f, 10.00f, 7.60f, "CC"},
            {SKIN_GRID, 55.20f, 14.00f, 10.00f, 7.60f, "GRID"},
            {SKIN_ARC, 65.70f, 14.00f, 10.00f, 7.60f, "ARC"},
            {SKIN_XY, 86.70f, 14.00f, 10.00f, 7.60f, "XY"},
            {SKIN_KEYS, 97.20f, 14.00f, 10.00f, 7.60f, "KEYS"},
            {SKIN_CROW, 109.90f, 14.00f, 10.00f, 7.60f, "CROW"},
            {SKIN_MAIDEN, 120.40f, 14.00f, 10.00f, 7.60f, "MAIDEN"},
            {SKIN_MANUAL, 130.90f, 14.00f, 10.00f, 7.60f, "MANUAL"},
            {SKIN_HARD, 141.40f, 14.00f, 10.00f, 7.60f, "HARD"},
            {SKIN_K1 + 0, 11.25f, 27.00f, 10.50f, 10.50f, "K1"},
            {SKIN_E1 + 0, 29.00f, 27.00f, 14.00f, 14.00f, "E1"},
            // three columns spread evenly from the screen to where HARD ends
            {SKIN_E1 + 1, 96.47f, 49.00f, 14.00f, 14.00f, "E2"},
            {SKIN_E1 + 2, 117.93f, 49.00f, 14.00f, 14.00f, "E3"},
            {SKIN_FADER, 139.40f, 49.00f, 14.00f, 14.00f, "VOLUME"},
            {SKIN_K1 + 1, 96.47f, 69.00f, 10.50f, 10.50f, "K2"},
            {SKIN_K1 + 2, 117.93f, 69.00f, 10.50f, 10.50f, "K3"},
            {SKIN_MUTE, 139.40f, 69.00f, 10.50f, 10.50f, "MUTE"},
        };
        *n = (int)(sizeof(s) / sizeof(s[0]));
        return s;
    }

    const Spot *under(rack::math::Vec pos) const {
        int n;
        const Spot *s = spots(&n);
        for (int i = 0; i < n; i++) {
            rack::math::Vec c = rack::mm2px(rack::math::Vec(s[i].x, s[i].y));
            rack::math::Vec d = rack::mm2px(rack::math::Vec(s[i].w, s[i].h));
            if (std::fabs(pos.x - c.x) <= d.x / 2 && std::fabs(pos.y - c.y) <= d.y / 2) return &s[i];
        }
        return NULL;
    }

    void step() override {
        // every frame: looking less often makes a turned knob lag behind the mouse
        if (inRack) {
            running = view_read(view, &frame);
            if (!running) {
                view.state = {};
                frame = 0;
            }
        }
        // asked of the keyboard, as the release may come when the mouse is elsewhere
        for (int n = 1; n <= 3; n++)
            if (typed[n] && glfwGetKey(APP->window->win, typed[n]) != GLFW_PRESS) {
                typed[n] = 0;
                view_send(SN_KEY, n, 0);
            }
        OpaqueWidget::step();
    }

    float volume = 0; // the VOLUME knob's level while it is dragged

    void onButton(const ButtonEvent &e) override {
        if (e.button != GLFW_MOUSE_BUTTON_LEFT) return; // right: Rack's module menu
        const Spot *s = under(e.pos);
        bool screen = rack::math::Rect(rack::mm2px(rack::math::Vec(SCREEN_X, SCREEN_Y)),
                                       rack::mm2px(rack::math::Vec(SCREEN_W, SCREEN_H)))
                          .contains(e.pos);
        if (!s && !screen) return; // the panel drags the module
        e.consume(this);
        if (e.action != GLFW_PRESS || !inRack) return;
        at = e.pos;
        turned = 0;
        held = s ? s->id : SKIN_NONE;
        if (held == CC_BUTTON || held == SKIN_GRID || held == SKIN_ARC || held == SKIN_XY) {
            want = held; // done in the widget's step, not in the middle of the click
        } else if (!running) {
            if (screen) view_launch();
        } else if (held >= SKIN_K1 && held <= SKIN_K3) {
            view_send(SN_KEY, held - SKIN_K1 + 1, 1);
        } else if (held == SKIN_FADER) {
            volume = view.state.out_level; // turned like the encoders: a click alone changes nothing
        } else if (held >= SKIN_PAGE1 && held != SKIN_FADER && !(held >= SKIN_E1 && held <= SKIN_E3)) {
            view_send(SN_CLICK, held, 0);
        }
    }

    void onDoubleClick(const DoubleClickEvent &e) override {
        const Spot *s = under(at);
        if (s && s->id == SKIN_FADER) view_send(SN_RESET, 0, 0);
    }

    void onDragMove(const DragMoveEvent &e) override {
        rack::math::Vec d = e.mouseDelta.div(getAbsoluteZoom());
        at = at.plus(d);
        if (held >= SKIN_E1 && held <= SKIN_E3) {
            turned += e.mouseDelta.x - e.mouseDelta.y; // up and right turn clockwise
            int steps = (int)(turned / 5);
            if (steps) {
                turned -= steps * 5;
                view_send(SN_ENC, held - SKIN_E1 + 1, steps);
            }
        } else if (held == SKIN_FADER) {
            // as in the window: up and right are louder, 200 layout units from silence to full
            volume = rack::math::clamp(volume + (d.x - d.y) / (200 * rack::mm2px(rack::math::Vec(UNIT, 0)).x), 0.f, 1.f);
            view_send(SN_FADER, 0, (int)std::lround(volume * 1000));
        }
    }

    void onDragEnd(const DragEndEvent &e) override {
        if (held >= SKIN_K1 && held <= SKIN_K3) view_send(SN_KEY, held - SKIN_K1 + 1, 0);
        held = SKIN_NONE;
    }

    void onHoverScroll(const HoverScrollEvent &e) override {
        const Spot *s = under(e.pos);
        if (!s || !running || e.scrollDelta.y == 0) return;
        int notch = e.scrollDelta.y > 0 ? 1 : -1;
        if (s->id >= SKIN_E1 && s->id <= SKIN_E3) view_send(SN_ENC, s->id - SKIN_E1 + 1, notch);
        else if (s->id == SKIN_FADER || s->id == SKIN_MUTE) view_send(SN_STEP, 0, notch);
        else return;
        e.consume(this);
    }

    void onContextDestroy(const ContextDestroyEvent &e) override {
        if (image >= 0) nvgDeleteImage(e.vg, image);
        image = -1;
        OpaqueWidget::onContextDestroy(e);
    }

    static void slab(NVGcontext *vg, float x, float y, float w, float h, float r, NVGcolor c) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, r);
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    static void words(NVGcontext *vg, rack::math::Vec p, float size, NVGcolor c, const char *s) {
        std::shared_ptr<rack::window::Font> font =
            APP->window->loadFont(rack::asset::system("res/fonts/ShareTechMono-Regular.ttf"));
        if (!font) return;
        nvgFontFaceId(vg, font->handle);
        nvgFontSize(vg, size);
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, c);
        nvgText(vg, p.x, p.y, s, NULL);
    }

    bool lit(int id) const {
        const skin_state_t &s = view.state;
        if (id >= SKIN_PAGE1 && id <= SKIN_PAGE4) return s.page == id - SKIN_PAGE1 + 1;
        if (id == SKIN_MIC) return s.input != SKIN_INPUT_OFF;
        if (id == CC_BUTTON) return has[0];
        if (id == SKIN_GRID) return has[1];
        if (id == SKIN_ARC) return has[2];
        if (id == SKIN_XY) return has[3];
        if (id == SKIN_KEYS) return s.keys_open;
        if (id == SKIN_CROW) return s.crow_open;
        if (id == SKIN_MUTE) return s.out_muted;
        if (id >= SKIN_K1 && id <= SKIN_K3) return s.key_down[id - SKIN_K1];
        return false;
    }

    static NVGcolor rgb(unsigned c, float a = 1) {
        return nvgRGBAf((c >> 16 & 255) / 255.f, (c >> 8 & 255) / 255.f, (c & 255) / 255.f, a);
    }

    static void shade(NVGcontext *vg, float top, float bottom, unsigned from, unsigned to) {
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, top, 0, bottom, rgb(from), rgb(to)));
        nvgFill(vg);
    }

    static void edge(NVGcontext *vg, float alpha) {
        nvgStrokeWidth(vg, 1);
        nvgStrokeColor(vg, nvgRGBAf(1, 1, 1, alpha));
        nvgStroke(vg);
    }

    // a keycap seen from above, in layout units: the sides, and the top face that sinks
    static void keycap(NVGcontext *vg, float x, float y, float w, float h, float r, bool down, bool on = false) {
        slab(vg, x - 2, y - 2, w + 4, h + 4, r + 2, rgb(FLAT_BG));
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, r);
        shade(vg, y, y + h, on ? 0xa8702c : 0x3a3a41, on ? 0x6b4518 : 0x1d1d21); // on: amber all over
        float side = w * 0.09f < 5 ? 5 : w * 0.09f;
        float top = y + (down ? 5 : 2.5f), bottom = y + h - (down ? 4 : 7.5f);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + side, top, w - 2 * side, bottom - top, r * 0.8f);
        shade(vg, top, bottom, on ? (down ? 0xe89a38 : 0xffb04a) : down ? 0x202024 : 0x29292f,
              on ? (down ? 0xf2a441 : 0xffc06c) : down ? 0x2a2a30 : 0x3b3b43);
        edge(vg, 0.09f);
    }

    // a knurled knob of radius 50, in layout units, around 0, 0
    static void knob(NVGcontext *vg, float a, float m, bool live) {
        const float r = 50, top = r - 9;
        const int ridges = 48;
        nvgBeginPath(vg);
        nvgCircle(vg, 0, 4, r + 2);
        nvgFillColor(vg, rgb(0, 0.45f));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 0, 0, r);
        shade(vg, -r, r, 0x45454d, 0x202025);
        nvgBeginPath(vg);
        for (int i = 0; i < ridges; i++) {
            float t = a + i * (2 * (float)M_PI / ridges);
            nvgMoveTo(vg, std::cos(t) * (top + 2), std::sin(t) * (top + 2));
            nvgLineTo(vg, std::cos(t) * (r - 1), std::sin(t) * (r - 1));
        }
        nvgStrokeWidth(vg, 2.2f);
        nvgStrokeColor(vg, rgb(0, 0.45f));
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 0, 0, top);
        shade(vg, -top, top, 0x3a3a42, 0x26262b);
        edge(vg, 0.1f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, std::cos(m) * top * 0.45f, std::sin(m) * top * 0.45f);
        nvgLineTo(vg, std::cos(m) * (top - 5), std::sin(m) * (top - 5));
        nvgLineCap(vg, NVG_ROUND);
        nvgStrokeWidth(vg, 3.5f);
        nvgStrokeColor(vg, rgb(live ? FLAT_ACCENT : FLAT_DIM));
        nvgStroke(vg);
        nvgLineCap(vg, NVG_BUTT);
    }

    static void dot(NVGcontext *vg, float x, float y, float r, NVGcolor c) {
        nvgBeginPath(vg);
        nvgCircle(vg, x, y, r);
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    void draw(const DrawArgs &args) override {
        using rack::mm2px;
        using rack::math::Vec;
        NVGcontext *vg = args.vg;
        const float u = mm2px(Vec(UNIT, 0)).x;
        const NVGcolor soft = rgb(FLAT_SOFT), dim = rgb(FLAT_DIM), bright = rgb(FLAT_TEXT), amber = rgb(FLAT_ACCENT);
        int n;
        const Spot *s = spots(&n);
        for (int i = 0; i < n; i++) {
            Vec c = mm2px(Vec(s[i].x, s[i].y)), d = mm2px(Vec(s[i].w, s[i].h));
            int id = s[i].id;
            if ((id >= SKIN_E1 && id <= SKIN_E3) || id == SKIN_FADER) {
                nvgSave(vg);
                nvgTranslate(vg, c.x, c.y);
                nvgScale(vg, d.x / 100, d.x / 100); // the knob is 100 units across
                if (id == SKIN_FADER) { // three quarters of a turn, from seven o'clock round to five
                    float turn = rack::math::clamp((float)view.state.out_level, 0.f, 1.f) * 1.5f * (float)M_PI;
                    knob(vg, turn, 0.75f * (float)M_PI + turn, !view.state.out_muted);
                } else {
                    const int ticks = view.state.enc_ticks[id - SKIN_E1];
                    knob(vg, ticks * (2 * (float)M_PI / 48 / 3), -(float)M_PI / 2 + ticks * (2 * (float)M_PI / 64), true);
                }
                nvgRestore(vg);
                words(vg, Vec(c.x, c.y + d.y / 2 + 8), 10, dim, s[i].label);
            } else {
                bool key = id >= SKIN_K1 && id <= SKIN_K3;
                bool down = held == id || (key && view.state.key_down[id - SKIN_K1]);
                float w = s[i].w / UNIT, h = s[i].h / UNIT;
                nvgSave(vg);
                nvgTranslate(vg, c.x, c.y);
                nvgScale(vg, u, u);
                keycap(vg, -w / 2, -h / 2, w, h, key || id == SKIN_MUTE ? 9 : 7, down, key ? down : lit(id)); // a key: while held
                nvgRestore(vg);
                // the legend sits on the cap's top
                float mid = c.y + (down ? 0.5f : -2.5f) * u;
                if (key) {
                    words(vg, Vec(c.x, mid), 8.5f, down ? rgb(FLAT_BG) : soft, s[i].label);
                } else {
                    const char *label = s[i].label;
                    static const char *inputs[] = {"OFF", "MIC", "SYS", "APP"};
                    if (id == SKIN_MIC) label = inputs[rack::math::clamp(view.state.input, 0, 3)];
                    const bool on = id == SKIN_HARD && view.state.hard == 2;
                    words(vg, Vec(c.x, mid), 8.5f, lit(id) ? rgb(FLAT_BG) : on ? bright : soft, label);
                    if (id == SKIN_HARD) { // its led, top right: blue while on, dim while connecting
                        const Vec led(c.x + d.x / 2 - 9 * u, mid - d.y / 2 + 9 * u);
                        if (view.state.hard == 2) {
                            nvgBeginPath(vg);
                            nvgCircle(vg, led.x, led.y, 6.5f * u);
                            nvgFillColor(vg, rgb(0x409eff, 0.3f));
                            nvgFill(vg);
                        }
                        nvgBeginPath(vg);
                        nvgCircle(vg, led.x, led.y, 3.5f * u);
                        nvgFillColor(vg, rgb(view.state.hard == 2 ? 0x46a6ff : view.state.hard == 1 ? 0x2a5f94 : 0x17212c));
                        nvgFill(vg);
                    }
                }
            }
        }
        slab(vg, mm2px(Vec(SCREEN_X, 0)).x - 3, mm2px(Vec(0, SCREEN_Y)).y - 3, mm2px(Vec(SCREEN_W, 0)).x + 6,
             mm2px(Vec(0, SCREEN_H)).y + 6, 4, rgb(FLAT_LINE));
        slab(vg, mm2px(Vec(SCREEN_X, 0)).x - 1.5f, mm2px(Vec(0, SCREEN_Y)).y - 1.5f, mm2px(Vec(SCREEN_W, 0)).x + 3,
             mm2px(Vec(0, SCREEN_H)).y + 3, 3, nvgRGB(0, 0, 0));
        OpaqueWidget::draw(args);
    }

    // the screen on the light layer: bright in a dark room, as an oled is
    void drawLayer(const DrawArgs &args, int layer) override {
        using rack::mm2px;
        using rack::math::Vec;
        if (layer == 1) {
            Vec p = mm2px(Vec(SCREEN_X, SCREEN_Y)), d = mm2px(Vec(SCREEN_W, SCREEN_H));
            if (running && frame) {
                // each pixel of norns' as BIG x BIG, then smoothed to size: at an uneven scale,
                // plain nearest pixels come out some wider than others
                if (image < 0 || imageFrame != frame) {
                    big.resize(128 * BIG * 64 * BIG * 4);
                    for (int y = 0; y < 64 * BIG; y++)
                        for (int x = 0; x < 128 * BIG; x++)
                            memcpy(&big[(y * 128 * BIG + x) * 4], view.rgba[y / BIG][x / BIG], 4);
                    if (image < 0) image = nvgCreateImageRGBA(args.vg, 128 * BIG, 64 * BIG, 0, big.data());
                    else nvgUpdateImage(args.vg, image, big.data());
                }
                imageFrame = frame;
                float w = SCREEN_W - 2 * MARGIN;
                Vec size = mm2px(Vec(w, w / 2)), at = p.plus(d.minus(size).div(2));
                nvgBeginPath(args.vg);
                nvgRect(args.vg, at.x, at.y, size.x, size.y);
                nvgFillPaint(args.vg, nvgImagePattern(args.vg, at.x, at.y, size.x, size.y, 0, image, 1));
                nvgFill(args.vg);
            } else if (inRack) {
                const bool coming = view_running() || view_starting();
                words(args.vg, p.plus(d.div(2)).plus(Vec(0, -7)), 12, nvgRGB(0x9a, 0x9d, 0xa3),
                      coming ? "Starting Noodles" : "Noodles is not running");
                words(args.vg, p.plus(d.div(2)).plus(Vec(0, 8)), 12, nvgRGB(0x9a, 0x9d, 0xa3),
                      coming ? "please wait..." : "click here to start it");
            }
        }
        if (layer == 1 && rack::system::getTime() < noteUntil) {
            // about a dropped file, over the screen's lower edge
            const Vec p = mm2px(Vec(SCREEN_X, SCREEN_Y)), d = mm2px(Vec(SCREEN_W, SCREEN_H));
            nvgBeginPath(args.vg);
            nvgRect(args.vg, p.x, p.y + d.y - 18, d.x, 18);
            nvgFillColor(args.vg, nvgRGB(0x1d, 0x1e, 0x21));
            nvgFill(args.vg);
            nvgSave(args.vg);
            nvgScissor(args.vg, p.x, p.y + d.y - 18, d.x, 18);
            words(args.vg, Vec(p.x + d.x / 2, p.y + d.y - 9), 9, nvgRGB(0xf2, 0xf3, 0xf5), note.c_str());
            nvgRestore(args.vg);
        }
        OpaqueWidget::drawLayer(args, layer);
    }
};
