// draws softnorns.ico, a small picture of the SoftNorns window, and icon-preview.png:
//   clang make-icon.c $(pkg-config --cflags --libs cairo) -o make-icon && ./make-icon
#include <cairo.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979

static void box(cairo_t *cr, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, PI / 2, PI);
    cairo_arc(cr, x + r, y + r, r, PI, 3 * PI / 2);
    cairo_close_path(cr);
}

static void rgb(cairo_t *cr, unsigned c) {
    cairo_set_source_rgb(cr, (c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0);
}

static void fill(cairo_t *cr, double x, double y, double w, double h, double r, unsigned c) {
    box(cr, x, y, w, h, r);
    rgb(cr, c);
    cairo_fill(cr);
}

static void knob(cairo_t *cr, double x, double y, double r) {
    cairo_arc(cr, x, y, r, 0, 2 * PI);
    rgb(cr, 0x5a5a64);
    cairo_fill(cr);
    cairo_set_line_width(cr, r * 0.38);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, x, y - r * 0.15);
    cairo_line_to(cr, x, y - r * 0.8);
    rgb(cr, 0xffb04a);
    cairo_stroke(cr);
}

// on a 32 x 32 field. small sizes leave out the keys and the buttons and draw what is left bigger
static void draw(cairo_t *cr, int size) {
    cairo_scale(cr, size / 32.0, size / 32.0);
    fill(cr, 0, 2, 32, 28, 4.5, 0x6c6c76); // a light rim, to show on a dark taskbar
    fill(cr, 1, 3, 30, 26, 3.8, 0x1d1d21);
    if (size <= 24) {
        knob(cr, 9, 10, 4.6);
        fill(cr, 3, 17, 17, 10, 1.5, 0x000000);
        fill(cr, 5, 19.5, 9, 2, 0, 0xffffff);
        fill(cr, 5, 23, 6, 2, 0, 0x8a8a8a);
        knob(cr, 25.5, 12, 4.2);
        knob(cr, 25.5, 22.5, 4.2);
        return;
    }
    for (int i = 0; i < 6; i++) fill(cr, 3.5 + i * 4.3, 5, 3.2, 2, 0.5, i == 2 ? 0xffb04a : 0x4a4a52);
    fill(cr, 3.5, 10, 3.6, 3.6, 0.8, 0x45454e); // K1
    knob(cr, 11.5, 11.8, 3.2);                  // E1
    fill(cr, 3, 17, 16.5, 10, 1.2, 0x000000);   // the screen, with the menu on it
    fill(cr, 5, 19, 6, 1.5, 0, 0xffffff);
    fill(cr, 5, 21.8, 8, 1.5, 0, 0x8a8a8a);
    fill(cr, 5, 24.4, 5, 1.2, 0, 0x55555a);
    knob(cr, 22.8, 17, 2.6); // E2, E3 and under them K2, K3
    knob(cr, 28, 17, 2.6);
    fill(cr, 20.8, 21.8, 4, 4, 0.8, 0x45454e);
    fill(cr, 26, 21.8, 4, 4, 0.8, 0x45454e);
}

typedef struct {
    unsigned char *data;
    size_t size;
} png_t;

static cairo_status_t keep(void *to, const unsigned char *data, unsigned int n) {
    png_t *p = to;
    p->data = realloc(p->data, p->size + n);
    memcpy(p->data + p->size, data, n);
    p->size += n;
    return CAIRO_STATUS_SUCCESS;
}

static void le(FILE *f, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; i++) fputc(v >> (8 * i) & 255, f);
}

int main(void) {
    const int sizes[] = {16, 20, 24, 32, 48, 64, 128, 256};
    enum { N = 8 };
    png_t png[N] = {0};
    cairo_surface_t *look = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 560, 280);
    cairo_t *all = cairo_create(look);
    cairo_set_source_rgb(all, 0.13, 0.13, 0.13);
    cairo_paint(all);
    int at = 10;
    for (int i = 0; i < N; i++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sizes[i], sizes[i]);
        cairo_t *cr = cairo_create(s);
        draw(cr, sizes[i]);
        cairo_destroy(cr);
        cairo_surface_write_to_png_stream(s, keep, &png[i]);
        if (sizes[i] == 256) {
            cairo_set_source_surface(all, s, 290, 12);
            cairo_paint(all);
        } else if (sizes[i] <= 64) {
            cairo_set_source_surface(all, s, at, 30);
            cairo_paint(all);
            at += sizes[i] + 14;
        } else {
            cairo_set_source_surface(all, s, 70, 120);
            cairo_paint(all);
        }
        cairo_surface_destroy(s);
    }
    cairo_surface_write_to_png(look, "icon-preview.png");

    FILE *f = fopen("softnorns.ico", "wb");
    le(f, 0, 2), le(f, 1, 2), le(f, N, 2);
    uint32_t offset = 6 + 16 * N;
    for (int i = 0; i < N; i++) {
        le(f, sizes[i] & 255, 1), le(f, sizes[i] & 255, 1), le(f, 0, 2), le(f, 1, 2), le(f, 32, 2);
        le(f, (uint32_t)png[i].size, 4), le(f, offset, 4);
        offset += (uint32_t)png[i].size;
    }
    for (int i = 0; i < N; i++) fwrite(png[i].data, 1, png[i].size, f);
    fclose(f);
    return 0;
}
