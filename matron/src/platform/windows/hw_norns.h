// SETUP > "Control the hardware norns": K1-K3 and E1-E3 go over the network to a real norns,
// as lua lines on matron's websocket (the one maiden uses), and its screen comes back the same
// way. nothing is installed on it. no windows here
#pragma once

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
// one of the 16 knobs: only the newest line of each goes, some 60 times a second
void hw_knob(int slot, const char *line);
