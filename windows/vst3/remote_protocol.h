// between Noodles and the plugin's window, on one computer: Noodles puts its screen in
// shared memory, the window sends K1-K3 and E1-E3 by UDP. used by
// matron/src/platform/windows/remote_win.c and remote_view.h
#pragma once

#include <stdint.h>

#define SN_REMOTE_PORT 10204
#define SN_SCREEN_NAME "Local\\NoodlesScreen"
#define SN_RUNNING_NAME "Local\\NoodlesRunning"   // held by Noodles
#define SN_LAUNCHER_NAME "Local\\NoodlesLauncher" // held by "Noodles.exe"
#define SN_REG_KEY "Software\\Noodles"            // HKCU; "Launcher": path of that program
#define SN_REG_VALUE "Launcher"

typedef struct {
    uint32_t frame;           // counts up with every new picture or state
    uint32_t pixels[64][128]; // 0x00rrggbb
    int32_t style;            // SKIN_STYLE_*
    uint8_t state[256];       // the window's skin_state_t (device_skin.h), toast left out
} sn_screen_t;

// the virtual grid's lights, for the module "Noodles Grid". as the device has them, unturned
#define SN_GRID_NAME "Local\\NoodlesGrid"

typedef struct {
    uint32_t frame;              // counts up with every change
    int32_t cols, rows;          // 0: no grid is plugged in
    int32_t intensity;           // 0-15
    uint8_t level[16][16];       // [y][x], 0-15
} sn_grid_t;

// the virtual arc's rings, for the module "Noodles Arc"
#define SN_ARC_NAME "Local\\NoodlesArc"

typedef struct {
    uint32_t frame;              // counts up with every change
    int32_t plugged;             // 0: no arc is plugged in
    int32_t intensity;           // 0-15
    uint8_t level[4][64];        // [ring][led], 0-15, led 0 at the top, clockwise
    float turn[4];               // where each knob's dot is, in turns: the same in every view
} sn_arc_t;

// where a ring's lights point, in turns from the top: the clockwise end of the brightest
// run of lights. -1: nowhere in particular (dark, all alike, or several runs)
static inline double sn_arc_end(const uint8_t *ring) {
    int most = 0, ends = 0, at = 0;
    for (int i = 0; i < 64; i++) {
        if (ring[i] > most) most = ring[i];
    }
    for (int i = 0; most && i < 64; i++) {
        if (ring[i] == most && ring[(i + 1) % 64] != most) ends++, at = i;
    }
    return ends == 1 ? at / 64.0 : -1;
}

// Noodles keeps the dot of each on-screen knob. turning moves it (dot += ticks). the lights
// only move it while the X/Y pad or a CC knob is being moved: a script may also draw things
// that wander by themselves (a playhead), and the dot of a knob being turned must not jump
typedef struct {
    double seen;              // where the lights pointed
    uint32_t turned, wandered; // ms: the last turn; the lights moving with nothing touched
} sn_arc_dot_t;

static inline void sn_arc_follow(sn_arc_dot_t *d, double *dot, const uint8_t *ring, uint32_t now,
                                 uint32_t pad) {
    const double end = sn_arc_end(ring);
    const int turning = d->turned && now - d->turned < 600, moving = pad && now - pad < 600;
    if (end != d->seen && !turning) {
        if (!moving) d->wandered = now;
        else if (end >= 0 && !(d->wandered && now - d->wandered < 1500)) *dot = end;
    }
    d->seen = end;
}

// what a mod's controller (the Electra One) has moved, for the knobs and X/Y pads of
// Noodles, the plugin and Rack to go along. 0-15: CC knobs 1-16, 16 X, 17 Y (values 0-16383), 18-23 the
// amounts of X/Y slots 1-6 (0-100)
#define SN_FOLLOW_NAME "Local\\NoodlesFollow"
#define SN_FOLLOWS 24

typedef struct {
    uint32_t seq[SN_FOLLOWS];    // counts up with every move
    uint16_t value[SN_FOLLOWS];
} sn_follow_t;

