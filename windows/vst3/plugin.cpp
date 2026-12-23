/*
 * Verdandi as a VST3: an instrument (MIDI in, stereo out) and an effect (stereo in and out,
 * MIDI in). norns runs in its own window (windows/run.ps1); the plugin carries the DAW's
 * audio, MIDI, tempo and transport to it and back (bridge_client.h). Its knobs send MIDI CC 1-16
 * on channel 1 in high resolution (14 bit: CC 33-48 carry the fine part), for norns'
 * PARAMETERS > MAP.
 */
#include "bridge_client.h"

#include <bitset>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "public.sdk/source/vst/vstparameters.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "base/source/fstreamer.h"
// after vstsinglecomponenteffect.h, which has to see vsteditcontroller.h first
#include "knob_view.h"
#include "device_skin.h" // NOODLES_VERSION

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

const ParamID kBuffer = 0;
// the knobs: knob n (from 0) sends CC n + 1 on channel 1, and then CC n + 33
const ParamID kKnobFirst = 100;
const int kKnobs = 16;
// controllers reach a VST3 as parameters: one for each channel's 128 CCs, pressure and bend
const ParamID kMidiFirst = 1000;
const int kPerChannel = 130; // ids 128 aftertouch, 129 pitch bend, as ControllerNumbers

int seven(float v) {
    int n = (int)lrintf(v * 127.f);
    return n < 0 ? 0 : n > 127 ? 127 : n;
}

// REAPER's own calls, as in its SDK's reaper_vst3_interfaces.h (github.com/justinfrankel/reaper-sdk).
// other hosts do not answer to this
class IReaperHostApplication : public FUnknown {
  public:
    virtual void *PLUGIN_API getReaperApi(const char *funcname) = 0;
    virtual void *PLUGIN_API getReaperParent(uint32 what) = 0; // 1: the track
    virtual void *PLUGIN_API reaperExtended(uint32 call, void *a, void *b, void *c) = 0;
};
const TUID kReaperHost = INLINE_UID(0x79655E36, 0x77EE4267, 0xA573FEF7, 0x4912C27C);

class Verdandi : public SingleComponentEffect, public IMidiMapping {
  public:
    explicit Verdandi(bool instrument) : instrument_(instrument) {}

    static FUnknown *createInstrument(void *) { return (IAudioProcessor *)new Verdandi(true); }
    static FUnknown *createEffect(void *) { return (IAudioProcessor *)new Verdandi(false); }

