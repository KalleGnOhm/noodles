/*
 * Verdandi on Windows: the window on the main thread, crone and matron on a second one.
 */
#include <exception>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "crone_main.h"
#include "matron_main.h"
#include "sdl_bridge.h"
#include "sidecar.h"

#include <winsock2.h>
#include <atomic>
#include "event_types.h"
#include "events.h"
#include "midi_ports.h"

static int norns_argc;
static char **norns_argv;

static void crone_at_exit(void) {
    crone_stop();
}

static void *norns_thread(void *) {
    try {
        crone_main();
    } catch (const std::exception &e) {
        fprintf(stderr, "norns: cannot start audio: %s\n", e.what());
        _exit(1);
    }
    atexit(crone_at_exit);
    matron_main(norns_argc, norns_argv);
    matron_cleanup();
    crone_cleanup();
    exit(0);
    return NULL;
}

// a norns calls the script's refresh() from its screen hardware, 60 times a second; some
// scripts draw only there. one call at a time is queued, however long Lua takes over it
static std::atomic<bool> refresh_queued;

static void *refresh_run(void *) {
    for (;;) {
        Sleep(16);
        if (!refresh_queued.exchange(true)) event_post(event_data_new(EVENT_SCREEN_REFRESH));
    }
    return NULL;
}

void screen_refresh_start(void) {
    pthread_t tid;
    pthread_create(&tid, NULL, refresh_run, NULL);
}

void screen_refresh_done(void) {
    refresh_queued = false;
}

int main(int argc, char **argv) {
    // norns.log is a pipe or a file: keep it current
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    sidecar_client_init();
    norns_argc = argc;
    norns_argv = argv;
    sdl_bridge_init();
    pthread_t tid;
    pthread_create(&tid, NULL, norns_thread, NULL);
    sdl_bridge_run();
    // the window was closed. Windows' MIDI driver can hang on a process that leaves with ports open
    noodles_midi_close();
    exit(0);
}
