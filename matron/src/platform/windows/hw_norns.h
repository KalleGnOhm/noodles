// SETUP > "Control the hardware norns": K1-K3 and E1-E3 go over the network to a real norns,
// as lua lines on matron's websocket (the one maiden uses). no windows here
#pragma once

enum { HW_OFF = 0, HW_CONNECTING, HW_ON };

// changed(state, failed) is called from any thread; failed: it went off by itself
void hw_listen(void (*changed)(int state, bool failed));
void hw_switch(bool on);
int hw_state(void);
// these do nothing unless it is on
void hw_key(int n, int z);
void hw_enc(int n, int delta);   // a knob turned
void hw_nudge(int n, int delta); // a computer key: one menu step each
