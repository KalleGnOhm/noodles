/*
 * the virtual crow on Windows: macos/vcrow_device.c with its pseudo terminal replaced by two
 * queues (vcrow_win.h). the simulator, its thread and the scope are the same.
 */

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <mmsystem.h>

#include "vcrow_win.h"
#include "vcrow_device.h"

// text for norns waiting to be written; more than this (norns not reading) is dropped
#define OUT_CAP 65536
// redraws while something moves, and how long the scope keeps moving after a change
#define NOTIFY_EVERY (1.0 / 30)
#define SCOPE_SPAN (VCROW_SCOPE * VCROW_SCOPE_BIN)

// text from norns waiting for the simulator
#define IN_CAP 65536

// there is one virtual crow; norns reads and writes it through these (under io_lock)
static pthread_mutex_t io_lock = PTHREAD_MUTEX_INITIALIZER;
static char to_crow[IN_CAP], to_norns[OUT_CAP];
static size_t to_crow_len, to_norns_len;
static HANDLE wake;

struct vcrow_device {
    pthread_t thread;
    volatile int stop;
    vcrow_sim_t *sim;
    char out[OUT_CAP];
    size_t out_len;
    pthread_mutex_t lock; // the fields below
    double in[VCROW_INPUTS];
    double vout[VCROW_OUTPUTS];
    char mode[VCROW_INPUTS][VCROW_LABEL];
    float smin[VCROW_CHANNELS][VCROW_SCOPE], smax[VCROW_CHANNELS][VCROW_SCOPE];
    int64_t bin;                // the bin being filled, counted from the start
    float prev[VCROW_CHANNELS]; // the values at the last tick
    void (*on_change)(void *ctx);
    void *ctx;
};

static double mono(void) {
    LARGE_INTEGER t, f;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)f.QuadPart;
}

size_t vcrow_win_read(char *data, size_t n) {
    pthread_mutex_lock(&io_lock);
    if (n > to_norns_len) {
        n = to_norns_len;
    }
    memcpy(data, to_norns, n);
    to_norns_len -= n;
    memmove(to_norns, to_norns + n, to_norns_len);
    pthread_mutex_unlock(&io_lock);
    return n;
}

void vcrow_win_write(const char *data, size_t n) {
    pthread_mutex_lock(&io_lock);
    if (wake != NULL && to_crow_len + n <= IN_CAP) {
        memcpy(to_crow + to_crow_len, data, n);
        to_crow_len += n;
        SetEvent(wake);
    }
    pthread_mutex_unlock(&io_lock);
}

// device thread only
static void emit(void *ctx, const char *t, size_t n) {
    vcrow_device_t *d = (vcrow_device_t *)ctx;
    if (d->out_len + n > OUT_CAP) {
        return;
    }
    memcpy(d->out + d->out_len, t, n);
    d->out_len += n;
}

static void flush_out(vcrow_device_t *d) {
    pthread_mutex_lock(&io_lock);
    size_t n = OUT_CAP - to_norns_len;
    if (n > d->out_len) {
        n = d->out_len;
    }
    memcpy(to_norns + to_norns_len, d->out, n);
    to_norns_len += n;
    pthread_mutex_unlock(&io_lock);
    memmove(d->out, d->out + n, d->out_len - n);
    d->out_len -= n;
}

static int idx(int64_t bin) {
    return (int)(bin % VCROW_SCOPE);
}

// lock held: the scope up to time t with the present values
static void scope_record(vcrow_device_t *d, double t) {
    int64_t b = (int64_t)floor(t / VCROW_SCOPE_BIN);
    float v[VCROW_CHANNELS];
    for (int c = 0; c < VCROW_INPUTS; c++) {
        v[c] = (float)d->in[c];
    }
    for (int c = 0; c < VCROW_OUTPUTS; c++) {
        v[VCROW_INPUTS + c] = (float)d->vout[c];
    }
    if (b - d->bin > VCROW_SCOPE) {
        d->bin = b - VCROW_SCOPE;
    }
    // bins passed without a tick held the value from before; this one starts with the new
    while (d->bin < b) {
        d->bin++;
        int i = idx(d->bin);
        for (int c = 0; c < VCROW_CHANNELS; c++) {
            float x = d->bin < b ? d->prev[c] : v[c];
            d->smin[c][i] = d->smax[c][i] = x;
        }
    }
    int i = idx(b);
    for (int c = 0; c < VCROW_CHANNELS; c++) {
        if (v[c] < d->smin[c][i]) {
            d->smin[c][i] = v[c];
        }
        if (v[c] > d->smax[c][i]) {
            d->smax[c][i] = v[c];
        }
        d->prev[c] = v[c];
    }
}

