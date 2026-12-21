/*
 * see vgrid_win.h. there is one virtual grid and one virtual arc, and they are never freed:
 * a script may still be writing LEDs while the window is closed.
 */
#include <pthread.h>
#include <string.h>

#include "vgrid_win.h"

struct vgrid_device {
    vgrid_proto_t proto;
    const char *path;
    void (*on_change)(void *ctx);
    void *ctx;
    uint8_t out[1024]; // waiting to be read by libmonome
    size_t have;
};

static struct vgrid_device devices[2] = {{.path = VGRID_WIN_PATH}, {.path = VARC_WIN_PATH}};
static int turn;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

// under lock; a message that does not fit is dropped whole (nothing is reading)
static void queue(struct vgrid_device *d, const uint8_t *m, size_t n) {
    if (d->have + n <= sizeof d->out) {
        memcpy(d->out + d->have, m, n);
        d->have += n;
    }
}

static void plug(struct vgrid_device *d, void (*on_change)(void *ctx), void *ctx) {
    d->on_change = on_change;
    d->ctx = ctx;
    d->have = 0;
}

vgrid_device_t *vgrid_open(const char *id, int cols, int rows, void (*on_change)(void *ctx), void *ctx) {
    pthread_mutex_lock(&lock);
    vgrid_proto_init(&devices[0].proto, id, cols, rows);
    plug(&devices[0], on_change, ctx);
    turn = 0;
    pthread_mutex_unlock(&lock);
    return &devices[0];
}

vgrid_device_t *vgrid_open_arc(const char *id, int rings, void (*on_change)(void *ctx), void *ctx) {
    pthread_mutex_lock(&lock);
    vgrid_proto_init_arc(&devices[1].proto, id, rings);
    plug(&devices[1], on_change, ctx);
    pthread_mutex_unlock(&lock);
    return &devices[1];
}

void vgrid_close(vgrid_device_t *g) {
    pthread_mutex_lock(&lock);
    plug(g, NULL, NULL);
    pthread_mutex_unlock(&lock);
}

const char *vgrid_path(const vgrid_device_t *g) {
    return g->path;
}

static void post(vgrid_device_t *g, const uint8_t *m, size_t n) {
    pthread_mutex_lock(&lock);
    queue(g, m, n);
    pthread_mutex_unlock(&lock);
}

void vgrid_key(vgrid_device_t *g, int x, int y, int down) {
    uint8_t m[3];
    vgrid_proto_key(x, y, down, m);
    post(g, m, sizeof m);
}

void vgrid_enc(vgrid_device_t *g, int n, int delta) {
    while (delta != 0) {
        int step = delta > 127 ? 127 : (delta < -127 ? -127 : delta);
        uint8_t m[3];
        vgrid_proto_enc(n, step, m);
        post(g, m, sizeof m);
        delta -= step;
    }
}

void vgrid_enc_key(vgrid_device_t *g, int n, int down) {
    uint8_t m[2];
    vgrid_proto_enc_key(n, down, m);
    post(g, m, sizeof m);
}

void vgrid_levels(vgrid_device_t *g, uint8_t level[VGRID_MAX][VGRID_MAX], int *intensity) {
    pthread_mutex_lock(&lock);
    memcpy(level, g->proto.level, sizeof g->proto.level);
    *intensity = g->proto.intensity;
    pthread_mutex_unlock(&lock);
}

void vgrid_rings(vgrid_device_t *g, uint8_t ring[VARC_RINGS][VARC_LEDS], int *intensity) {
    pthread_mutex_lock(&lock);
    memcpy(ring, g->proto.ring, sizeof g->proto.ring);
    *intensity = g->proto.intensity;
    pthread_mutex_unlock(&lock);
}

void vgrid_win_set_rotation(int rotation) {
    pthread_mutex_lock(&lock);
    turn = rotation & 3;
    void (*on_change)(void *) = devices[0].on_change;
    void *ctx = devices[0].ctx;
    pthread_mutex_unlock(&lock);
    if (on_change) {
        on_change(ctx);
    }
}

int vgrid_win_rotation(void) {
    pthread_mutex_lock(&lock);
    int r = turn;
    pthread_mutex_unlock(&lock);
    return r;
}

// as libmonome's rotation.c sends to the device
void vgrid_win_turned(int rotation, int cols, int rows, int x, int y, int *px, int *py) {
    switch (rotation & 3) {
    case 1: *px = y; *py = rows - 1 - x; break;
    case 2: *px = cols - 1 - x; *py = rows - 1 - y; break;
    case 3: *px = cols - 1 - y; *py = x; break;
    default: *px = x; *py = y; break;
    }
}

int vgrid_win_device(const char *path) {
    for (int i = 0; i < 2; i++) {
        if (strcmp(path, devices[i].path) == 0) {
            return i;
        }
    }
    return -1;
}

void vgrid_win_write(int which, const uint8_t *data, size_t n) {
    struct vgrid_device *d = &devices[which];
    uint8_t reply[256];
    int changed = 0;
    pthread_mutex_lock(&lock);
    size_t r = vgrid_proto_feed(&d->proto, data, n, reply, sizeof reply, &changed);
    queue(d, reply, r);
    void (*on_change)(void *) = d->on_change;
    void *ctx = d->ctx;
    pthread_mutex_unlock(&lock);
    if (changed && on_change) {
        on_change(ctx);
    }
}

size_t vgrid_win_read(int which, uint8_t *data, size_t n) {
    struct vgrid_device *d = &devices[which];
    pthread_mutex_lock(&lock);
    if (n > d->have) {
        n = d->have;
    }
    memcpy(data, d->out, n);
    d->have -= n;
    memmove(d->out, d->out + n, d->have);
    pthread_mutex_unlock(&lock);
    return n;
}

size_t vgrid_win_queued(int which) {
    pthread_mutex_lock(&lock);
    size_t n = devices[which].have;
    pthread_mutex_unlock(&lock);
    return n;
}
