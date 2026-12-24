// Noodles in VCV Rack: audio in and out, notes both ways as V/Oct + gate + velocity, and
// Rack's clock as norns' "host" clock source, four CV inputs as high resolution CC, and norns'
// screen and controls on the panel. the norns itself runs beside Rack.
#include <rack.hpp>

#include <atomic>
#include <cmath>

#include "cc.hpp"
#include "grid.hpp"
#include "arc.hpp"
#include "xy.hpp"
#include "link.h"
#include "panel.hpp"

using namespace rack;

Plugin *pluginInstance;

static const int BLOCK_MAX = 2048;

// the modules that go beside Noodles
static bool isAddon(const Model *m) {
    return m == modelNoodlesCC || m == modelNoodlesGrid || m == modelNoodlesArc || m == modelNoodlesXY;
}

// along the add-ons touching a module, on one side: the first of that model
static engine::Module *along(engine::Module *m, const Model *want, bool right) {
    for (int i = 0; m && i < 32; i++) {
        m = right ? m->rightExpander.module : m->leftExpander.module;
        if (!m) break;
        if (m->model == want) return m;
        if (!isAddon(m->model)) break;
    }
    return NULL;
}

struct Noodles : Module {
    enum ParamId { PARAMS_LEN };
    enum InputId { IN_L, IN_R, CLOCK, RESET, VOCT, GATE, VEL, MOD1, MOD2, MOD3, MOD4, INPUTS_LEN };
    enum OutputId { OUT_L, OUT_R, VOCT_OUT, GATE_OUT, VEL_OUT, BEND_OUT, PRESS_OUT, CC1_OUT, CC2_OUT, CC3_OUT,
                    CC4_OUT, OUTPUTS_LEN };
    enum LightId { LINK_LIGHT, BUSY_LIGHT, LIGHTS_LEN };

    NornsLink *link = link_new();
    std::atomic<bool> ready{false};
    float sampleRate = 48000.f;

    // one engine block on its way there and the previous answer on its way out
    float inL[BLOCK_MAX] = {}, inR[BLOCK_MAX] = {}, outL[BLOCK_MAX] = {}, outR[BLOCK_MAX] = {};
    int fill = 0, block = 256;

    // clock
    int ppqn = 4;
    dsp::SchmittTrigger clockTrigger, resetTrigger;
    double sincePulse = 0, period = 0, beat = 0, blockBeat = 0;
    bool counting = false; // a first pulse has come
    long pulses = 0;

    // notes into norns
    dsp::SchmittTrigger gates[16];
    int held[16], wait[16] = {};
    int channel = 0; // MIDI channel, from 0

    // modulation into norns: input n is CC n (from 1), its fine part CC n + 32
    static const int MODS = 4;
    int modSent[CC_KNOBS]; // per CC: the jacks are the first four, "Noodles CC" has all sixteen
    bool bipolar = false; // -5..5 V over the whole range, not 0..10 V
    bool wasUp = false;
    float modWait = 0; // seconds until the next send

    // notes from norns
    int voices = 4, next = 0;
    int note[16] = {};
    float vel[16] = {};
    bool on[16] = {};
    float retrigger[16] = {};
    float bend = 0, press = 0, ccOut[4] = {}; // volts
    uint8_t status = 0, data[2] = {};
    int have = 0;

    Noodles() {
        config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
        configInput(IN_L, "Left");
        configInput(IN_R, "Right (left when empty)");
        configInput(CLOCK, "Clock");
        configInput(RESET, "Clock reset");
        configInput(VOCT, "Note pitch (V/Oct)");
        configInput(GATE, "Note gate");
        configInput(VEL, "Note velocity (0-10 V)");
        configOutput(OUT_L, "Left");
        configOutput(OUT_R, "Right");
        configOutput(VOCT_OUT, "Pitch from norns (V/Oct)");
        configOutput(GATE_OUT, "Gate from norns");
        configOutput(VEL_OUT, "Velocity from norns");
        configOutput(BEND_OUT, "Pitch bend from norns (-5 to 5 V)");
        configOutput(PRESS_OUT, "Channel pressure from norns (0-10 V)");
        for (int k = 0; k < 4; k++) configOutput(CC1_OUT + k, string::f("CC %d from norns (0-10 V)", k + 1));
        for (int k = 0; k < MODS; k++) configInput(MOD1 + k, string::f("Modulation %d (CC %d)", k + 1, k + 1));
        for (int &h : held) h = -1;
        std::fill(modSent, modSent + CC_KNOBS, -1);
    }

