#include <assert.h>
#include <monome.h>
#include <pthread.h>
#include <search.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../args.h"
#include "../events.h"

#include "device.h"
#include "device_monome.h"
#ifdef _WIN32
#include <string.h>
#include "platform/windows/grid_mirror.h"
#include "platform/windows/vgrid_win.h"
#endif

#define clamp_upper(value, max) ((value) < (max) ? (value) : (max))
#define clamp_lower(value, min) ((value) > (min) ? (value) : (min))
#define clamp_range(value, min, max) clamp_lower(min, clamp_upper(value, max))

// quad offset defaults
static const int quad_xoff[] = {0, 8, 0, 8};
static const int quad_yoff[] = {0, 0, 8, 8};

//------------------------
//-- static functions
static void dev_monome_handle_press(const monome_event_t *e, void *p);
static void dev_monome_handle_lift(const monome_event_t *e, void *p);
static void dev_monome_handle_encoder_delta(const monome_event_t *e, void *p);
static void dev_monome_handle_encoder_press(const monome_event_t *e, void *p);
static void dev_monome_handle_encoder_lift(const monome_event_t *e, void *p);
static void dev_monome_handle_tilt(const monome_event_t *e, void *p);

#ifdef _WIN32
//--- the real grid the software one mirrors (platform/windows/grid_mirror.h): the first one

static pthread_mutex_t mirror_lock = PTHREAD_MUTEX_INITIALIZER;
static struct dev_monome *mirror_md;
static void (*mirror_changed)(void *ctx);
static int mirror_turn, mirror_intensity;
static uint8_t mirror_level[16][16]; // as the grid lies

static void mirror_notify(void) {
    if (mirror_changed)
        mirror_changed(NULL);
}

// the unrotated size; under mirror_lock
static void mirror_shape(int *cols, int *rows) {
    *cols = mirror_md->cols > mirror_md->rows ? mirror_md->cols : mirror_md->rows;
    *rows = mirror_md->cols > mirror_md->rows ? mirror_md->rows : mirror_md->cols;
}

static void mirror_add(struct dev_monome *md) {
    if (md->type != DEVICE_MONOME_TYPE_GRID || strcmp(md->dev.path, VGRID_WIN_PATH) == 0)
        return;
    pthread_mutex_lock(&mirror_lock);
    const bool taken = mirror_md == NULL;
    if (taken) {
        mirror_md = md;
        mirror_turn = 0;
        mirror_intensity = 15;
        memset(mirror_level, 0, sizeof(mirror_level));
    }
    pthread_mutex_unlock(&mirror_lock);
    if (taken)
        mirror_notify();
}

static void mirror_remove(struct dev_monome *md) {
    pthread_mutex_lock(&mirror_lock);
    const bool was = mirror_md == md;
    if (was)
        mirror_md = NULL;
    pthread_mutex_unlock(&mirror_lock);
    if (was)
        mirror_notify();
}

// what has just been sent to the grid
static void mirror_lights(struct dev_monome *md) {
    pthread_mutex_lock(&mirror_lock);
    const bool mine = mirror_md == md;
    if (mine) {
        int cols, rows;
        mirror_shape(&cols, &rows);
        for (int q = 0; q < md->quads; q++) {
            for (int i = 0; i < 64; i++) {
                int x = md->quad_xoff[q] + (i & 7), y = md->quad_yoff[q] + i / 8, px, py;
                vgrid_win_turned(mirror_turn, cols, rows, x, y, &px, &py);
                if (px >= 0 && px < 16 && py >= 0 && py < 16)
                    mirror_level[py][px] = md->data[q][i];
            }
        }
    }
    pthread_mutex_unlock(&mirror_lock);
    if (mine)
        mirror_notify();
}

void grid_mirror_listen(void (*changed)(void *ctx)) {
    mirror_changed = changed;
}

bool grid_mirror_read(int *cols, int *rows, uint8_t level[16][16], int *intensity) {
    pthread_mutex_lock(&mirror_lock);
    const bool there = mirror_md != NULL;
    if (there) {
        int c, r;
        mirror_shape(&c, &r);
        if (cols)
            *cols = c;
        if (rows)
            *rows = r;
        if (level)
            memcpy(level, mirror_level, sizeof(mirror_level));
        if (intensity)
            *intensity = mirror_intensity;
    }
    pthread_mutex_unlock(&mirror_lock);
    return there;
}

void grid_mirror_key(int x, int y, int down) {
    pthread_mutex_lock(&mirror_lock);
    if (mirror_md) {
        int cols, rows;
        mirror_shape(&cols, &rows);
        // the key the script knows this one as
        const int w = mirror_turn & 1 ? rows : cols, h = mirror_turn & 1 ? cols : rows;
        for (int ly = 0; ly < h; ly++) {
            for (int lx = 0; lx < w; lx++) {
                int px, py;
                vgrid_win_turned(mirror_turn, cols, rows, lx, ly, &px, &py);
                if (px != x || py != y)
                    continue;
                union event_data *ev = event_data_new(EVENT_GRID_KEY);
                ev->grid_key.id = mirror_md->dev.id;
                ev->grid_key.x = lx;
                ev->grid_key.y = ly;
                ev->grid_key.state = down;
                event_post(ev);
            }
        }
    }
    pthread_mutex_unlock(&mirror_lock);
}
#endif