static void *run(void *arg) {
    vcrow_device_t *d = (vcrow_device_t *)arg;
    double t0 = mono(), wait = 0, last_change = -10, last_notify = -10;
    double last_in[VCROW_INPUTS] = {0};
    static char buf[IN_CAP];
    while (!d->stop) {
        int ms = (int)ceil(wait * 1000);
        if (ms < 1) {
            ms = 1;
        } else if (ms > 1000) {
            ms = 1000;
        }
        WaitForSingleObject(wake, ms);
        pthread_mutex_lock(&io_lock);
        size_t n = to_crow_len;
        memcpy(buf, to_crow, n);
        to_crow_len = 0;
        pthread_mutex_unlock(&io_lock);
        if (n > 0) {
            vcrow_sim_feed(d->sim, buf, n, mono() - t0);
        }
        double in[VCROW_INPUTS];
        pthread_mutex_lock(&d->lock);
        memcpy(in, d->in, sizeof in);
        pthread_mutex_unlock(&d->lock);
        double t = mono() - t0;
        wait = vcrow_sim_tick(d->sim, t, in);
        flush_out(d);

        double out[VCROW_OUTPUTS];
        vcrow_sim_outputs(d->sim, out);
        pthread_mutex_lock(&d->lock);
        int changed = memcmp(out, d->vout, sizeof out) != 0;
        memcpy(d->vout, out, sizeof out);
        for (int n = 0; n < VCROW_INPUTS; n++) {
            const char *m = vcrow_sim_mode(d->sim, n);
            if (strcmp(m, d->mode[n]) != 0) {
                snprintf(d->mode[n], VCROW_LABEL, "%s", m);
                changed = 1;
            }
        }
        if (memcmp(in, last_in, sizeof in) != 0) {
            memcpy(last_in, in, sizeof in);
            changed = 1;
        }
        scope_record(d, t);
        pthread_mutex_unlock(&d->lock);
        if (changed) {
            last_change = t;
        }
        // while the scope shows a change, the window keeps redrawing
        if (t - last_change < SCOPE_SPAN + 0.1) {
            if (t - last_notify >= NOTIFY_EVERY) {
                last_notify = t;
                if (d->on_change != NULL) {
                    d->on_change(d->ctx);
                }
            }
            double until = last_notify + NOTIFY_EVERY - t;
            if (until < wait) {
                wait = until;
            }
        }
        if (d->out_len > 0 && wait > 0.002) {
            wait = 0.002; // norns has not taken it all yet
        }
    }
    return NULL;
}

vcrow_device_t *vcrow_open(const char *lua_dir, void (*on_change)(void *ctx), void *ctx) {
    vcrow_device_t *d = (vcrow_device_t *)calloc(1, sizeof *d);
    if (d == NULL) {
        return NULL;
    }
    char fw[1024], lib[1024];
    snprintf(fw, sizeof fw, "%s/core/crow/virtual.lua", lua_dir);
    snprintf(lib, sizeof lib, "%s/lib", lua_dir);
    d->sim = vcrow_sim_new(fw, lib, emit, d);
    if (d->sim == NULL) {
        free(d);
        return NULL;
    }
    for (int n = 0; n < VCROW_INPUTS; n++) {
        snprintf(d->mode[n], VCROW_LABEL, "none");
    }
    pthread_mutex_init(&d->lock, NULL);
    d->on_change = on_change;
    d->ctx = ctx;
    timeBeginPeriod(1); // metros and slews need waits finer than the default 15 ms
    pthread_mutex_lock(&io_lock);
    to_crow_len = to_norns_len = 0;
    wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    pthread_mutex_unlock(&io_lock);
    if (pthread_create(&d->thread, NULL, run, d) != 0) {
        pthread_mutex_destroy(&d->lock);
        CloseHandle(wake);
        wake = NULL;
        timeEndPeriod(1);
        vcrow_sim_free(d->sim);
        free(d);
        return NULL;
    }
    return d;
}

void vcrow_close(vcrow_device_t *d) {
    if (d == NULL) {
        return;
    }
    d->stop = 1;
    SetEvent(wake);
    pthread_join(d->thread, NULL);
    pthread_mutex_lock(&io_lock);
    CloseHandle(wake);
    wake = NULL;
    pthread_mutex_unlock(&io_lock);
    timeEndPeriod(1);
    vcrow_sim_free(d->sim);
    pthread_mutex_destroy(&d->lock);
    free(d);
}

const char *vcrow_path(const vcrow_device_t *d) {
    (void)d;
    return VCROW_WIN_PATH;
}

void vcrow_set_input(vcrow_device_t *d, int n, double volts) {
    if (n < 0 || n >= VCROW_INPUTS) {
        return;
    }
    volts = volts < -5 ? -5 : (volts > 10 ? 10 : volts);
    pthread_mutex_lock(&d->lock);
    d->in[n] = volts;
    pthread_mutex_unlock(&d->lock);
    SetEvent(wake);
}

double vcrow_input(vcrow_device_t *d, int n) {
    if (n < 0 || n >= VCROW_INPUTS) {
        return 0;
    }
    pthread_mutex_lock(&d->lock);
    double v = d->in[n];
    pthread_mutex_unlock(&d->lock);
    return v;
}

void vcrow_view(vcrow_device_t *d, vcrow_view_t *v) {
    pthread_mutex_lock(&d->lock);
    memcpy(v->in, d->in, sizeof v->in);
    memcpy(v->out, d->vout, sizeof v->out);
    memcpy(v->mode, d->mode, sizeof v->mode);
    for (int c = 0; c < VCROW_CHANNELS; c++) {
        for (int k = 0; k < VCROW_SCOPE; k++) {
            int i = idx(d->bin + 1 + k); // oldest first, the current bin last
            v->scope_min[c][k] = d->smin[c][i];
            v->scope_max[c][k] = d->smax[c][i];
        }
    }
    pthread_mutex_unlock(&d->lock);
}
