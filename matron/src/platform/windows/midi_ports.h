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
