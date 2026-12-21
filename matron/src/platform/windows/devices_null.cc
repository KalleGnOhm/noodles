/*
 * crow: only the virtual one (vcrow_win.c), as device/device_crow.cc does for a usb crow.
 * serial and HID devices are not ported yet: every init fails, so none is ever added.
 */
#include <pthread.h>
#include <stddef.h>
#include <string.h>
#include <windows.h>

#include "device_crow.h"
#include "device_hid.h"
#include "device_serial.h"
#include "events.h"
#include "clocks/clock_crow.h"
#include "vcrow_win.h"

int dev_crow_init(void *self) {
    struct dev_common *base = (struct dev_common *)self;
    if (strcmp(base->path, VCROW_WIN_PATH) != 0) {
        return -1;
    }
    base->start = &dev_crow_start;
    base->deinit = &dev_crow_deinit;
    return 0;
}

void *dev_crow_start(void *self) {
    struct dev_crow *d = (struct dev_crow *)self;
    while (true) {
        pthread_testcancel();
        size_t len = vcrow_win_read(d->line, sizeof(d->line) - 1);
        if (len == 0) {
            Sleep(1);
            continue;
        }
        d->line[len] = 0;
        if (len > 1) {
            union event_data *ev = event_data_new(EVENT_CROW_EVENT);
            ev->crow_event.dev = self;
            ev->crow_event.id = d->base.id;
            event_post(ev);
            if (strstr(d->line, "^^change(1,1)")) {
                clock_crow_handle_clock();
            }
        }
    }
    return NULL;
}

void dev_crow_deinit(void *) {}

void dev_crow_send(struct dev_crow *, const char *line) {
    vcrow_win_write(line, strlen(line));
    vcrow_win_write("\n", 1);
}

int dev_hid_init(void *) { return -1; }
void *dev_hid_start(void *) { return NULL; }
void dev_hid_deinit(void *) {}


int dev_serial_init(void *, lua_State *) { return -1; }
void *dev_serial_start(void *) { return NULL; }
void dev_serial_deinit(void *) {}
void dev_serial_send(struct dev_serial *, const char *, size_t) {}
