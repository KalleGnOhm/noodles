// Noodles' window as the module sees it: the screen and button states it shares for the DAW
// plugin, and the controls it takes back. its own file so that windows.h and Rack stay apart
#pragma once

#include <cstdint>
#include <string>

#include "device_skin.h"  // skin_state_t, SKIN_*
#include "remote_protocol.h" // SN_*

struct NornsView {
    skin_state_t state;
    uint8_t rgba[64][128][4]; // the screen
};

bool view_running();
// an audio file for norns (UTF-8 path); returns what to tell
std::string view_drop(const std::string &path);
// start Noodles, unless it runs or is on its way
void view_launch();
// false: Noodles is not running. fills v when there is something newer than *frame
bool view_read(NornsView &v, uint32_t *frame);
void view_send(int kind, int n, int value);
// false: there is no grid to show
bool view_grid(sn_grid_t &g);
// false: there is no arc to show
bool view_arc(sn_arc_t &a);
