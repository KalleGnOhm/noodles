// the virtual grid and arc on Windows: the calls of macos/vgrid_device.h, and the "serial port"
// that monome_platform_win.c reads and writes for it (there are no pseudo terminals here)
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../macos/vgrid_device.h"

#ifdef __cplusplus
extern "C" {
#endif

// libmonome takes the serial number from what follows the '-'
#define VGRID_WIN_PATH "grid-m0000001"
#define VARC_WIN_PATH "arc-m0000002"

// the rotation the script gave the grid (0-3, quarter turns): the window stands to match
extern void vgrid_win_set_rotation(int rotation);
extern int vgrid_win_rotation(void);
// the key on the unturned grid that the turned one calls x,y. cols/rows: the unturned size
extern void vgrid_win_turned(int rotation, int cols, int rows, int x, int y, int *px, int *py);

// which virtual device a path names (0 grid, 1 arc), -1 if it is a real port
extern int vgrid_win_device(const char *path);
extern void vgrid_win_write(int which, const uint8_t *data, size_t n); // host to device
extern size_t vgrid_win_read(int which, uint8_t *data, size_t n);      // device to host
extern size_t vgrid_win_queued(int which);

#ifdef __cplusplus
}
#endif
