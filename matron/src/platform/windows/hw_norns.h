// SETUP > "Control the hardware norns": K1-K3 and E1-E3 go over the network to a real norns,
// as lua lines on matron's websocket (the one maiden uses), and its screen comes back the same
// way. nothing is installed on it. no windows here
#pragma once

#include <stdint.h>

enum { HW_OFF = 0, HW_CONNECTING, HW_ON };

// both are called from any thread. changed: failed means it went off by itself. screen: the
// hardware's picture whenever it differs, 128 x 64 levels of 0-15, row by row
// list: what a line given to hw_ask() printed between "NOODLESP:" and '\035'
void hw_listen(void (*changed)(int state, bool failed), void (*screen)(const unsigned char *level),
               void (*list)(const char *text));
void hw_switch(bool on);
int hw_state(void);
// these do nothing unless it is on
void hw_key(int n, int z);
void hw_enc(int n, int delta);   // a knob turned
void hw_nudge(int n, int delta); // a computer key: one menu step each
void hw_ask(const char *line); // a line of lua to run there
// MIX TAPE HOME PARAMS (1-4) on the hardware, and which of them it shows (0: its script)
void hw_page(int n);
int hw_page_read(void);
void hw_page_listen(void (*changed)(void));
// a note, CC, bend or the like, for the script there as MIDI port 1
void hw_midi(int status, int d1, int d2);
// one of the 16 knobs: only the newest line of each goes, some 60 times a second
void hw_knob(int slot, const char *line);

// the virtual grid and arc on the hardware: a little lua there listens to what the script lights
// on grid.vports[1] / arc.vports[1] (a real one keeps working) and presses keys and turns rings
// there. gone again when this is switched off. changed: from any thread
void hw_sim_listen(void (*grid)(void), void (*arc)(void));
void hw_sim(void); // put it there, if on
void hw_grid_read(uint8_t level[16][16]);      // [y][x], 16 x 8, 0-15
void hw_arc_read(uint8_t level[4][64]);
void hw_grid_key(int x, int y, int z);         // from 0
void hw_arc_turn(int ring, int delta);
void hw_arc_key(int ring, int z);
