/*
 * Windows replacement for hardware/stat.cc: posts EVENT_STAT every two seconds with the
 * whole machine's cpu load and the free space of the volume holding the norns home.
 */
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>
#include <windows.h>

#include "events.h"
#include "hardware/stat.h"

static pthread_t p;

static uint64_t ticks(FILETIME f) {
    return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

static void *stat_check(void *) {
    uint64_t prev_idle = 0, prev_total = 0;
    const char *home = getenv("HOME");
    while (1) {
        FILETIME idle, kernel, user;
        int cpu = 0, disk = 0;
        if (GetSystemTimes(&idle, &kernel, &user)) {
            // kernel time includes idle time
            uint64_t total = ticks(kernel) + ticks(user);
            uint64_t di = ticks(idle) - prev_idle, dt = total - prev_total;
            prev_idle = ticks(idle);
            prev_total = total;
            cpu = dt > 0 ? (int)(100 * (dt - di) / dt) : 0;
        }
        ULARGE_INTEGER free_bytes;
        if (GetDiskFreeSpaceExA(home, &free_bytes, NULL, NULL)) {
            disk = (int)(free_bytes.QuadPart / 1024000);
        }
        union event_data *ev = event_data_new(EVENT_STAT);
        ev->stat.disk = disk;
        ev->stat.temp = 0;
        ev->stat.cpu = cpu;
        ev->stat.cpu1 = ev->stat.cpu2 = ev->stat.cpu3 = ev->stat.cpu4 = cpu;
        event_post(ev);
        sleep(2);
    }
    return NULL;
}

void stat_init(void) {
    pthread_create(&p, NULL, stat_check, NULL);
}

void stat_deinit(void) {
    pthread_cancel(p);
}
