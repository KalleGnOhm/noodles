// "Noodles Grid": a 16 x 8 grid for norns scripts. it is a view of Noodles' virtual grid: the
// lights come through shared memory, the presses go back by UDP. it works anywhere in the
// rack. click or drag to play; Shift-click holds a pad down until it is clicked again.
// positions in mm, on 28 HP
#pragma once

#include <rack.hpp>

#include "panel.hpp"

extern rack::plugin::Plugin *pluginInstance;
extern rack::plugin::Model *modelNoodlesGrid;
extern int noodlesGrids; // how many are in the rack: the last one takes the grid with it

static const float PITCH = 8.5f, PAD = 7.4f;
static const float GRID_X = (142.24f - 16 * PITCH) / 2, GRID_Y = (128.5f - 8 * PITCH) / 2;

struct NoodlesGrid : rack::engine::Module {
    NoodlesGrid() {
        config(0, 0, 0, 1);
    }
};

struct GridPads : rack::widget::OpaqueWidget {
    sn_grid_t leds = {};
    bool live = false;
    bool latched[128] = {};
    int held = -1; // the pad under the mouse button
    rack::math::Vec at;

    static int padAt(rack::math::Vec p) {
        const float cell = rack::mm2px(rack::math::Vec(PITCH, 0)).x;
        const int x = (int)std::floor(p.x / cell), y = (int)std::floor(p.y / cell);
        return x < 0 || x > 15 || y < 0 || y > 7 ? -1 : x + y * 16;
    }

    static void send(int pad, bool down) {
        view_send(SN_GRID_KEY, pad, down);
    }

    void release() {
        if (held >= 0 && !latched[held]) send(held, false);
        held = -1;
    }

    void releaseAll() {
        release();
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 16; x++) {
                bool &l = latched[y * 16 + x];
                if (l) send(x + y * 16, false);
                l = false;
            }
    }

    void onButton(const ButtonEvent &e) override {
        if (e.button != GLFW_MOUSE_BUTTON_LEFT) return; // the right button: Rack's menu
        const int pad = padAt(e.pos);
        e.consume(this);
        if (e.action != GLFW_PRESS || pad < 0) return;
        at = e.pos;
        if (latched[pad]) {
            latched[pad] = false;
            send(pad, false);
        } else if ((e.mods & RACK_MOD_MASK) == GLFW_MOD_SHIFT) {
            latched[pad] = true;
            send(pad, true);
        } else {
            held = pad;
            send(pad, true);
        }
    }

    // a drag runs over the pads, as a finger would
    void onDragMove(const DragMoveEvent &e) override {
        if (e.button != GLFW_MOUSE_BUTTON_LEFT || held < 0) return;
        at = at.plus(e.mouseDelta.div(getAbsoluteZoom()));
        const int pad = padAt(at);
        if (pad == held || pad < 0 || latched[pad]) return;
        send(held, false);
        held = pad;
        send(held, true);
    }

    void onDragEnd(const DragEndEvent &e) override {
        release();
    }

    static NVGcolor light(float v) {
        return nvgRGBf(0.16f + v * 0.84f, 0.16f + v * 0.69f, 0.18f + v * 0.44f);
    }

    void pad(NVGcontext *vg, int x, int y, NVGcolor c) {
        const rack::math::Vec p = rack::mm2px(rack::math::Vec(x * PITCH + (PITCH - PAD) / 2, y * PITCH + (PITCH - PAD) / 2));
        const float d = rack::mm2px(rack::math::Vec(PAD, 0)).x;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, p.x, p.y, d, d, d * 0.18f);
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    void draw(const DrawArgs &args) override {
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 16; x++) pad(args.vg, x, y, light(0));
    }

    // lit pads shine when the room is dark, as Rack's lights do
    void drawLayer(const DrawArgs &args, int layer) override {
        if (layer == 1) {
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 16; x++) {
                    const int n = y * 16 + x;
                    const float v = live ? leds.level[y][x] / 15.f * (0.25f + 0.75f * leds.intensity / 15.f) : 0.f;
                    if (v > 0) pad(args.vg, x, y, light(v));
                    if (latched[n] || held == n) {
                        const rack::math::Vec p = rack::mm2px(rack::math::Vec((x + 0.5f) * PITCH, (y + 0.5f) * PITCH));
                        nvgBeginPath(args.vg);
                        nvgCircle(args.vg, p.x, p.y, rack::mm2px(rack::math::Vec(1.2f, 0)).x);
                        nvgFillColor(args.vg, latched[n] ? nvgRGB(0xff, 0xb0, 0x4a) : nvgRGB(0xff, 0xff, 0xff));
                        nvgFill(args.vg);
                    }
                }
        }
        OpaqueWidget::drawLayer(args, layer);
    }
};

struct GridTitle : rack::widget::TransparentWidget {
    void draw(const DrawArgs &args) override {
        NornsPanel::words(args.vg, rack::mm2px(rack::math::Vec(71.12f, 4.6f)), 14, nvgRGB(0xff, 0xff, 0xff), "Noodles Grid");
        NornsPanel::words(args.vg, rack::mm2px(rack::math::Vec(71.12f, 122.f)), 9, nvgRGB(0x9a, 0x9d, 0xa3),
                          "SHIFT-CLICK HOLDS A PAD");
    }
};

struct NoodlesGridWidget : rack::app::ModuleWidget {
    GridPads *pads = NULL;
    double saidAt = 0;

    NoodlesGridWidget(NoodlesGrid *module) {
        using rack::math::Vec;
        using rack::mm2px;
        setModule(module);
        setPanel(rack::createPanel(rack::asset::plugin(pluginInstance, "res/NoodlesGrid.svg")));
        GridTitle *title = new GridTitle;
        title->box.size = box.size;
        addChild(title);
        pads = new GridPads;
        pads->box.pos = mm2px(Vec(GRID_X, GRID_Y));
        pads->box.size = mm2px(Vec(16 * PITCH, 8 * PITCH));
        addChild(pads);
        addChild(rack::createLightCentered<rack::componentlibrary::SmallLight<rack::componentlibrary::YellowLight>>(
            mm2px(Vec(3.f, 4.6f)), module, 0));
        if (module) {
            noodlesGrids++;
            view_launch();
        }
    }

    ~NoodlesGridWidget() {
        if (!module) return;
        pads->releaseAll();
        if (--noodlesGrids == 0) view_send(SN_GRID_PLUG, 0, 0);
    }

    void step() override {
        if (module) {
            // said again and again: Noodles may have started after this
            if (rack::system::getTime() > saidAt) {
                saidAt = rack::system::getTime() + 1.0;
                view_send(SN_GRID_PLUG, 0, 1);
            }
            pads->live = view_grid(pads->leds);
            module->lights[0].setBrightness(pads->live ? 1.f : 0.f); // lit: Noodles has this grid
        }
        ModuleWidget::step();
    }
};
