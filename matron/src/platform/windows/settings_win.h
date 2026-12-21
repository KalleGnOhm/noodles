// the SETUP button's menu: soundcard, buffer size and sample rate, kept in the file
// "Start SoftNorns.exe" reads (SOFTNORNS_SETTINGS names it)
#pragma once

#include <windows.h>

// true: something was chosen and saved, SoftNorns has to close so that it starts again
bool settings_menu(HWND owner);
