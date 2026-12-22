// "Noodles Arc": four endless knobs with rings of 64 lights, a view of Noodles' virtual arc.
// drag a knob up or down (or use the wheel) to turn it, Shift for finer steps. the middle of
// a knob is its push button; Shift-click holds it down. the knobs are Rack parameters as well,
// for MIDI-MAP: a mapped control turns its ring by as much as it moves, a full sweep being one
// turn. positions in mm, on 8 HP
#pragma once

#include <rack.hpp>

#include "panel.hpp"

extern rack::plugin::Plugin *pluginInstance;
extern rack::plugin::Model *modelNoodlesArc;
extern int noodlesArcs; // how many are in the rack: the last one takes the arc with it

static const float ARC_X = 20.32f, ARC_RING = 11.4f, ARC_KNOB = 8.8f, ARC_CAP = 4.2f;
static inline float arcY(int n) { return 23.f + n * 27.f; }

struct NoodlesArc : rack::engine::Module {
    float last[4], rest[4] = {}; // where a parameter was; ticks not yet a whole one
    float mapped[4] = {};        // turns made through the parameters, for drawing
    rack::dsp::ClockDivider often;

    NoodlesArc() {
        config(4, 0, 0, 1);
        for (int n = 0; n < 4; n++) {
            configParam(n, 0.f, 1.f, 0.5f, rack::string::f("Ring %d turn", n + 1), "%", 0.f, 100.f);
            getParamQuantity(n)->randomizeEnabled = false;
            last[n] = -1;
        }
        often.setDivision(64);
    }

    void onReset() override {
        for (float &v : last) v = -1; // going back to the middle is not a turn
    }

    // here rather than in the widget: it runs with Rack's window closed too
    void process(const ProcessArgs &) override {
        if (!often.process()) return;
        for (int n = 0; n < 4; n++) {
            const float v = params[n].getValue();
            if (last[n] >= 0 && v != last[n]) {
                rest[n] += (v - last[n]) * 1024;
                const int t = (int)rest[n];
                if (t) {
                    rest[n] -= t;
                    mapped[n] += t / 1024.f;
                    view_send(SN_ARC_ENC, n, t);
                }
            }
            last[n] = v;
        }
    }
};

struct ArcKnob : rack::app::ParamWidget {
    int ring = 0;
    const sn_arc_t *leds = NULL;
    const bool *live = NULL;
    float turns = 0, rest = 0; // the drawn angle; ticks not yet a whole one
    bool turning = false, pushed = false, latched = false;

    float mm(float v) const { return rack::mm2px(rack::math::Vec(v, 0)).x; }
    rack::math::Vec middle() const { return box.size.div(2); }

    void turn(float ticks) {
        rest += ticks;
        const int t = (int)rest;
        if (!t) return;
        rest -= t;
        turns += t / 1024.f;
        view_send(SN_ARC_ENC, ring, t);
    }

    void release() {
        if (pushed && !latched) {
            pushed = false;
            view_send(SN_ARC_KEY, ring, 0);
        }
        turning = false;
    }

    void releaseAll() {
        latched = false;
        release();
    }

    void onButton(const ButtonEvent &e) override {
        const float d = e.pos.minus(middle()).norm();
        if (d > mm(ARC_RING + 1.3f)) return;
        // marks the knob as the one MIDI-MAP learns; the right button: the parameter's menu
        ParamWidget::onButton(e);
        e.consume(this);
        if (e.button != GLFW_MOUSE_BUTTON_LEFT || e.action != GLFW_PRESS) return;
        if (d > mm(ARC_CAP)) {
            turning = true;
        } else if (latched) {
            releaseAll();
        } else {
            latched = (e.mods & RACK_MOD_MASK) == GLFW_MOD_SHIFT;
            pushed = true;
            view_send(SN_ARC_KEY, ring, 1);
        }
    }

    void onDragMove(const DragMoveEvent &e) override {
        if (e.button != GLFW_MOUSE_BUTTON_LEFT || !turning) return;
        const bool fine = APP->window->getMods() & GLFW_MOD_SHIFT;
        turn(-e.mouseDelta.y * (fine ? 0.5f : 2.f));
    }

    void onDragEnd(const DragEndEvent &e) override {
        release();
    }

    // the parameter is for mapping: a double click must not jump it back to the middle
    void onDoubleClick(const DoubleClickEvent &e) override {}

    void onHoverScroll(const HoverScrollEvent &e) override {
        if (e.pos.minus(middle()).norm() > mm(ARC_RING + 1.3f)) return;
        const bool fine = APP->window->getMods() & GLFW_MOD_SHIFT;
        turn(e.scrollDelta.y / 50.f * (fine ? 1.f : 4.f));
        e.consume(this);
    }