    ~Noodles() {
        link_free(link);
    }

    void connectNorns() {
        ready = link_start(link, sampleRate);
    }

    void onSampleRateChange(const SampleRateChangeEvent &e) override {
        ready = false;
        sampleRate = e.sampleRate;
        connectNorns();
    }

    void send(int kind, int a, int b) {
        uint8_t m[3] = {(uint8_t)(kind | channel), (uint8_t)a, (uint8_t)b};
        link_midi(link, m, 3);
    }

    void notesIn(const ProcessArgs &args) {
        int channels = inputs[GATE].getChannels();
        for (int c = 0; c < 16; c++) {
            gates[c].process(c < channels ? inputs[GATE].getVoltage(c) : 0.f, 0.1f, 1.f);
            if (gates[c].isHigh() && held[c] < 0) {
                // a sequencer's pitch may arrive a little after its gate
                if (++wait[c] < (int)(args.sampleRate * 0.001f)) continue;
                held[c] = clamp((int)std::round(inputs[VOCT].getPolyVoltage(c) * 12.f) + 60, 0, 127);
                int v = 100;
                if (inputs[VEL].isConnected()) v = clamp((int)std::round(inputs[VEL].getPolyVoltage(c) * 12.7f), 1, 127);
                send(0x90, held[c], v);
            } else if (!gates[c].isHigh()) {
                wait[c] = 0;
                if (held[c] >= 0) {
                    send(0x80, held[c], 0);
                    held[c] = -1;
                }
            }
        }
    }

    // the "Noodles CC" in the row of add-ons, on the right or else on the left
    Module *knobs() {
        Module *m = along(this, modelNoodlesCC, true);
        return m ? m : along(this, modelNoodlesCC, false);
    }

    // a patched MOD jack has its CC, otherwise the expander's knob of that number
    void modsIn() {
        Module *cc = knobs();
        for (int k = 0; k < CC_KNOBS; k++) {
            float v;
            const bool jack = k < MODS && inputs[MOD1 + k].isConnected();
            if (jack) {
                v = (inputs[MOD1 + k].getVoltage() + (bipolar ? 5.f : 0.f)) / 10.f;
            } else if (cc) {
                v = cc->params[k].getValue();
                // a knob nobody has turned leaves the script's setting alone
                if (modSent[k] < 0 && v <= 0) modSent[k] = 0;
            } else {
                modSent[k] = -1;
                continue;
            }
            int fine = (int)std::round(clamp(v, 0.f, 1.f) * 16383.f);
            if (fine == modSent[k]) continue;
            modSent[k] = fine;
            send(0xb0, k + 1, fine >> 7); // the coarse part first
            send(0xb0, k + 33, fine & 0x7f);
        }
    }

    void message() {
        int kind = status & 0xf0;
        if (kind == 0x90 && data[1] > 0) {
            // the same note again, a free voice, or the next in turn
            int v = -1;
            for (int i = 0; i < voices && v < 0; i++)
                if (on[i] && note[i] == data[0]) v = i;
            for (int i = 0; i < voices && v < 0; i++)
                if (!on[(next + i) % voices]) v = (next + i) % voices;
            if (v < 0) v = next % voices;
            next = (v + 1) % voices;
            if (on[v]) retrigger[v] = 0.001f;
            note[v] = data[0];
            vel[v] = data[1] / 12.7f;
            on[v] = true;
        } else if (kind == 0x80 || kind == 0x90) {
            for (int i = 0; i < 16; i++)
                if (note[i] == data[0]) on[i] = false;
        } else if (kind == 0xb0 && (data[0] == 120 || data[0] == 123)) {
            for (bool &o : on) o = false;
        } else if (kind == 0xb0 && data[0] >= 1 && data[0] <= 4) {
            ccOut[data[0] - 1] = data[1] / 12.7f;
        } else if (kind == 0xb0 && data[0] == 121) { // reset all controllers
            bend = press = 0;
        } else if (kind == 0xd0) {
            press = data[0] / 12.7f;
        } else if (kind == 0xe0) {
            int v = (data[0] | data[1] << 7) - 8192; // full down, middle, full up: -5, 0, 5 V
            bend = v * 5.f / (v < 0 ? 8192.f : 8191.f);
        }
    }

