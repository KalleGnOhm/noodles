// "Noodles XY": the X/Y pad for the script's parameters, three on each axis. drag the dot
// (double-click: the middle), click a slot to choose what it moves. X and Y are Rack
// parameters as well, for MIDI-MAP, and take CV: 10 V is a whole side of the pad, added to
// where the dot is. the outputs give the dot's place, 0-10 V. positions in mm, on 12 HP
#pragma once

#include <rack.hpp>

#include "panel.hpp"

extern rack::plugin::Plugin *pluginInstance;
extern rack::plugin::Model *modelNoodlesXY;

static const float XY_W = 60.96f, XY_PAD = 52.f, XY_PAD_X = (XY_W - XY_PAD) / 2, XY_PAD_Y = 11.f;
static const float XY_SLOT_W = 27.5f, XY_SLOT_H = 7.f, XY_SLOT_Y = 70.f;
static const float XY_CV_Y = 107.f, XY_CV_X[4] = {8.5f, 22.f, 39.f, 52.5f};

struct NoodlesXY : rack::engine::Module {
    float at[2] = {0.5f, 0.5f}; // where the dot is, CV and all: for drawing
    int sent[2] = {-1, -1};
    rack::dsp::ClockDivider often;

    NoodlesXY() {
        config(2, 2, 2, 1);
        configParam(0, 0.f, 1.f, 0.5f, "X", "%", 0.f, 100.f);
        configParam(1, 0.f, 1.f, 0.5f, "Y", "%", 0.f, 100.f);
        configInput(0, "X CV (10 V: the whole side)");
        configInput(1, "Y CV (10 V: the whole side)");
        configOutput(0, "X (0-10 V)");
        configOutput(1, "Y (0-10 V)");
        often.setDivision(512); // some 90 times a second
    }

    void onReset() override {
        for (int &v : sent) v = -1;
    }

    void process(const ProcessArgs &) override {
        for (int a = 0; a < 2; a++) {
            const float v = rack::math::clamp(params[a].getValue() + inputs[a].getVoltage() / 10.f, 0.f, 1.f);
            outputs[a].setVoltage(v * 10.f);
            at[a] = v;
        }
        if (!often.process()) return;
        for (int a = 0; a < 2; a++) {
            const int v = (int)std::lround(at[a] * 10000);
            // loading a patch is not a move: the script keeps its own values until one is made
            if (sent[a] >= 0 && v != sent[a]) view_send(SN_XY, a + 1, v);
            sent[a] = v;
        }
    }
};

// the pad: it sets both parameters
struct XYPad : rack::widget::OpaqueWidget {
    NoodlesXY *module = NULL;
    rack::math::Vec drag;

    float dot() const { return rack::mm2px(rack::math::Vec(2.2f, 0)).x; }

    void moveTo(rack::math::Vec p) {
        if (!module) return;
        const float run = box.size.x - 2 * dot();
        module->params[0].setValue(rack::math::clamp((p.x - dot()) / run, 0.f, 1.f));
        module->params[1].setValue(rack::math::clamp(1.f - (p.y - dot()) / run, 0.f, 1.f));
    }

    void onButton(const ButtonEvent &e) override {
        if (e.button != GLFW_MOUSE_BUTTON_LEFT || e.action != GLFW_PRESS) return;
        e.consume(this);
        drag = e.pos;
        moveTo(drag);
    }

    void onDragMove(const DragMoveEvent &e) override {
        if (e.button != GLFW_MOUSE_BUTTON_LEFT) return;
        drag = drag.plus(e.mouseDelta.div(APP->scene->rackScroll->getZoom()));
        moveTo(drag);
    }

    void onDoubleClick(const DoubleClickEvent &e) override {
        if (!module) return;
        module->params[0].setValue(0.5f);
        module->params[1].setValue(0.5f);
    }

    void draw(const DrawArgs &args) override {
        NornsPanel::slab(args.vg, 0, 0, box.size.x, box.size.y, 5, nvgRGB(0x20, 0x20, 0x23));
    }

    void drawLayer(const DrawArgs &args, int layer) override {
        if (layer == 1) {
            const float x = module ? module->at[0] : 0.5f, y = module ? module->at[1] : 0.5f;
            const float run = box.size.x - 2 * dot();
            nvgBeginPath(args.vg);
            nvgCircle(args.vg, dot() + x * run, dot() + (1 - y) * run, dot());
            nvgFillColor(args.vg, nvgRGB(0xff, 0xb0, 0x40));
            nvgFill(args.vg);
        }
        OpaqueWidget::drawLayer(args, layer);
    }
};

