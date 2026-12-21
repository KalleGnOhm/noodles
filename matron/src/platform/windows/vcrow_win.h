// the virtual crow on Windows: the calls of macos/vcrow_device.h, and the "serial port" that
// devices_null.cc reads and writes for it (there are no pseudo terminals here)
#pragma once

#include <stddef.h>

#include "../macos/vcrow_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VCROW_WIN_PATH "crow-virtual"

extern size_t vcrow_win_read(char *data, size_t n);         // crow to norns, 0 if nothing
extern void vcrow_win_write(const char *data, size_t n);    // norns to crow

#ifdef __cplusplus
}
#endif