//-------------------------
//--- monome device class

// allocate and initialize a new device
int dev_monome_init(void *self) {
    struct dev_monome *md = (struct dev_monome *)self;
    struct dev_common *base = (struct dev_common *)self;
    const char *name;
    const char *serial;
    monome_t *m;

    m = monome_open(md->dev.path);

    if (!m) {
        fprintf(stderr, "error: couldn't open monome device at %s\n", md->dev.path);
        return -1;
    }

    md->m = m;

    memset(md->data, 0, sizeof(md->data));
    memset(md->dirty, 0, sizeof(md->dirty));

    md->rows = monome_get_rows(md->m);
    md->cols = monome_get_cols(md->m);

    if (md->rows == 0 && md->cols == 0) {
        fprintf(stderr, "monome device reporing zero rows/cols; assuming arc\n");
        md->type = DEVICE_MONOME_TYPE_ARC;
        md->quads = 4;

    } else {
        md->type = DEVICE_MONOME_TYPE_GRID;
        md->quads = (md->rows * md->cols) / 64;
        fprintf(stderr, "monome device appears to be a grid; rows=%d; cols=%d; quads=%d\n", md->rows, md->cols,
                md->quads);
    }

    memcpy(md->quad_xoff, quad_xoff, sizeof(quad_xoff));
    memcpy(md->quad_yoff, quad_yoff, sizeof(quad_yoff));

    monome_register_handler(m, MONOME_BUTTON_DOWN, dev_monome_handle_press, md);
    monome_register_handler(m, MONOME_BUTTON_UP, dev_monome_handle_lift, md);
    monome_register_handler(m, MONOME_ENCODER_DELTA, dev_monome_handle_encoder_delta, md);
    monome_register_handler(m, MONOME_ENCODER_KEY_DOWN, dev_monome_handle_encoder_press, md);
    monome_register_handler(m, MONOME_ENCODER_KEY_UP, dev_monome_handle_encoder_lift, md);
    monome_register_handler(m, MONOME_TILT, dev_monome_handle_tilt, md);

    // drop the name set by udev and use libmonome-provided name
    free(base->name);
    name = monome_get_friendly_name(m);
    base->name = strdup(name);

    serial = monome_get_serial(m);
    base->serial = strdup(serial);

    base->start = &dev_monome_start;
    base->deinit = &dev_monome_deinit;
#ifdef _WIN32
    mirror_add(md);
#endif

    return 0;
}

// calculate quadrant number given x/y
static inline uint8_t dev_monome_quad_idx(struct dev_monome *md, uint8_t x, uint8_t y) {
    // are we a 16x8 grid AND rotated 90 or 270 degrees?
    if (md->quads == 2 && md->quad_yoff[1] == 8)
        return ((x > 7) << 1) | (y > 7);
    return ((y > 7) << 1) | (x > 7);
}
// calcalate offset into quad data given x/y
static inline uint8_t dev_monome_quad_offset(uint8_t x, uint8_t y) {
    return ((y & 7) * 8) + (x & 7);
}

// set grid rotation
void dev_monome_set_rotation(struct dev_monome *md, uint8_t rotation) {
    // for 16x8 grid, only update relevant quads which must change with rotation
    if (md->quads == 2) {
        if (rotation == 0 || rotation == 2) {
            md->quad_xoff[1] = 8;
            md->quad_yoff[1] = 0;
        } else {
            md->quad_xoff[1] = 0;
            md->quad_yoff[1] = 8;
        }
    }
    monome_set_rotation(md->m, (monome_rotate_t)rotation);
#ifdef _WIN32
    // the virtual grid's window is turned to match
    if (strcmp(md->dev.path, VGRID_WIN_PATH) == 0) {
        vgrid_win_set_rotation(rotation);
    }
    pthread_mutex_lock(&mirror_lock);
    if (md == mirror_md) {
        mirror_turn = rotation & 3;
    }
    pthread_mutex_unlock(&mirror_lock);
#endif
}

// enable/disable grid tilt
void dev_monome_tilt_enable(struct dev_monome *md, uint8_t sensor) {
    monome_tilt_enable(md->m, sensor);
}
void dev_monome_tilt_disable(struct dev_monome *md, uint8_t sensor) {
    monome_tilt_disable(md->m, sensor);
}

// set a given LED value
void dev_monome_grid_set_led(struct dev_monome *md, uint8_t x, uint8_t y, int8_t val, bool rel) {
    uint8_t q = dev_monome_quad_idx(md, x, y);
    if (rel) {
        md->data[q][dev_monome_quad_offset(x, y)] =
            clamp_range(md->data[q][dev_monome_quad_offset(x, y)] + val, 0, 15);
    } else
        md->data[q][dev_monome_quad_offset(x, y)] = val;
    md->dirty[q] = true;
}