    tresult PLUGIN_API initialize(FUnknown *context) override {
        tresult result = SingleComponentEffect::initialize(context);
        if (result != kResultOk) {
            return result;
        }
        if (!instrument_) {
            addAudioInput(STR16("Input"), SpeakerArr::kStereo);
        }
        addAudioOutput(STR16("Output"), SpeakerArr::kStereo);
        addEventInput(STR16("MIDI"), 16);
        // what a script sends to norns' "virtual" MIDI device
        addEventOutput(STR16("MIDI Out"), 16);

        auto *buffer = new StringListParameter(STR16("Safety Buffer"), kBuffer, nullptr,
                                               ParameterInfo::kIsList | ParameterInfo::kCanAutomate);
        const uint16_t margins[NB_N_MARGINS] = NB_MARGINS;
        for (int i = 0; i < NB_N_MARGINS; i++) {
            char text[32];
            String128 wide;
            snprintf(text, sizeof(text), "%u samples", margins[i]);
            Steinberg::str8ToStr16(wide, text, 128);
            buffer->appendString(wide);
        }
        buffer->getInfo().defaultNormalizedValue = (double)NB_DEFAULT_MARGIN_INDEX / (NB_N_MARGINS - 1);
        buffer->setNormalized(buffer->getInfo().defaultNormalizedValue);
        parameters.addParameter(buffer);

        for (int k = 0; k < kKnobs; k++) {
            String128 name;
            char text[32];
            snprintf(text, sizeof(text), "Knob %d (CC %d)", k + 1, k + 1);
            Steinberg::str8ToStr16(name, text, 128);
            parameters.addParameter(
                new RangeParameter(name, kKnobFirst + k, nullptr, 0, 127, 0, 0, ParameterInfo::kCanAutomate));
        }

        for (int ch = 0; ch < 16; ch++) {
            for (int cc = 0; cc < kPerChannel; cc++) {
                String128 name;
                char text[32];
                snprintf(text, sizeof(text), "MIDI %d/%d", ch + 1, cc);
                Steinberg::str8ToStr16(name, text, 128);
                parameters.addParameter(name, nullptr, 0, cc == 129 ? 0.5 : 0, ParameterInfo::kIsHidden,
                                        kMidiFirst + ch * kPerChannel + cc);
            }
        }

        // hosts want latency changes from their own thread: a timer on it looks for them
        WNDCLASSA wc = {};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(NULL);
        wc.lpszClassName = "VerdandiPluginTimer";
        RegisterClassA(&wc);
        window_ = CreateWindowExA(0, wc.lpszClassName, "", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
        if (window_) {
            SetWindowLongPtrA(window_, GWLP_USERDATA, (LONG_PTR)this);
            SetTimer(window_, 1, 500, &Verdandi::onTimer);
        }
        return kResultOk;
    }

    tresult PLUGIN_API terminate() override {
        if (window_) {
            DestroyWindow(window_);
            window_ = NULL;
        }
        bridge_.stop();
        return SingleComponentEffect::terminate();
    }

    tresult PLUGIN_API setBusArrangements(SpeakerArrangement *inputs, int32 numIns, SpeakerArrangement *outputs,
                                          int32 numOuts) override {
        if (numOuts != 1 || outputs[0] != SpeakerArr::kStereo || numIns != (instrument_ ? 0 : 1) ||
            (numIns == 1 && inputs[0] != SpeakerArr::kStereo)) {
            return kResultFalse;
        }
        return SingleComponentEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
    }

    tresult PLUGIN_API canProcessSampleSize(int32 size) override { return size == kSample32 ? kResultTrue : kResultFalse; }

    tresult PLUGIN_API setActive(TBool state) override {
        // the link stays up when a host makes the plugin inactive: terminate() ends it
        bridge_.setInactive(!state);
        if (state) {
            const char *port = getenv("NORNS_AUV3_PORT"); // as the bridge: for tests
            bridge_.start(processSetup.sampleRate, (uint32_t)processSetup.maxSamplesPerBlock,
                          port ? (uint16_t)atoi(port) : NB_PORT);
            reported_ = bridge_.latencyFrames();
            runTrackLive();
        }
        return SingleComponentEffect::setActive(state);
    }

    uint32 PLUGIN_API getLatencySamples() override { return bridge_.latencyFrames(); }

    tresult PLUGIN_API process(ProcessData &data) override {
        if (data.inputParameterChanges) {
            readParameters(*data.inputParameterChanges);
        }
        if (data.inputEvents) {
            readEvents(*data.inputEvents);
        }
        if (data.numSamples <= 0 || data.numOutputs < 1 || data.outputs[0].numChannels < 2) {
            return kResultOk;
        }

        uint32_t flags = 0;
        double tempo = 0, beat = 0;
        if (const ProcessContext *c = data.processContext) {
            if (c->state & ProcessContext::kTempoValid) {
                flags |= NB_HOST_TEMPO;
                tempo = c->tempo;
            }
            if (c->state & ProcessContext::kProjectTimeMusicValid) {
                beat = c->projectTimeMusic;
            }
            if (c->state & ProcessContext::kPlaying) {
                flags |= NB_HOST_PLAYING;
            }
        }

        float **out = data.outputs[0].channelBuffers32;
        const float *silence[2] = {silence_, silence_};
        const float *const *in = silence;
        if (!instrument_ && data.numInputs > 0 && data.inputs[0].numChannels >= 2) {
            in = data.inputs[0].channelBuffers32;
        }
        // no longer than the silence above; hosts stay far below it
        int32 total = data.numSamples > kMaxBlock ? kMaxBlock : data.numSamples;
        bridge_.process(in[0], in[1], out[0], out[1], (size_t)total, flags, tempo, beat);
        data.outputs[0].silenceFlags = 0;
        writeEvents(data.outputEvents);
        return kResultOk;
    }

    // the safety buffer and the knobs are saved with the project
    tresult PLUGIN_API setState(IBStream *state) override {
        IBStreamer s(state, kLittleEndian);
        int32 index = 0;
        if (!s.readInt32(index)) {
            return kResultFalse;
        }
        bridge_.setMarginIndex(index);
        setParamNormalized(kBuffer, (double)bridge_.marginIndex() / (NB_N_MARGINS - 1));
        // a project saved before there were knobs ends here
        double v = 0;
        for (int k = 0; k < kKnobs && s.readDouble(v); k++) {
            setParamNormalized(kKnobFirst + k, v);
        }
        return kResultOk;
    }

    tresult PLUGIN_API getState(IBStream *state) override {
        IBStreamer s(state, kLittleEndian);
        if (!s.writeInt32(bridge_.marginIndex())) {
            return kResultFalse;
        }
        for (int k = 0; k < kKnobs; k++) {
            if (!s.writeDouble(getParamNormalized(kKnobFirst + k))) {
                return kResultFalse;
            }
        }
        return kResultOk;
    }

    IPlugView *PLUGIN_API createView(FIDString name) override {
        return strcmp(name, ViewType::kEditor) == 0 ? new KnobView(this, kBuffer, kKnobFirst) : nullptr;
    }

    tresult PLUGIN_API getMidiControllerAssignment(int32 bus, int16 channel, CtrlNumber cc, ParamID &id) override {
        if (bus != 0 || channel < 0 || channel > 15 || cc < 0 || cc >= kPerChannel) {
            return kResultFalse;
        }
        id = kMidiFirst + channel * kPerChannel + cc;
        return kResultTrue;
    }

    OBJ_METHODS(Verdandi, SingleComponentEffect)
    DEFINE_INTERFACES
    DEF_INTERFACE(IMidiMapping)
    END_DEFINE_INTERFACES(SingleComponentEffect)
    REFCOUNT_METHODS(SingleComponentEffect)

  private:
    // REAPER renders a track that plays audio ahead of time, in bursts, and norns runs beside
    // it in real time: it glitches. so "Prevent anticipative FX" is ticked on our track
    void runTrackLive() {
        if (live_) return;
        IReaperHostApplication *reaper = nullptr;
        if (!hostContext || hostContext->queryInterface(kReaperHost, (void **)&reaper) != kResultOk || !reaper) return;
        typedef void *(*TrackInfo)(void *track, const char *name, void *value);
        TrackInfo info = (TrackInfo)reaper->getReaperApi("GetSetMediaTrackInfo");
        void *track = reaper->getReaperParent(1);
        int *flags = info && track ? (int *)info(track, "I_PERFFLAGS", nullptr) : nullptr;
        if (flags) {
            int now = *flags | 2; // 2: no anticipative FX
            if (now != *flags) info(track, "I_PERFFLAGS", &now);
            live_ = true;
        }
        reaper->release();
    }
    bool live_ = false;

    static constexpr int32 kMaxBlock = 8192;

    static void CALLBACK onTimer(HWND window, UINT, UINT_PTR, DWORD) {
        auto *self = (Verdandi *)GetWindowLongPtrA(window, GWLP_USERDATA);
        uint32_t latency = self->bridge_.latencyFrames();
        if (latency != self->reported_ && self->componentHandler) {
            self->reported_ = latency;
            self->componentHandler->restartComponent(kLatencyChanged);
        }
    }

    void send(int status, int a, int b) {
        const uint8_t m[3] = {(uint8_t)status, (uint8_t)a, (uint8_t)b};
        int high = status & 0xf0;
        bridge_.midi(m, high == 0xc0 || high == 0xd0 ? 2 : 3);
    }

    void readParameters(IParameterChanges &changes) {
        for (int32 i = 0; i < changes.getParameterCount(); i++) {
            IParamValueQueue *q = changes.getParameterData(i);
            if (!q) {
                continue;
            }
            ParamID id = q->getParameterId();
            int32 offset;
            ParamValue v;
            if (id == kBuffer) {
                if (q->getPoint(q->getPointCount() - 1, offset, v) == kResultOk) {
                    bridge_.setMarginIndex((int)lrint(v * (NB_N_MARGINS - 1)));
                }
                continue;
            }
            if (id >= kKnobFirst && id < kKnobFirst + kKnobs) {
                int knob = (int)(id - kKnobFirst);
                for (int32 p = 0; p < q->getPointCount(); p++) {
                    if (q->getPoint(p, offset, v) == kResultOk) {
                        // the knob keeps what the host set, for getState
                        setParamNormalized(id, v);
                        // 14 bit: the coarse part first, as the MIDI standard has it
                        int fine = (int)lrint(v * 16383);
                        fine = fine < 0 ? 0 : fine > 16383 ? 16383 : fine;
                        send(0xb0, knob + 1, fine >> 7);
                        send(0xb0, knob + 33, fine & 0x7f);
                    }
                }
                continue;
            }
            if (id < kMidiFirst || id >= kMidiFirst + 16 * kPerChannel) {
                continue;
            }
            int ch = (id - kMidiFirst) / kPerChannel, cc = (id - kMidiFirst) % kPerChannel;
            for (int32 p = 0; p < q->getPointCount(); p++) {
                if (q->getPoint(p, offset, v) != kResultOk) {
                    continue;
                }
                if (cc == 129) {
                    int bend = (int)lrint(v * 16383);
                    send(0xe0 | ch, bend & 0x7f, (bend >> 7) & 0x7f);
                } else if (cc == 128) {
                    send(0xd0 | ch, seven((float)v), 0);
                } else {
                    send(0xb0 | ch, cc, seven((float)v));
                }
            }
        }
    }

    // norns' MIDI, a stream of bytes, to the host
    void writeEvents(IEventList *events) {
        uint8_t bytes[256];
        for (size_t n; (n = bridge_.midiFromNorns(bytes, sizeof(bytes))) > 0;) {
            for (size_t i = 0; i < n; i++) {
                parse(events, bytes[i]);
            }
        }
        // Noodles closed in the middle of a note: nothing else would end it
        if (events && held_.any() && !bridge_.connected()) {
            for (size_t i = 0; i < held_.size(); i++) {
                if (held_[i]) {
                    note(events, (int)(i / 128), (int)(i % 128), 0);
                }
            }
        }
    }

    void parse(IEventList *events, uint8_t b) {
        if (b >= 0xf8) {
            return; // clock and the like: the host has its own
        }
        if (b & 0x80) {
            status_ = b < 0xf0 ? b : 0; // no system messages
            have_ = 0;
            return;
        }
        if (!status_) {
            return;
        }
        data_[have_++] = b;
        int kind = status_ & 0xf0;
        if (have_ < (kind == 0xc0 || kind == 0xd0 ? 1 : 2)) {
            return;
        }
        have_ = 0;
        if (!events) {
            return;
        }
        int ch = status_ & 15;
        if (kind == 0x90 || kind == 0x80) {
            note(events, ch, data_[0], kind == 0x90 ? data_[1] : 0);
            return;
        }
        Event e = {};
        if (kind == 0xa0) {
            e.type = Event::kPolyPressureEvent;
            e.polyPressure.channel = (int16)ch;
            e.polyPressure.pitch = data_[0];
            e.polyPressure.pressure = data_[1] / 127.f;
            e.polyPressure.noteId = -1;
        } else {
            e.type = Event::kLegacyMIDICCOutEvent;
            e.midiCCOut.channel = (int8)ch;
            if (kind == 0xb0) {
                e.midiCCOut.controlNumber = data_[0];
                e.midiCCOut.value = (int8)data_[1];
            } else if (kind == 0xe0) {
                e.midiCCOut.controlNumber = kPitchBend;
                e.midiCCOut.value = (int8)data_[0];
                e.midiCCOut.value2 = (int8)data_[1];
            } else {
                e.midiCCOut.controlNumber = kind == 0xd0 ? (uint8)kAfterTouch : (uint8)kCtrlProgramChange;
                e.midiCCOut.value = (int8)data_[0];
            }
        }
        events->addEvent(e);
    }

    void note(IEventList *events, int ch, int pitch, int velocity) {
        Event e = {};
        if (velocity) {
            e.type = Event::kNoteOnEvent;
            e.noteOn.channel = (int16)ch;
            e.noteOn.pitch = (int16)pitch;
            e.noteOn.velocity = velocity / 127.f;
            e.noteOn.noteId = -1;
        } else {
            e.type = Event::kNoteOffEvent;
            e.noteOff.channel = (int16)ch;
            e.noteOff.pitch = (int16)pitch;
            e.noteOff.noteId = -1;
        }
        if (events->addEvent(e) == kResultOk) {
            held_[ch * 128 + pitch] = velocity != 0;
        }
    }

    void readEvents(IEventList &events) {
        for (int32 i = 0; i < events.getEventCount(); i++) {
            Event e = {};
            if (events.getEvent(i, e) != kResultOk) {
                continue;
            }
            if (e.type == Event::kNoteOnEvent) {
                int velocity = seven(e.noteOn.velocity);
                send((velocity ? 0x90 : 0x80) | (e.noteOn.channel & 15), e.noteOn.pitch, velocity);
            } else if (e.type == Event::kNoteOffEvent) {
                send(0x80 | (e.noteOff.channel & 15), e.noteOff.pitch, seven(e.noteOff.velocity));
            } else if (e.type == Event::kPolyPressureEvent) {
                send(0xa0 | (e.polyPressure.channel & 15), e.polyPressure.pitch, seven(e.polyPressure.pressure));
            } else if (e.type == Event::kDataEvent && e.data.type == DataEvent::kMidiSysEx) {
                bridge_.midi(e.data.bytes, e.data.size);
            }
        }
    }

    const bool instrument_;
    uint8_t status_ = 0, data_[2] = {};
    int have_ = 0;
    std::bitset<16 * 128> held_;
    norns::Bridge bridge_;
    HWND window_ = NULL;
    uint32_t reported_ = 0;
    float silence_[kMaxBlock] = {};
};

const FUID kInstrumentUID(0x7A1C9E04, 0x5B2D4F31, 0x9C8E11D2, 0x4A6F0B17);
const FUID kEffectUID(0x7A1C9E04, 0x5B2D4F31, 0x9C8E11D2, 0x4A6F0B18);

} // namespace

BEGIN_FACTORY_DEF("Noodles (unofficial norns port)", "https://github.com/KalleGnOhm/noodles", "")

DEF_CLASS2(INLINE_UID_FROM_FUID(kInstrumentUID), PClassInfo::kManyInstances, kVstAudioEffectClass, "Noodles", 0,
           PlugType::kInstrumentSynth, NOODLES_VERSION, kVstVersionString, Verdandi::createInstrument)

DEF_CLASS2(INLINE_UID_FROM_FUID(kEffectUID), PClassInfo::kManyInstances, kVstAudioEffectClass, "Noodles FX", 0,
           PlugType::kFx, NOODLES_VERSION, kVstVersionString, Verdandi::createEffect)

END_FACTORY