// one of the six: what it moves, and the menu that picks it
struct XYSlot : rack::widget::OpaqueWidget {
    int slot = 0;
    const std::string *name = NULL;
    int *amount = NULL; // 0-100
    float dragged = 0;
    double toldAt = 0;
    int told = -1;
    bool turning = false;

    // left drag: how much the pad moves it (right and up: more); double click: all of it
    void onDragMove(const DragMoveEvent &e) override {
        if (!turning) return;
        const float zoom = APP->scene->rackScroll->getZoom();
        dragged = rack::math::clamp(dragged + (e.mouseDelta.x - e.mouseDelta.y) / zoom * 100 / box.size.x, 0.f, 100.f);
        *amount = (int)std::lround(dragged);
        if (*amount != told && rack::system::getTime() - toldAt >= 0.05) { // heard while it is dragged
            view_send(SN_XY_DEPTH, slot + 1, *amount);
            told = *amount;
            toldAt = rack::system::getTime();
        }
    }

    void onDragEnd(const DragEndEvent &e) override {
        if (!turning) return;
        turning = false;
        view_send(SN_XY_DEPTH, slot + 1, *amount);
    }

    void onDoubleClick(const DoubleClickEvent &e) override {
        if (!amount || !name || name->empty()) return;
        *amount = 100;
        dragged = 100;
    }

    void onButton(const ButtonEvent &e) override {
        if (e.action != GLFW_PRESS || (e.button != GLFW_MOUSE_BUTTON_LEFT && e.button != GLFW_MOUSE_BUTTON_RIGHT)) return;
        e.consume(this);
        if (!name) return;
        if (e.button == GLFW_MOUSE_BUTTON_LEFT && !name->empty()) {
            turning = true;
            dragged = *amount;
            told = -1;
            return;
        }
        const int n = slot + 1;
        rack::ui::Menu *menu = rack::createMenu();
        menu->addChild(rack::createMenuLabel(rack::string::f("%c, slot %d", slot < 3 ? 'X' : 'Y', slot % 3 + 1)));
        std::vector<ViewParam> list;
        std::string knobs[16];
        if (!view_params(1, list, knobs)) {
            menu->addChild(rack::createMenuLabel("Noodles is not running"));
            return;
        }
        uint64_t seen = 0;
        std::string names[6];
        int has[6] = {};
        int amounts[6] = {};
        view_xy(&seen, names, has, amounts);
        if (list.empty()) menu->addChild(rack::createMenuLabel("No script with parameters is loaded"));
        const int mine = has[slot];
        auto item = [n, mine](const ViewParam &p) {
            const int index = p.index;
            return rack::createMenuItem(p.name, index == mine ? "\u2714" : "", [n, index]() { view_send(SN_XY_MAP, n, index); });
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
        if (mine) {
            menu->addChild(new rack::ui::MenuSeparator);
            menu->addChild(rack::createMenuItem("Remove", "", [n]() { view_send(SN_XY_MAP, n, 0); }));
        }
    }

    void draw(const DrawArgs &args) override {
        const bool has = name && !name->empty();
        NornsPanel::slab(args.vg, 0, 0, box.size.x, box.size.y, 3, nvgRGB(0x20, 0x20, 0x23));
        std::string s = has ? *name : "assign";
        if (s.size() > 13) s = s.substr(0, 12) + ".";
        if (turning) s = rack::string::f("%d%%", *amount);
        NornsPanel::words(args.vg, box.size.div(2), 10, has ? nvgRGB(0xf2, 0xf3, 0xf5) : nvgRGB(0x66, 0x68, 0x6e), s.c_str());
        const float bar = has && amount ? box.size.x * *amount / 100 : 0;
        if (bar > 0) { // from the middle; dark letters on the lit part
            nvgSave(args.vg);
            nvgIntersectScissor(args.vg, (box.size.x - bar) / 2, 0, bar, box.size.y);
            NornsPanel::slab(args.vg, 0, 0, box.size.x, box.size.y, 3, nvgRGB(0xff, 0xb0, 0x4a));
            NornsPanel::words(args.vg, box.size.div(2), 10, nvgRGB(0x0c, 0x0c, 0x0d), s.c_str());
            nvgRestore(args.vg);
        }
    }
};

struct XYTitle : rack::widget::TransparentWidget {
    void draw(const DrawArgs &args) override {
        using rack::math::Vec;
        using rack::mm2px;
        const NVGcolor soft = nvgRGB(0x9a, 0x9d, 0xa3);
        NornsPanel::words(args.vg, mm2px(Vec(XY_W / 2, 5.f)), 14, nvgRGB(0xff, 0xff, 0xff), "Noodles XY");
        for (int a = 0; a < 2; a++) {
            NornsPanel::words(args.vg, mm2px(Vec(XY_W / 4 + a * XY_W / 2, XY_SLOT_Y - 4)), 11, soft, a ? "Y" : "X");
        }
        const char *jack[4] = {"X IN", "Y IN", "X OUT", "Y OUT"};
        for (int i = 0; i < 4; i++) {
            NornsPanel::words(args.vg, mm2px(Vec(XY_CV_X[i], XY_CV_Y - 8)), 9, soft, jack[i]);
        }
    }
};

struct NoodlesXYWidget : rack::app::ModuleWidget {
    std::string names[6];
    int index[6] = {};
    int amounts[6] = {100, 100, 100, 100, 100, 100};
    XYSlot *slots[6] = {};
    uint64_t seen = 0;
    double lookedAt = 0;
    sn_follower follower;

