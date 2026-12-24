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

// the MIDI channel of the Noodles module beside it (the other add-ons may sit between),
// 1-16; 0: there is none (Noodles.cpp)
int ccChannel(rack::engine::Module *knobs);

struct NoodlesCC : rack::engine::Module {
    NoodlesCC() {
        config(CC_KNOBS, 0, 0, 1);
        for (int i = 0; i < CC_KNOBS; i++)
            configParam(i, 0.f, 1.f, 0.f, rack::string::f("CC %d", i + 1), "", 0.f, 127.f);
    }

    void process(const ProcessArgs &) override {
        const bool linked = ccChannel(this) != 0;
        lights[0].setBrightness(linked ? 1.f : 0.f);
    }
};

struct CCKnob : rack::app::Knob {
    std::string *names = NULL; // the knobs' parameters, shared with the labels

    // under Rack's own items: which of the script's parameters this knob turns
    void appendContextMenu(rack::ui::Menu *menu) override {
        if (!module || !names) return;
        const int k = paramId + 1;
        menu->addChild(new rack::ui::MenuSeparator);
        const int channel = ccChannel(module);
        std::vector<ViewParam> list;
        if (!channel) {
            menu->addChild(rack::createMenuLabel("Put it beside the Noodles module"));
            return;
        }
        if (!view_params(channel, list, names)) {
            menu->addChild(rack::createMenuLabel("Noodles is not running"));
            return;
        }
        menu->addChild(rack::createMenuLabel("Script parameter"));
        if (list.empty()) menu->addChild(rack::createMenuLabel("No script with parameters is loaded"));
        auto item = [k](const ViewParam &p) {
            const int index = p.index;
            const std::string other = p.knob && p.knob != k ? rack::string::f("knob %d", p.knob) : "";
            return rack::createMenuItem(p.name, p.knob == k ? "\u2714" : other, [k, index]() { view_assign(k, index); });
        };
        for (size_t i = 0; i < list.size();) {
            const std::string group = list[i].group;
            std::vector<ViewParam> inside;
            while (i < list.size() && list[i].group == group) inside.push_back(list[i++]);
            if (group.empty()) {
                for (const ViewParam &p : inside) menu->addChild(item(p));
            } else {
                menu->addChild(rack::createSubmenuItem(group, "", [inside, item](rack::ui::Menu *sub) {
                    for (const ViewParam &p : inside) sub->addChild(item(p));
                }));
            }
        }
        if (!names[k - 1].empty()) {
            menu->addChild(new rack::ui::MenuSeparator);
            menu->addChild(rack::createMenuItem("Remove", "", [k]() { view_assign(k, 0); }));
        }
    }

    CCKnob() {
        box.size = rack::mm2px(rack::math::Vec(7.6f, 7.6f));
        speed = 2.f;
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
    std::string names[CC_KNOBS]; // "" while a knob has no parameter
    uint64_t seen = ~0ull;
    double looked = 0, asked = 0;
    int channel = 0; // the one norns was last told

    void step() override {
        rack::widget::TransparentWidget::step();
        const double now = rack::system::getTime();
        if (!module || now - looked < 0.3) return;
        looked = now;
        // norns lists by channel, and starts with 1: tell it ours when it starts or ours changes
        const int ours = view_running() ? ccChannel(module) : 0;
        if (ours && (ours != channel || now - asked > 10)) {
            view_send(SN_PARAMS, ours, 0);
            asked = now;
        }
        channel = ours;
        view_param_names(&seen, names);
    }

    // a parameter's name, cut to half the module's width
    static std::string fit(NVGcontext *vg, std::string name) {
        nvgSave(vg);
        nvgFontSize(vg, 9);
        const float room = rack::mm2px(19.f);
        float bounds[4];
        bool cut = false;
        for (;;) {
            const std::string shown = cut ? name + "..." : name;
            nvgTextBounds(vg, 0, 0, shown.c_str(), NULL, bounds);
            if (bounds[2] - bounds[0] <= room || name.empty()) break;
            do { // a whole UTF-8 character
                const unsigned char last = name.back();
                name.pop_back();
                if ((last & 0xc0) != 0x80) break;
            } while (!name.empty());
            cut = true;
        }
        nvgRestore(vg);
        return cut ? name + "..." : name;
    }

    void draw(const DrawArgs &args) override {
        using rack::math::Vec;
        using rack::mm2px;
        NornsPanel::words(args.vg, mm2px(Vec(20.32f, 4.6f)), 13, nvgRGB(0xff, 0xff, 0xff), "Noodles CC");
        for (int i = 0; i < CC_KNOBS; i++) {
            const float value = module ? module->params[i].getValue() * 127.f : 0.f;
            NornsPanel::words(args.vg, mm2px(Vec(ccX(i), ccY(i) - 5.3f)), 9, nvgRGB(0x9a, 0x9d, 0xa3),
                              names[i].empty() ? rack::string::f("CC %d", i + 1).c_str()
                                               : fit(args.vg, names[i]).c_str());
            NornsPanel::words(args.vg, mm2px(Vec(ccX(i), ccY(i) + 5.2f)), 9, nvgRGB(0xe6, 0xe6, 0xe6),
                              rack::string::f("%.1f", value).c_str());
        }
    }
};

struct NoodlesCCWidget : rack::app::ModuleWidget {
    sn_follower follower;

    // the knobs go where a mod's controller turned them
    void step() override {
        sn_follow_t f;
        if (module && view_follow(f)) {
            follower.each(f, [&](int i, int v) {
                if (i < CC_KNOBS) module->params[i].setValue(v / 16383.f);
            });
        }
        rack::app::ModuleWidget::step();
    }

    NoodlesCCWidget(NoodlesCC *module) {
        using rack::math::Vec;
        using rack::mm2px;
        setModule(module);
        setPanel(rack::createPanel(rack::asset::plugin(pluginInstance, "res/NoodlesCC.svg")));
        CCLabels *labels = new CCLabels;
        labels->module = module;
        labels->box.size = box.size;
        addChild(labels);
        for (int i = 0; i < CC_KNOBS; i++) {
            CCKnob *knob = rack::createParamCentered<CCKnob>(mm2px(Vec(ccX(i), ccY(i))), module, i);
            knob->names = labels->names;
            addParam(knob);
        }
        addChild(rack::createLightCentered<rack::componentlibrary::SmallLight<rack::componentlibrary::YellowLight>>(
            mm2px(Vec(3.f, 4.6f)), module, 0));
    }
};
