// the connection to SoftNorns. its own file so that windows.h and Rack's headers stay apart
#pragma once

#include <cstddef>
#include <cstdint>

struct NornsLink;

NornsLink *link_new();
void link_free(NornsLink *l);
// (re)connect at this sample rate; false: another plugin or module already has SoftNorns
bool link_start(NornsLink *l, double sampleRate);
bool link_connected(NornsLink *l);
// one engine block. the clock: whether it runs, its tempo and the beat at the first frame
void link_process(NornsLink *l, const float *inL, const float *inR, float *outL, float *outR, size_t n, bool playing,
                  double tempo, double beat);
void link_midi(NornsLink *l, const uint8_t *bytes, size_t n);
size_t link_midi_from_norns(NornsLink *l, uint8_t *out, size_t max);