    void parse(uint8_t b) {
        if (b >= 0xf8) return; // real time
        if (b & 0x80) {
            status = b < 0xf0 ? b : 0;
            have = 0;
            return;
        }
        if (!status) return;
        data[have++] = b;
        int kind = status & 0xf0;
        if (have >= (kind == 0xc0 || kind == 0xd0 ? 1 : 2)) {
            message();
            have = 0;
        }
    }

    void clockIn(const ProcessArgs &args) {
        if (resetTrigger.process(inputs[RESET].getVoltage(), 0.1f, 1.f)) {
            pulses = 0;
            counting = false;
            beat = 0;
        }
        sincePulse += args.sampleTime;
        if (clockTrigger.process(inputs[CLOCK].getVoltage(), 0.1f, 1.f)) {
            if (counting) {
                period = sincePulse;
                pulses++;
            }
            counting = true;
            sincePulse = 0;
            beat = (double)pulses / ppqn;
        } else if (running() && beat < (pulses + 0.999) / ppqn) {
            beat += args.sampleTime / (period * ppqn);
        }
    }

    // no pulse for two seconds: stopped
    bool running() const {
        return counting && period > 0 && sincePulse < 2.0 && sincePulse < period * 2.5;
    }

    void process(const ProcessArgs &args) override {
        bool ok = ready;
        lights[BUSY_LIGHT].setBrightness(ok ? 0.f : 1.f);
        if (!ok) {
            lights[LINK_LIGHT].setBrightness(0.f);
            return;
        }
        notesIn(args);
        clockIn(args);

        if (fill == 0) {
            block = clamp(APP->engine->getBlockFrames(), 16, BLOCK_MAX);
            blockBeat = beat;
        }
        float l = inputs[IN_L].getVoltageSum() / 5.f;
        inL[fill] = l;
        inR[fill] = inputs[IN_R].isConnected() ? inputs[IN_R].getVoltageSum() / 5.f : l;
        outputs[OUT_L].setVoltage(outL[fill] * 5.f);
        outputs[OUT_R].setVoltage(outR[fill] * 5.f);
        if (++fill >= block) {
            fill = 0;
            double tempo = period > 0 ? 60.0 / (period * ppqn) : 0;
            link_process(link, inL, inR, outL, outR, block, running(), tempo, blockBeat);
            bool up = link_connected(link);
            if (!up) {
                std::fill(outL, outL + block, 0.f);
                std::fill(outR, outR + block, 0.f);
            }
            lights[LINK_LIGHT].setBrightness(up ? 1.f : 0.f);
            if (up && !wasUp) std::fill(modSent, modSent + CC_KNOBS, -1); // a new norns: tell it again
            wasUp = up;
            // 50 times a second: norns redraws for every value, and more than that piles up
            modWait -= block * args.sampleTime;
            if (up && modWait <= 0) {
                modWait = 0.02f;
                modsIn();
            }

            uint8_t midi[256];
            for (size_t n; (n = link_midi_from_norns(link, midi, sizeof(midi))) > 0;)
                for (size_t i = 0; i < n; i++) parse(midi[i]);
        }

        outputs[BEND_OUT].setVoltage(bend);
        outputs[PRESS_OUT].setVoltage(press);
        for (int k = 0; k < 4; k++) outputs[CC1_OUT + k].setVoltage(ccOut[k]);
        outputs[VOCT_OUT].setChannels(voices);
        outputs[GATE_OUT].setChannels(voices);
        outputs[VEL_OUT].setChannels(voices);
        for (int i = 0; i < voices; i++) {
            if (retrigger[i] > 0) retrigger[i] -= args.sampleTime;
            outputs[VOCT_OUT].setVoltage((note[i] - 60) / 12.f, i);
            outputs[GATE_OUT].setVoltage(on[i] && retrigger[i] <= 0 ? 10.f : 0.f, i);
            outputs[VEL_OUT].setVoltage(vel[i], i);
        }
    }

