// WinMM port names and lookup, shared by the MIDI backend and the device monitor
#pragma once

#include <windows.h>
#include <mmsystem.h>

#include <map>
#include <string>

struct midi_port {
    std::string name;
    int in;  // WinMM device index, -1 if the port has no such side
    int out;
};

// every port now present, by device path
std::map<std::string, midi_port> midi_ports_list(void);

bool midi_port_find(const char *path, int *in, int *out);

// the on-screen keyboard (vpanes.cc): a MIDI device with no WinMM port behind it
#define KEYS_MIDI_PATH "softnorns:keys"
#define KEYS_MIDI_NAME "SoftNorns keys"
extern "C" void softnorns_keys_send(const unsigned char *data, unsigned n);
