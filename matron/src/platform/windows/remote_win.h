// the plugin's window as a second front panel (windows/vst3/remote_protocol.h)
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// control(kind, n, value) is called from a thread of its own
void remote_init(void (*control)(int kind, int n, int value));
// what the window shows besides the screen
void remote_state(const void *state, int size, int style);
// a new 128x64 picture, rows of `stride` bytes
void remote_frame(const unsigned char *data, int stride);

#ifdef __cplusplus
}
#endif