    json_t *dataToJson() override {
        json_t *root = json_object();
        json_object_set_new(root, "ppqn", json_integer(ppqn));
        json_object_set_new(root, "voices", json_integer(voices));
        json_object_set_new(root, "channel", json_integer(channel));
        json_object_set_new(root, "bipolar", json_boolean(bipolar));
        return root;
    }

    void dataFromJson(json_t *root) override {
        if (json_t *j = json_object_get(root, "ppqn")) ppqn = clamp((int)json_integer_value(j), 1, 48);
        if (json_t *j = json_object_get(root, "voices")) voices = clamp((int)json_integer_value(j), 1, 16);
        if (json_t *j = json_object_get(root, "channel")) channel = clamp((int)json_integer_value(j), 0, 15);
        if (json_t *j = json_object_get(root, "bipolar")) bipolar = json_boolean_value(j);
    }
};

// jack positions (mm) and the words over them, on a 30 HP panel: what goes in along the upper
// row, what comes out in the same columns under it
static float inColumn(int c) { return 76.2f + (c - 5) * 13.f; }   // 11 of them
static const float ROW1 = 101.f, ROW2 = 122.f;

struct Labels : TransparentWidget {
    void draw(const DrawArgs &args) override {
        const NVGcolor soft = nvgRGB(0x9a, 0x9d, 0xa3), amber = nvgRGB(0xff, 0xb0, 0x4a);
        auto text = [&](float x, float y, float size, NVGcolor c, const char *s) {
            NornsPanel::words(args.vg, mm2px(Vec(x, y)), size, c, s);
        };
        text(76.2f, 4.6f, 16, nvgRGB(0xff, 0xff, 0xff), "Noodles");
        text(13.f, 4.6f, 10, soft, "LINK");
        text(139.4f, 4.6f, 10, soft, "BUSY");
        text(124.f, 4.6f, 9, soft, "ver." NOODLES_VERSION);
        const char *in[] = {"IN L", "IN R", "CLOCK", "RESET", "V/OCT", "GATE", "VEL", "MOD 1", "MOD 2", "MOD 3", "MOD 4"};
        const char *out[] = {"OUT L", "OUT R", "V/OCT", "GATE", "VEL", "BEND", "PRESS", "CC 1", "CC 2", "CC 3", "CC 4"};
        for (int c = 0; c < 11; c++) text(inColumn(c), ROW1 - 7, 10, soft, in[c]);
        for (int c = 0; c < 11; c++) text(inColumn(c), ROW2 - 7, 10, amber, out[c]);
        text(76.2f, 89.8f, 11, nvgRGB(0xff, 0xff, 0xff), "TO NORNS");
        text(76.2f, 110.8f, 11, amber, "FROM NORNS");
    }
};

// for the CC expander's menu (cc.hpp): the channel of the module it touches
int ccChannel(rack::engine::Module *knobs) {
    rack::engine::Module *m = along(knobs, modelNoodles, false);
    if (!m) m = along(knobs, modelNoodles, true);
    return m ? static_cast<Noodles *>(m)->channel + 1 : 0;
}

struct NoodlesWidget : ModuleWidget {
    double retryAt = 0;
    NornsPanel *norns = NULL;

    // the computer keys, while the mouse is over the module (Backspace then is K2, not delete)
    // audio files dropped on the module go to norns
    void onPathDrop(const PathDropEvent &e) override {
        if (!module || !norns) return;
        for (const std::string &path : e.paths) {
            norns->note = view_drop(path);
            norns->noteUntil = rack::system::getTime() + 4;
        }
        e.consume(this);
    }