#ifdef __cplusplus
// one view's place in it: calls use(i, value) for what was moved since the last look. what
// was moved before the first look is left alone
struct sn_follower {
    uint32_t seen[SN_FOLLOWS] = {};
    bool primed = false;
    template <class F> void each(const sn_follow_t &f, F use) {
        for (int i = 0; i < SN_FOLLOWS; i++) {
            if (primed && f.seq[i] && f.seq[i] != seen[i]) use(i, (int)f.value[i]);
            seen[i] = f.seq[i];
        }
        primed = true;
    }
};
#endif

// the running norns' home folder (wide characters), for files dropped on the plugin or module
#define SN_HOME_NAME "Local\\NoodlesHome"
#define SN_HOME_CHARS 1024

enum {
    SN_KEY = 1,    // n: 1-3, value: 1 down, 0 up
    SN_ENC = 2,    // n: 1-3, value: steps
    SN_CLICK = 3,  // n: a button, SKIN_PAGE1..SKIN_MANUAL or SKIN_MUTE
    SN_FADER = 4,  // value: the OUT fader, 0-1000
    SN_STEP = 5,   // value: steps of the output level
    SN_RESET = 6,  // the output level back to 0 dB
    SN_NUDGE = 7,  // n: 1-3, value: presses of a computer key, one menu step each
    SN_GRID_KEY = 8,  // n: x + y * 16, value: 1 down, 0 up
    SN_GRID_PLUG = 9, // n 0: value 1 a module wants a grid (said again and again), 0 no more.
                      // n 1: the plugin's window wants one; n 2: its size switch, value 1-3
    SN_ARC_ENC = 10,  // n: ring 0-3, value: ticks turned (1024 to the turn)
    SN_ARC_KEY = 11,  // n: ring 0-3, value: 1 pushed, 0 let go
    SN_ARC_PLUG = 12, // as SN_GRID_PLUG
    SN_PARAMS = 14,   // write the list of parameters for the knobs; n: their channel, 0: 1
    SN_MAP = 15,      // n: knob 1-16, value: the parameter's number, 0: none
    SN_DROPPED = 13,  // a sample was dropped: load the one dropped/.last names
    SN_XY = 16,       // the X/Y pad moved. n: 1 X, 2 Y, value: 0-10000
    SN_XY_MAP = 17,   // n: slot 1-6, value: the parameter's number, 0: none
    SN_XY_DEPTH = 19, // n: slot 1-6, value: how much the pad moves it, 0-100 (18 is SN_FOLLOWED)
    SN_FOLLOWED = 18, // inside Noodles only: a mod's controller moved knob n (1-16), X or Y (17, 18), or an amount (19-24)
};

// the computer keys of the norns window (window_keys.c), for the plugin and the module.
// code: the capital letter, digit or ' ', or one of these
enum { SN_CODE_ENTER = 256, SN_CODE_ESC, SN_CODE_BACKSPACE, SN_CODE_UP, SN_CODE_DOWN, SN_CODE_LEFT, SN_CODE_RIGHT };

// SN_KEY: key *n; SN_NUDGE: encoder *n one step *dir; 0: not one of norns' keys
static inline int sn_computer_key(int code, int *n, int *dir) {
    *dir = 0;
    switch (code) {
    case '1': *n = 1; return SN_KEY;
    case '2': case SN_CODE_ESC: case SN_CODE_BACKSPACE: *n = 2; return SN_KEY;
    case '3': case SN_CODE_ENTER: case ' ': *n = 3; return SN_KEY;
    case 'Q': *n = 1, *dir = -1; return SN_NUDGE;
    case 'W': *n = 1, *dir = 1; return SN_NUDGE;
    case 'A': case SN_CODE_UP: *n = 2, *dir = -1; return SN_NUDGE;
    case 'S': case SN_CODE_DOWN: *n = 2, *dir = 1; return SN_NUDGE;
    case 'Z': case SN_CODE_LEFT: *n = 3, *dir = -1; return SN_NUDGE;
    case 'X': case SN_CODE_RIGHT: *n = 3, *dir = 1; return SN_NUDGE;
    default: return 0;
    }
}

typedef struct {
    uint8_t kind, n; // SN_*
    int16_t value;
} sn_control_t;