    NoodlesXYWidget(NoodlesXY *module) {
        using rack::math::Vec;
        using rack::mm2px;
        setModule(module);
        setPanel(rack::createPanel(rack::asset::plugin(pluginInstance, "res/NoodlesXY.svg")));
        XYTitle *title = new XYTitle;
        title->box.size = box.size;
        addChild(title);
        XYPad *pad = new XYPad;
        pad->module = module;
        pad->box.pos = mm2px(Vec(XY_PAD_X, XY_PAD_Y));
        pad->box.size = mm2px(Vec(XY_PAD, XY_PAD));
        addChild(pad);
        for (int i = 0; i < 6; i++) {
            XYSlot *s = new XYSlot;
            s->slot = i;
            s->name = module ? &names[i] : NULL;
            s->amount = &amounts[i];
            slots[i] = s;
            s->box.pos = mm2px(Vec(i < 3 ? 2.2f : XY_W - 2.2f - XY_SLOT_W, XY_SLOT_Y + (i % 3) * (XY_SLOT_H + 1)));
            s->box.size = mm2px(Vec(XY_SLOT_W, XY_SLOT_H));
            addChild(s);
        }
        for (int a = 0; a < 2; a++) {
            addInput(rack::createInputCentered<rack::componentlibrary::PJ301MPort>(mm2px(Vec(XY_CV_X[a], XY_CV_Y)), module, a));
            addOutput(rack::createOutputCentered<rack::componentlibrary::PJ301MPort>(mm2px(Vec(XY_CV_X[2 + a], XY_CV_Y)), module, a));
        }
        addChild(rack::createLightCentered<rack::componentlibrary::SmallLight<rack::componentlibrary::YellowLight>>(
            mm2px(Vec(3.f, 5.f)), module, 0));
        if (module) view_launch();
    }

    void step() override {
        if (module) {
            if (rack::system::getTime() > lookedAt) {
                lookedAt = rack::system::getTime() + 0.3;
                bool turning = false;
                for (XYSlot *s : slots) turning = turning || s->turning;
                if (!turning) view_xy(&seen, names, index, amounts); // names and amounts follow the script
                module->lights[0].setBrightness(view_running() ? 1.f : 0.f); // lit: Noodles is there
            }
        }
        NoodlesXY *xy = static_cast<NoodlesXY *>(module);
        sn_follow_t f;
        if (xy && view_follow(f)) { // the dot goes where a mod's controller put it
            follower.each(f, [&](int i, int v) {
                if (i >= 18) { // an amount
                    if (!slots[i - 18] || !slots[i - 18]->turning) amounts[i - 18] = v;
                    return;
                }
                if (i < 16) return;
                const int a = i - 16;
                const float to = v / 16383.f;
                // counted as sent, or it would go back to Noodles
                xy->sent[a] = (int)std::lround(rack::math::clamp(to + xy->inputs[a].getVoltage() / 10.f, 0.f, 1.f) * 10000);
                xy->params[a].setValue(to);
            });
        }
        ModuleWidget::step();
    }
};