    void onHoverKey(const HoverKeyEvent &e) override {
        if (norns && norns->type(e.key, e.action, e.mods)) {
            e.consume(this);
            return;
        }
        ModuleWidget::onHoverKey(e);
    }

    NoodlesWidget(Noodles *module) {
        setModule(module);
        setPanel(createPanel(asset::plugin(pluginInstance, "res/Noodles.svg")));
        NornsPanel *panel = new NornsPanel;
        norns = panel;
        panel->inRack = module != NULL;
        panel->box.size = Vec(box.size.x, mm2px(85.f));
        addChild(panel);
        Labels *labels = new Labels;
        labels->box.size = box.size;
        addChild(labels);

        const int inputsInOrder[] = {Noodles::IN_L, Noodles::IN_R, Noodles::CLOCK, Noodles::RESET,
                                     Noodles::VOCT, Noodles::GATE, Noodles::VEL, Noodles::MOD1,
                                     Noodles::MOD2, Noodles::MOD3, Noodles::MOD4};
        const int outputsInOrder[] = {Noodles::OUT_L, Noodles::OUT_R, Noodles::VOCT_OUT, Noodles::GATE_OUT,
                                      Noodles::VEL_OUT, Noodles::BEND_OUT, Noodles::PRESS_OUT, Noodles::CC1_OUT,
                                      Noodles::CC2_OUT, Noodles::CC3_OUT, Noodles::CC4_OUT};
        for (int c = 0; c < 11; c++)
            addInput(createInputCentered<PJ301MPort>(mm2px(Vec(inColumn(c), ROW1)), module, inputsInOrder[c]));
        for (int c = 0; c < 11; c++)
            addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(inColumn(c), ROW2)), module, outputsInOrder[c]));
        addChild(createLightCentered<MediumLight<YellowLight>>(mm2px(Vec(6.f, 4.6f)), module, Noodles::LINK_LIGHT));
        addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(146.4f, 4.6f)), module, Noodles::BUSY_LIGHT));
        if (module) view_launch(); // as the DAW plugin does
    }

    // somebody else had norns: try again now and then
    void step() override {
        Noodles *m = dynamic_cast<Noodles *>(module);
        if (m && !m->ready && system::getTime() > retryAt) {
            retryAt = system::getTime() + 1.0;
            m->connectNorns();
        }
        if (m && norns) buttons();
        ModuleWidget::step();
    }

    // CC, GRID, ARC and XY: lit while their module is in the rack; a press adds or removes it
    void buttons() {
        const Model *model[4] = {modelNoodlesCC, modelNoodlesGrid, modelNoodlesArc, modelNoodlesXY};
        const int id[4] = {NornsPanel::CC_BUTTON, SKIN_GRID, SKIN_ARC, SKIN_XY};
        const int want = norns->want;
        norns->want = 0;
        for (int i = 0; i < 4; i++)
            if (want == id[i]) toggle(const_cast<Model *>(model[i]));
        for (int i = 0; i < 4; i++) norns->has[i] = false;
        for (ModuleWidget *w : APP->scene->rack->getModules())
            for (int i = 0; i < 4; i++)
                if (w->model == model[i]) norns->has[i] = true;
    }

    void toggle(Model *model) {
        std::vector<ModuleWidget *> found;
        for (ModuleWidget *w : APP->scene->rack->getModules())
            if (w->model == model) found.push_back(w);
        if (found.empty()) addBeside(model);
        for (ModuleWidget *w : found) removeAddon(w);
    }

    // the add-on that begins at x in that row, or NULL
    static ModuleWidget *addonAt(float x, float y) {
        for (ModuleWidget *w : APP->scene->rack->getModules())
            if (isAddon(w->model) && std::fabs(w->box.pos.x - x) < 1 && std::fabs(w->box.pos.y - y) < 1) return w;
        return NULL;
    }

    // after the add-ons already to the right, so they come in the order they were asked for
    void addBeside(Model *model) {
        float x = box.pos.x + box.size.x;
        while (ModuleWidget *next = addonAt(x, box.pos.y)) x += next->box.size.x;
        ModuleWidget *w = create(model);
        APP->scene->rack->updateModuleOldPositions();
        APP->scene->rack->addModule(w);
        APP->scene->rack->setModulePosForce(w, Vec(x, box.pos.y)); // pushes others along
        history::ComplexAction *h = new history::ComplexAction;
        h->name = "add " + model->name;
        history::ModuleAdd *added = new history::ModuleAdd;
        added->setModule(w);
        h->push(added);
        h->push(APP->scene->rack->getModuleDragAction()); // the ones that moved
        APP->history->push(h);
    }

    // and the add-ons after it close up
    void removeAddon(ModuleWidget *gone) {
        const Vec at = gone->box.pos;
        float from = at.x + gone->box.size.x, to = at.x;
        gone->removeAction(); // deletes it; Undo brings it back
        APP->scene->rack->updateModuleOldPositions();
        while (ModuleWidget *next = addonAt(from, at.y)) {
            const float width = next->box.size.x;
            if (!APP->scene->rack->requestModulePos(next, Vec(to, at.y))) break;
            from += width;
            to += width;
        }
        history::ComplexAction *moved = APP->scene->rack->getModuleDragAction();
        if (moved->isEmpty()) delete moved;
        else APP->history->push(moved);
    }

    static ModuleWidget *create(Model *model) {
        engine::Module *m = model->createModule();
        APP->engine->addModule(m);
        return model->createModuleWidget(m);
    }

    void appendContextMenu(Menu *menu) override {
        Noodles *m = dynamic_cast<Noodles *>(module);
        if (!m) return;
        menu->addChild(new MenuSeparator);
        menu->addChild(createIndexSubmenuItem(
            "Clock pulses per beat", {"1", "2", "4", "24"},
            [=]() { return m->ppqn == 1 ? 0 : m->ppqn == 2 ? 1 : m->ppqn == 4 ? 2 : 3; },
            [=](int i) {
                static const int v[] = {1, 2, 4, 24};
                m->ppqn = v[i];
                m->pulses = 0;
                m->counting = false;
            }));
        menu->addChild(createIndexSubmenuItem(
            "Voices from norns", {"1", "2", "4", "8", "16"},
            [=]() { return m->voices == 1 ? 0 : m->voices == 2 ? 1 : m->voices == 4 ? 2 : m->voices == 8 ? 3 : 4; },
            [=](int i) {
                static const int v[] = {1, 2, 4, 8, 16};
                for (bool &o : m->on) o = false;
                m->next = 0;
                m->voices = v[i];
            }));
        std::vector<std::string> channels;
        for (int i = 1; i <= 16; i++) channels.push_back(string::f("%d", i));
        menu->addChild(createIndexPtrSubmenuItem("MIDI channel to norns", channels, &m->channel));
        menu->addChild(createIndexSubmenuItem(
            "Modulation range", {"0 to 10 V", "-5 to 5 V"}, [=]() { return m->bipolar ? 1 : 0; },
            [=](int i) { m->bipolar = i == 1; }));
        menu->addChild(createMenuItem("Start Noodles", "", []() { view_launch(); }, view_running()));
    }
};

Model *modelNoodles = createModel<Noodles, NoodlesWidget>("Noodles");
Model *modelNoodlesCC = createModel<NoodlesCC, NoodlesCCWidget>("NoodlesCC");
Model *modelNoodlesGrid = createModel<NoodlesGrid, NoodlesGridWidget>("NoodlesGrid");
int noodlesGrids = 0;
Model *modelNoodlesArc = createModel<NoodlesArc, NoodlesArcWidget>("NoodlesArc");
Model *modelNoodlesXY = createModel<NoodlesXY, NoodlesXYWidget>("NoodlesXY");
int noodlesArcs = 0;

void init(Plugin *p) {
    pluginInstance = p;
    p->addModel(modelNoodles);
    p->addModel(modelNoodlesCC);
    p->addModel(modelNoodlesGrid);
    p->addModel(modelNoodlesArc);
    p->addModel(modelNoodlesXY);
}
