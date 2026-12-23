// the SETUP button's menu: soundcard, buffer size and sample rate, kept in the file
// "Noodles.exe" reads (NOODLES_SETTINGS names it)
#pragma once

#include <windows.h>

#include <string>

// true: something was chosen and saved, Noodles has to close so that it starts again.
// *controller is the MIDI device picked for port 1, which needs no restart; *script is 1 for
// "send this script to norns", 2 for "get a script from norns", 3 for "control the hardware norns",
// 4 for "install a script from a link"
bool settings_menu(HWND owner, std::string *controller, int *script);

// the device on MIDI port 1 (lua/core/midi.lua), to tick it in the menu
extern "C" void settings_controller_now(const char *name);
