// "Noodles CC": sixteen knobs beside the Noodles module. they are CC 1-16 in high resolution,
// as the plugin's knobs are, for PARAMETERS > MAP. the module only holds them: Noodles reads
// them when the two touch. positions in mm, on 8 HP
#pragma once

#include <rack.hpp>

#include "panel.hpp"

extern rack::plugin::Plugin *pluginInstance;
extern rack::plugin::Model *modelNoodles;
extern rack::plugin::Model *modelNoodlesCC;

static const int CC_KNOBS = 16;
// two columns and eight rows, the same black left and right
static float ccX(int i) { return i % 2 ? 30.48f : 10.16f; }
static float ccY(int i) { return 17.6f + (i / 2) * 14.2f; }

struct NoodlesCC : rack::engine::Module {
    NoodlesCC() {
        config(CC_KNOBS, 0, 0, 1);
        for (int i = 0; i < CC_KNOBS; i++)
            configParam(i, 0.f, 1.f, 0.f, rack::string::f("CC %d", i + 1), "", 0.f, 127.f);
    }

    void process(const ProcessArgs &) override {
        bool linked = (leftExpander.module && leftExpander.module->model == modelNoodles) ||
                      (rightExpander.module && rightExpander.module->model == modelNoodles);
        lights[0].setBrightness(linked ? 1.f : 0.f);
    }
};

struct CCKnob : rack::app::Knob {
    CCKnob() {
        box.size = rack::mm2px(rack::math::Vec(7.6f, 7.6f));
        speed = 0.6f;
    }

    void draw(const DrawArgs &args) override {
        NVGcontext *vg = args.vg;
        rack::engine::ParamQuantity *q = getParamQuantity();
        const float v = q ? q->getScaledValue() : 0.f;
        const float r = box.size.x / 2, from = 0.75f * (float)M_PI, to = from + v * 1.5f * (float)M_PI;
        nvgSave(vg);
        nvgTranslate(vg, r, r);
        nvgLineCap(vg, NVG_ROUND);
        auto arc = [&](float end, unsigned c) {
            nvgBeginPath(vg);
            nvgArc(vg, 0, 0, r, from, end, NVG_CW);
            nvgStrokeWidth(vg, 1.6f);
            nvgStrokeColor(vg, nvgRGB(c >> 16, (c >> 8) & 255, c & 255));
            nvgStroke(vg);
        };
        arc(from + 1.5f * (float)M_PI, 0x34343b);
        if (v > 0) arc(to, 0xffb04a);
        nvgBeginPath(vg);
        nvgCircle(vg, 0, 0, r - 2.5f);
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, -r, 0, r, nvgRGB(0x45, 0x45, 0x4d), nvgRGB(0x20, 0x20, 0x25)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgMoveTo(vg, std::cos(to) * r * 0.25f, std::sin(to) * r * 0.25f);
        nvgLineTo(vg, std::cos(to) * (r - 4.5f), std::sin(to) * (r - 4.5f));
        nvgStrokeWidth(vg, 2.f);
        nvgStrokeColor(vg, nvgRGB(0xff, 0xb0, 0x4a));
        nvgStroke(vg);
        nvgRestore(vg);
    }
};

struct CCLabels : rack::widget::TransparentWidget {
    NoodlesCC *module = NULL;

    void draw(const DrawArgs &args) override {
        using rack::math::Vec;
        using rack::mm2px;
        NornsPanel::words(args.vg, mm2px(Vec(20.32f, 4.6f)), 13, nvgRGB(0xff, 0xff, 0xff), "Noodles CC");
        for (int i = 0; i < CC_KNOBS; i++) {
            const float value = module ? module->params[i].getValue() * 127.f : 0.f;
            NornsPanel::words(args.vg, mm2px(Vec(ccX(i), ccY(i) - 5.3f)), 9, nvgRGB(0x9a, 0x9d, 0xa3),
                              rack::string::f("CC %d", i + 1).c_str());
            NornsPanel::words(args.vg, mm2px(Vec(ccX(i), ccY(i) + 5.2f)), 9, nvgRGB(0xe6, 0xe6, 0xe6),
                              rack::string::f("%.1f", value).c_str());
        }
    }
};

struct NoodlesCCWidget : rack::app::ModuleWidget {
    NoodlesCCWidget(NoodlesCC *module) {
        using rack::math::Vec;
        using rack::mm2px;
        setModule(module);
        setPanel(rack::createPanel(rack::asset::plugin(pluginInstance, "res/NoodlesCC.svg")));
        CCLabels *labels = new CCLabels;
        labels->module = module;
        labels->box.size = box.size;
        addChild(labels);
        for (int i = 0; i < CC_KNOBS; i++)
            addParam(rack::createParamCentered<CCKnob>(mm2px(Vec(ccX(i), ccY(i))), module, i));
        addChild(rack::createLightCentered<rack::componentlibrary::SmallLight<rack::componentlibrary::YellowLight>>(
            mm2px(Vec(3.f, 4.6f)), module, 0));
    }
};
