/*
 * see vgrid_win.h. there is one virtual grid, and it is never freed: a script may still be
 * writing LEDs while its window is closed.
 */
#include <pthread.h>
#include <string.h>

#include "vgrid_win.h"

struct vgrid_device {
    vgrid_proto_t proto;
    void (*on_change)(void *ctx);
    void *ctx;
    uint8_t out[1024]; // waiting to be read by libmonome
    size_t have;
};

static struct vgrid_device grid;
static int turn;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

// under lock; a message that does not fit is dropped whole (nothing is reading)
static void queue(const uint8_t *m, size_t n) {
    if (grid.have + n <= sizeof grid.out) {
        memcpy(grid.out + grid.have, m, n);
        grid.have += n;
    }
}

vgrid_device_t *vgrid_open(const char *id, int cols, int rows, void (*on_change)(void *ctx), void *ctx) {
    pthread_mutex_lock(&lock);
    vgrid_proto_init(&grid.proto, id, cols, rows);
    grid.on_change = on_change;
    grid.ctx = ctx;
    grid.have = 0;
    turn = 0;
    pthread_mutex_unlock(&lock);
    return &grid;
}

void vgrid_close(vgrid_device_t *g) {
    pthread_mutex_lock(&lock);
    g->on_change = NULL;
    g->have = 0;
    pthread_mutex_unlock(&lock);
}

const char *vgrid_path(const vgrid_device_t *g) {
    (void)g;
    return VGRID_WIN_PATH;
}

void vgrid_key(vgrid_device_t *g, int x, int y, int down) {
    (void)g;
    uint8_t m[3];
    vgrid_proto_key(x, y, down, m);
    pthread_mutex_lock(&lock);
    queue(m, sizeof m);
    pthread_mutex_unlock(&lock);
}

void vgrid_levels(vgrid_device_t *g, uint8_t level[VGRID_MAX][VGRID_MAX], int *intensity) {
    pthread_mutex_lock(&lock);
    memcpy(level, g->proto.level, sizeof g->proto.level);
    *intensity = g->proto.intensity;
    pthread_mutex_unlock(&lock);
}

void vgrid_win_set_rotation(int rotation) {
    pthread_mutex_lock(&lock);
    turn = rotation & 3;
    void (*on_change)(void *) = grid.on_change;
    void *ctx = grid.ctx;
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

void vgrid_win_write(const uint8_t *data, size_t n) {
    uint8_t reply[256];
    int changed = 0;
    pthread_mutex_lock(&lock);
    size_t r = vgrid_proto_feed(&grid.proto, data, n, reply, sizeof reply, &changed);
    queue(reply, r);
    void (*on_change)(void *) = grid.on_change;
    void *ctx = grid.ctx;
    pthread_mutex_unlock(&lock);
    if (changed && on_change) {
        on_change(ctx);
    }
}

size_t vgrid_win_read(uint8_t *data, size_t n) {
    pthread_mutex_lock(&lock);
    if (n > grid.have) {
        n = grid.have;
    }
    memcpy(data, grid.out, n);
    grid.have -= n;
    memmove(grid.out, grid.out + n, grid.have);
    pthread_mutex_unlock(&lock);
    return n;
}

size_t vgrid_win_queued(void) {
    pthread_mutex_lock(&lock);
    size_t n = grid.have;
    pthread_mutex_unlock(&lock);
    return n;
}
