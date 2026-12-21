// the SETUP button's menu: soundcard, buffer size and sample rate, kept in the file
// "Noodles.exe" reads (NOODLES_SETTINGS names it)
#pragma once

#include <windows.h>

// true: something was chosen and saved, Noodles has to close so that it starts again
bool settings_menu(HWND owner);
