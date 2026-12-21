// between SoftNorns and the plugin's window, on one computer: SoftNorns puts its screen in
// shared memory, the window sends K1-K3 and E1-E3 by UDP. used by
// matron/src/platform/windows/remote_win.c and remote_view.h
#pragma once

#include <stdint.h>

#define SN_REMOTE_PORT 10204
#define SN_SCREEN_NAME "Local\\SoftNornsScreen"
#define SN_RUNNING_NAME "Local\\SoftNornsRunning"   // held by SoftNorns
#define SN_LAUNCHER_NAME "Local\\SoftNornsLauncher" // held by "Start SoftNorns.exe"
#define SN_REG_KEY "Software\\SoftNorns"            // HKCU; "Launcher": path of that program
#define SN_REG_VALUE "Launcher"

typedef struct {
    uint32_t frame;           // counts up with every new picture or state
    uint32_t pixels[64][128]; // 0x00rrggbb
    int32_t style;            // SKIN_STYLE_*
    uint8_t state[256];       // the window's skin_state_t (device_skin.h), toast left out
} sn_screen_t;

enum {
    SN_KEY = 1,    // n: 1-3, value: 1 down, 0 up
    SN_ENC = 2,    // n: 1-3, value: steps
    SN_CLICK = 3,  // n: a button, SKIN_PAGE1..SKIN_MANUAL or SKIN_MUTE
    SN_FADER = 4,  // value: the OUT fader, 0-1000
    SN_STEP = 5,   // value: steps of the output level
    SN_RESET = 6,  // the output level back to 0 dB
};

typedef struct {
    uint8_t kind, n; // SN_*
    int16_t value;
} sn_control_t;
