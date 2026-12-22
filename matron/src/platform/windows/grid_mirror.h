// a real grid, seen by the software one (the GRID window and the Rack module): while it is
// plugged in they show its lights and their presses count as its own. keys and lights are
// given as the grid lies on the desk, whatever rotation the script set
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// changed() is called, from any thread, when a grid comes or goes or its lights change
void grid_mirror_listen(void (*changed)(void *ctx));
// false: no real grid. level is [y][x], 0-15; any pointer may be NULL
bool grid_mirror_read(int *cols, int *rows, uint8_t level[16][16], int *intensity);
void grid_mirror_key(int x, int y, int down);

#ifdef __cplusplus
}
#endif
