#include "link.h"

#include "bridge_client.h"

struct NornsLink {
    norns::Bridge bridge;
};

NornsLink *link_new() {
    return new NornsLink;
}

void link_free(NornsLink *l) {
    delete l; // the bridge says bye
}

bool link_start(NornsLink *l, double sampleRate) {
    l->bridge.start(sampleRate, 0);
    return !l->bridge.taken();
}

bool link_connected(NornsLink *l) {
    return l->bridge.connected();
}

void link_process(NornsLink *l, const float *inL, const float *inR, float *outL, float *outR, size_t n, bool playing,
                  double tempo, double beat) {
    uint32_t flags = tempo > 0 ? NB_HOST_TEMPO | (playing ? NB_HOST_PLAYING : 0) : 0;
    l->bridge.process(inL, inR, outL, outR, n, flags, tempo, beat);
}

void link_midi(NornsLink *l, const uint8_t *bytes, size_t n) {
    l->bridge.midi(bytes, n);
}

size_t link_midi_from_norns(NornsLink *l, uint8_t *out, size_t max) {
    return l->bridge.midiFromNorns(out, max);
}
