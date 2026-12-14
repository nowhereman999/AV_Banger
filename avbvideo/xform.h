/* Sprite scale and rotation (CAPS2 4000), shared by drawing (scene.c) and the sprite questions (collide.c),
 * so HIT / HITTILE see exactly the pixels that are drawn. SPDX-License-Identifier: GPL-2.0-or-later
 *
 * A sprite's cell (w x h) is scaled by scale/16 (0 = 16 = normal, 32 = 2x, 64 = 4x, 8 = half) and turned clockwise
 * by angle/256 of a turn (64 = 90 degrees, 128 = 180, 192 = 270; any step works) about the centre of where the
 * cell would be drawn unscaled, so x,y (WHERE) stays the top-left of the unscaled cell. Integer maths only, with a
 * fixed sine table: every Pi and Mac draws and answers the same pixels. Nearest-pixel sampling (blocky, CoCo-like).
 * The FLIP bits mirror the cell before it is turned. */
#ifndef AVB_XFORM_H
#define AVB_XFORM_H
#include <stdint.h>
#include <stdlib.h>

static const int32_t xf_sin_q[65] = {   /* sin(i/256 turn) * 65536, i = 0..64 */
    0, 1608, 3216, 4821, 6424, 8022, 9616, 11204, 12785, 14359, 15924, 17479, 19024,
    20557, 22078, 23586, 25080, 26558, 28020, 29466, 30893, 32303, 33692, 35062, 36410, 37736,
    39040, 40320, 41576, 42806, 44011, 45190, 46341, 47464, 48559, 49624, 50660, 51665, 52639,
    53581, 54491, 55368, 56212, 57022, 57798, 58538, 59244, 59914, 60547, 61145, 61705, 62228,
    62714, 63162, 63572, 63944, 64277, 64571, 64827, 65043, 65220, 65358, 65457, 65516, 65536,
};
static inline int32_t xf_sin(unsigned a)
{
    a &= 255;
    if (a <= 64) return xf_sin_q[a];
    if (a <= 128) return xf_sin_q[128 - a];
    if (a <= 192) return -xf_sin_q[a - 128];
    return -xf_sin_q[256 - a];
}
static inline int32_t xf_cos(unsigned a) { return xf_sin(a + 64); }

typedef struct {
    int on;               /* 0 = drawn as before (unscaled, unturned) */
    int ox, oy, w, h;     /* top-left of the unscaled cell (canvas or map pixels) and cell size */
    int scale;            /* 16ths */
    int32_t c, s;         /* cos, sin * 65536 */
    int x0, y0, x1, y1;   /* pixels that may be covered: x0 <= x < x1, y0 <= y < y1 */
} xform;

static inline void xform_set(xform *t, int ox, int oy, int w, int h, unsigned scale, unsigned angle)
{
    t->ox = ox; t->oy = oy; t->w = w; t->h = h;
    t->scale = scale ? (int)scale : 16; angle &= 255;
    t->on = t->scale != 16 || angle != 0;
    t->c = xf_cos(angle); t->s = xf_sin(angle);
    if (!t->on) { t->x0 = ox; t->y0 = oy; t->x1 = ox + w; t->y1 = oy + h; return; }
    /* half extents of the turned, scaled cell in half pixels (rounded up), centre in half pixels */
    int64_t hw = (int64_t)w * t->scale, hh = (int64_t)h * t->scale;      /* full size * 16 = half size * 32 ... */
    int64_t ex = (llabs(t->c) * hw + llabs(t->s) * hh) / 65536 / 16 + 2;  /* in half pixels: (w*scale/16)/2*2 */
    int64_t ey = (llabs(t->s) * hw + llabs(t->c) * hh) / 65536 / 16 + 2;
    int64_t cx2 = 2 * (int64_t)ox + w, cy2 = 2 * (int64_t)oy + h;
    t->x0 = (int)((cx2 - ex) >> 1) - 1; t->x1 = (int)((cx2 + ex) >> 1) + 2;
    t->y0 = (int)((cy2 - ey) >> 1) - 1; t->y1 = (int)((cy2 + ey) >> 1) + 2;
}

/* The cell pixel (u,v) shown at pixel (x,y); 0 = none. */
static inline int xform_cell(const xform *t, int x, int y, int *u, int *v)
{
    if (!t->on) {
        *u = x - t->ox; *v = y - t->oy;
        return *u >= 0 && *v >= 0 && *u < t->w && *v < t->h;
    }
    int64_t dx = 2 * (int64_t)x + 1 - (2 * (int64_t)t->ox + t->w);    /* from the centre, in half pixels */
    int64_t dy = 2 * (int64_t)y + 1 - (2 * (int64_t)t->oy + t->h);
    int64_t rx = dx * t->c + dy * t->s;                              /* turned back, * 65536 */
    int64_t ry = -dx * t->s + dy * t->c;
    int64_t den = 2 * (int64_t)t->scale * 65536;                     /* half pixels * scale/16 -> pixels */
    int64_t nu = rx * 16 + (int64_t)t->w * t->scale * 65536, nv = ry * 16 + (int64_t)t->h * t->scale * 65536;
    if (nu < 0 || nv < 0) return 0;
    *u = (int)(nu / den); *v = (int)(nv / den);
    return *u < t->w && *v < t->h;
}
#endif