    void circle(NVGcontext *vg, rack::math::Vec p, float r, NVGcolor c) {
        nvgBeginPath(vg);
        nvgCircle(vg, p.x, p.y, r);
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    rack::math::Vec around(float at, float r) const { // at: in turns, from the top, clockwise
        const float a = at * 2 * (float)M_PI;
        return middle().plus(rack::math::Vec(std::sin(a), -std::cos(a)).mult(mm(r)));
    }

    void draw(const DrawArgs &args) override {
        for (int i = 0; i < 64; i++) circle(args.vg, around(i / 64.f, ARC_RING), mm(0.48f), nvgRGB(0x29, 0x29, 0x2e));
        circle(args.vg, middle(), mm(ARC_KNOB), nvgRGB(0x26, 0x27, 0x2b));
        circle(args.vg, middle(), mm(ARC_CAP), nvgRGB(0x33, 0x35, 0x3a));
        circle(args.vg, around(turns + (module ? static_cast<NoodlesArc *>(module)->mapped[ring] : 0.f), (ARC_KNOB + ARC_CAP) / 2), mm(0.8f), nvgRGB(0xff, 0xb0, 0x4a));
        ParamWidget::draw(args); // MIDI-MAP's mark on a mapped knob
    }

    void drawLayer(const DrawArgs &args, int layer) override {
        if (layer == 1) {
            for (int i = 0; i < 64; i++) {
                const float v = leds && *live ? leds->level[ring][i] / 15.f * (0.25f + 0.75f * leds->intensity / 15.f) : 0.f;
                if (v > 0) {
                    circle(args.vg, around(i / 64.f, ARC_RING), mm(0.52f),
                           nvgRGBf(0.16f + v * 0.84f, 0.16f + v * 0.69f, 0.18f + v * 0.44f));
                }
            }
            if (pushed) circle(args.vg, middle(), mm(1.4f), latched ? nvgRGB(0xff, 0xb0, 0x4a) : nvgRGB(0xff, 0xff, 0xff));
        }
        OpaqueWidget::drawLayer(args, layer);
    }
};

struct ArcTitle : rack::widget::TransparentWidget {
    void draw(const DrawArgs &args) override {
        NornsPanel::words(args.vg, rack::mm2px(rack::math::Vec(ARC_X, 4.6f)), 14, nvgRGB(0xff, 0xff, 0xff), "Noodles Arc");
        NornsPanel::words(args.vg, rack::mm2px(rack::math::Vec(ARC_X, 122.f)), 9, nvgRGB(0x9a, 0x9d, 0xa3), "SHIFT: FINE");
    }
};

struct NoodlesArcWidget : rack::app::ModuleWidget {
    ArcKnob *knobs[4] = {};
    sn_arc_t leds = {};
    bool live = false;
    double saidAt = 0;

    NoodlesArcWidget(NoodlesArc *module) {
        using rack::math::Vec;
        using rack::mm2px;
        setModule(module);
        setPanel(rack::createPanel(rack::asset::plugin(pluginInstance, "res/NoodlesArc.svg")));
        ArcTitle *title = new ArcTitle;
        title->box.size = box.size;
        addChild(title);
        for (int n = 0; n < 4; n++) {
            ArcKnob *k = knobs[n] = new ArcKnob;
            k->ring = n;
            k->leds = &leds;
            k->live = &live;
            k->box.size = mm2px(Vec(2 * (ARC_RING + 1.3f), 2 * (ARC_RING + 1.3f)));
            k->box.pos = mm2px(Vec(ARC_X, arcY(n))).minus(k->box.size.div(2));
            k->module = module;
            k->paramId = n;
            k->initParamQuantity();
            addParam(k);
        }
        addChild(rack::createLightCentered<rack::componentlibrary::SmallLight<rack::componentlibrary::YellowLight>>(
            mm2px(Vec(3.f, 4.6f)), module, 0));
        if (module) {
            noodlesArcs++;
            view_launch();
        }
    }

    ~NoodlesArcWidget() {
        if (!module) return;
        for (ArcKnob *k : knobs) k->releaseAll();
        if (--noodlesArcs == 0) view_send(SN_ARC_PLUG, 0, 0);
    }

    void step() override {
        if (module) {
            // said again and again: Noodles may have started after this
            if (rack::system::getTime() > saidAt) {
                saidAt = rack::system::getTime() + 1.0;
                view_send(SN_ARC_PLUG, 0, 1);
            }
            live = view_arc(leds);
            module->lights[0].setBrightness(live ? 1.f : 0.f); // lit: Noodles has this arc
        }
        ModuleWidget::step();
    }
};
