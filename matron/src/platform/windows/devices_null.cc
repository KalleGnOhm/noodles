/*
 * stand-ins for the devices not ported to Windows yet (crow, serial, HID).
 * nothing is detected; every init fails, so no device is ever added.
 */
#include <stddef.h>

#include "device_crow.h"
#include "device_hid.h"
#include "device_serial.h"

int dev_crow_init(void *) { return -1; }
void *dev_crow_start(void *) { return NULL; }
void dev_crow_deinit(void *) {}
void dev_crow_send(struct dev_crow *, const char *) {}

int dev_hid_init(void *) { return -1; }
void *dev_hid_start(void *) { return NULL; }
void dev_hid_deinit(void *) {}


int dev_serial_init(void *, lua_State *) { return -1; }
void *dev_serial_start(void *) { return NULL; }
void dev_serial_deinit(void *) {}
void dev_serial_send(struct dev_serial *, const char *, size_t) {}
