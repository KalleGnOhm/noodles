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

// the virtual grid's lights (16 x 16 bytes, row by row); cols 0: no grid
void remote_grid(int cols, int rows, const unsigned char *level, int intensity);
// the virtual arc's rings (4 x 64 bytes); NULL: no arc
void remote_arc(const unsigned char *level, int intensity, const double *turns);
// a knob (0-15), X (16) or Y (17) moved by a mod's controller, 0-16383
void remote_follow(int i, int value);

#ifdef __cplusplus
}
#endif