// set a given LED value
void dev_monome_arc_set_led(struct dev_monome *md, uint8_t n, uint8_t x, int8_t val, bool rel) {
    if (rel)
        md->data[n & 3][x & 63] = clamp_range(md->data[n & 3][x & 63] + val, 0, 15);
    else
        md->data[n & 3][x & 63] = val;
    md->dirty[n & 3] = true;
}

// set all LEDs to value
void dev_monome_all_led(struct dev_monome *md, int8_t val, bool rel) {
    if (rel) {
        for (uint8_t q = 0; q < md->quads; q++) {
            for (uint8_t i = 0; i < 64; i++) {
                md->data[q][i] = clamp_range(md->data[q][i] + val, 0, 15);
            }
            md->dirty[q] = true;
        }
    } else {
        for (uint8_t q = 0; q < md->quads; q++) {
            for (uint8_t i = 0; i < 64; i++) {
                md->data[q][i] = val;
            }
            md->dirty[q] = true;
        }
    }
}

// transmit all dirty quads
void dev_monome_refresh(struct dev_monome *md) {
    if (md->m == NULL) {
        return;
    }

    for (int quad = 0; quad < md->quads; quad++) {
        if (md->dirty[quad]) {
            if (md->type == DEVICE_MONOME_TYPE_ARC) {
                monome_led_ring_map(md->m, quad, md->data[quad]);
            } else {
                monome_led_level_map(md->m, md->quad_xoff[quad], md->quad_yoff[quad], md->data[quad]);
            }
            md->dirty[quad] = false;
        }
    }
#ifdef _WIN32
    mirror_lights(md);
#endif
}

// intensity
void dev_monome_intensity(struct dev_monome *md, uint8_t i) {
    if (i > 15)
        i = 15;
    if (md->type == DEVICE_MONOME_TYPE_ARC)
        monome_led_ring_intensity(md->m, i);
    else
        monome_led_intensity(md->m, i);
#ifdef _WIN32
    pthread_mutex_lock(&mirror_lock);
    const bool mine = md == mirror_md;
    if (mine)
        mirror_intensity = i;
    pthread_mutex_unlock(&mirror_lock);
    if (mine)
        mirror_notify();
#endif
}

//--------------------
//--- static functions

static inline void grid_key_event(const monome_event_t *e, void *p, int state) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_GRID_KEY);
    ev->grid_key.id = md->dev.id;
    ev->grid_key.x = e->grid.x;
    ev->grid_key.y = e->grid.y;
    ev->grid_key.state = state;
    event_post(ev);
}

void dev_monome_handle_press(const monome_event_t *e, void *p) {
    grid_key_event(e, p, 1);
}

void dev_monome_handle_lift(const monome_event_t *e, void *p) {
    grid_key_event(e, p, 0);
}

void dev_monome_handle_tilt(const monome_event_t *e, void *p) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_GRID_TILT);
    ev->grid_tilt.id = md->dev.id;
    ev->grid_tilt.sensor = e->tilt.sensor;
    ev->grid_tilt.x = e->tilt.x;
    ev->grid_tilt.y = e->tilt.y;
    ev->grid_tilt.z = e->tilt.z;
    event_post(ev);
}

void dev_monome_handle_encoder_delta(const monome_event_t *e, void *p) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_ARC_ENCODER_DELTA);
    ev->arc_encoder_delta.id = md->dev.id;
    ev->arc_encoder_delta.number = e->encoder.number;
    ev->arc_encoder_delta.delta = e->encoder.delta;
    event_post(ev);
}

void dev_monome_handle_encoder_press(const monome_event_t *e, void *p) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_ARC_ENCODER_KEY);
    ev->arc_encoder_key.id = md->dev.id;
    ev->arc_encoder_key.number = e->encoder.number;
    ev->arc_encoder_key.state = 1;
    event_post(ev);
}

void dev_monome_handle_encoder_lift(const monome_event_t *e, void *p) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_ARC_ENCODER_KEY);
    ev->arc_encoder_key.id = md->dev.id;
    ev->arc_encoder_key.number = e->encoder.number;
    ev->arc_encoder_key.state = 0;
    event_post(ev);
}

int dev_monome_grid_rows(struct dev_monome *md) {
    return monome_get_rows(md->m);
}

int dev_monome_grid_cols(struct dev_monome *md) {
    return monome_get_cols(md->m);
}

void *dev_monome_start(void *md) {
    monome_event_loop(((struct dev_monome *)md)->m);
    return NULL;
}

void dev_monome_deinit(void *self) {
    struct dev_monome *md = (struct dev_monome *)self;
#ifdef _WIN32
    mirror_remove(md);
#endif
    monome_close(md->m); // libmonome frees the monome_t pointer
    md->m = NULL;
}
