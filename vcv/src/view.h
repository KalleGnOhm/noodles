// Noodles' window as the module sees it: the screen and button states it shares for the DAW
// plugin, and the controls it takes back. its own file so that windows.h and Rack stay apart
#pragma once

#include <cstdint>
#include <string>
#include <vector>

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
bool view_starting(); // the program is on its way
// false: Noodles is not running. fills v when there is something newer than *frame
bool view_read(NornsView &v, uint32_t *frame);
void view_send(int kind, int n, int value);
// false: there is no grid to show
bool view_grid(sn_grid_t &g);
// false: there is no arc to show
bool view_arc(sn_arc_t &a);

// a script parameter that a knob can turn (windows/vst3/knob_params.h)
struct ViewParam {
    int index, knob; // knob: 1-16 that has it, 0: none
    std::string group, name;
};
// the knobs' parameters, fresh from norns: false if it is not running. names: one per knob
bool view_params(int channel, std::vector<ViewParam> &list, std::string names[16]);
// false: the names are as they were
bool view_param_names(uint64_t *seen, std::string names[16]);
// the X/Y pad's six slots: their names and the parameters' numbers. false: as they were
bool view_xy(uint64_t *seen, std::string names[6], int index[6], int amount[6]);
// what a mod's controller has moved; false: Noodles is not running
bool view_follow(sn_follow_t &f);
// knob 1-16, param 0: none
void view_assign(int knob, int param);
