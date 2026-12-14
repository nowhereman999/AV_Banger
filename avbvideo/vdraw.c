/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vdraw.h"
#include "../src/vproto.h"
#include <stdlib.h>
#include <string.h>

static int coord(const uint8_t *p)
{
    unsigned u = (unsigned)p[0]*256 + p[1];
    return u < 32768 ? (int)u : (int)u - 65536;
}

static void store_pixel(avbv_draw *d, size_t pos, uint8_t index)
{
    if (d->direct_pen) {
        d->rgb[pos] = d->direct_pen;
        d->coverage[pos] = AVBV_DIRECT;
    } else {
        d->index[pos] = index;
        d->coverage[pos] = 255;
    }
}

static uint32_t paint_key(const avbv_draw *d, size_t pos)
{
    return d->coverage[pos] == AVBV_DIRECT ? d->rgb[pos] : d->index[pos];
}

/* Legacy picture and logical operations work with palette indices. */
static uint8_t nearest(const avbv_draw *d, size_t pos)
{
    if (d->coverage[pos] != AVBV_DIRECT) return d->index[pos];
    uint32_t c = d->rgb[pos];
    int best = 3*255*255+1, index = 0;
    for (int i = 0; i < 256; ++i) {
        uint32_t p = d->palette[i];
        int r = (int)((c>>16)&255) - (int)((p>>16)&255);
        int g = (int)((c>>8)&255) - (int)((p>>8)&255);
        int b = (int)(c&255) - (int)(p&255);
        int dist = r*r + g*g + b*b;
        if (dist < best) { best = dist; index = i; if (!dist) break; }
    }
    return (uint8_t)index;
}

static void pixel(avbv_draw *d, int x, int y)
{
    x=avbv_half(x,d->half_x); y=avbv_half(y,d->half_y);
    if ((unsigned)x >= (unsigned)d->width || (unsigned)y >= (unsigned)d->height) return;
    size_t pos = (size_t)y*d->width+x;
    store_pixel(d, pos, d->pen);
}

void avbv_rgb(avbv_draw *d, const uint8_t *a, unsigned n)
{
    if (!((n == 4 && a[0] == 0x8e) || (n == 8 && a[0] == 0x8f))) return;
    if (!d->rgb) {
        d->rgb = calloc((size_t)d->width*d->height, sizeof *d->rgb);
        if (!d->rgb) return;
    }
    uint32_t saved = d->direct_pen;
    d->direct_pen = 0xff000000u | (a[n-3]<<16) | (a[n-2]<<8) | a[n-1];
    if (n == 8) {
        pixel(d, coord(a+1), coord(a+3));
        d->direct_pen = saved;
    }
}

static void span(avbv_draw *d, int x, int y, int w)
{
    if (w<=0) return;
    int end=avbv_half(x+w-1,d->half_x);
    x=avbv_half(x,d->half_x); y=avbv_half(y,d->half_y);
    w=end-x+1;
    if ((unsigned)y >= (unsigned)d->height) return;
    if (x < 0) { w += x; x = 0; }
    if (w > d->width-x) w = d->width-x;
    if (w <= 0) return;
    size_t pos = (size_t)y*d->width+x;
    if (d->direct_pen) {
        for (int i = 0; i < w; ++i) d->rgb[pos+i] = d->direct_pen;
        memset(d->coverage+pos, AVBV_DIRECT, w);
        return;
    }
    memset(d->index+pos, d->pen, w);
    memset(d->coverage+pos, 255, w);
}

static void line(avbv_draw *d, int x, int y, int end_x, int end_y)
{
    int dx = abs(end_x-x), dy = -abs(end_y-y);
    int sx = x < end_x ? 1 : -1, sy = y < end_y ? 1 : -1;
    int err = dx+dy;
    for (;;) {
        pixel(d,x,y);
        if (x == end_x && y == end_y) break;
        int twice = 2*err;
        if (twice >= dy) { err += dy; x += sx; }
        if (twice <= dx) { err += dx; y += sy; }
    }
}

static void circle(avbv_draw *d, int cx, int cy, int radius, int filled)
{
    int x = radius, y = 0, err = 1-radius;
    while (x >= y) {
        for (int sign=-1; sign<=1; sign+=2) {
            if (filled) {
                span(d,cx-x,cy+sign*y,2*x+1);
                span(d,cx-y,cy+sign*x,2*y+1);
            } else {
                pixel(d,cx-x,cy+sign*y); pixel(d,cx+x,cy+sign*y);
                pixel(d,cx-y,cy+sign*x); pixel(d,cx+y,cy+sign*x);
            }
        }
        ++y;
        if (err < 0) err += 2*y+1;
        else { --x; err += 2*(y-x)+1; }
    }
}

void avbv_draw_command(avbv_draw *d, unsigned sub, const uint8_t *a, unsigned n)
{
    if (sub < 0x50 || sub > 0x59 || n != vproto_body(0x40, sub)) return;
    if (sub == 0x50) { d->direct_pen = 0; d->pen = a[0]; return; }
    if (sub == 0x59) { memset(d->coverage, 0, (size_t)d->width*d->height); return; }
    if (sub == 0x56 || sub == 0x57) return; /* gradient and HUD handled by compositor */
    int x = coord(a), y = coord(a+2);
    if (sub == 0x58) { pixel(d,x,y); return; }
    if (sub == 0x54 || sub == 0x55) { circle(d,x,y,a[4],sub==0x55); return; }
    int w = coord(a+4), h = coord(a+6);
    if (sub == 0x51) { line(d,x,y,w,h); return; }
    if (w <= 0 || h <= 0) return;
    int height=d->height << d->half_y;
    int first = y < 0 ? 0 : y, last = y+h < height ? y+h : height;
    for (int row=first; row<last; ++row) {
        if (sub == 0x53 || row == y || row == y+h-1) span(d,x,row,w);
        else { pixel(d,x,row); pixel(d,x+w-1,row); }
    }
}

static int in_layer(const avbv_draw *d, int x, int y)
{
    return (unsigned)x < (unsigned)d->width && (unsigned)y < (unsigned)d->height;
}

void avbv_preset(avbv_draw *d, int x, int y, uint8_t bg)
{
    uint8_t saved = d->pen;
    uint32_t rgb = d->direct_pen;
    d->direct_pen = 0;
    d->pen = bg;
    pixel(d, x, y);
    d->pen = saved;
    d->direct_pen = rgb;
}

void avbv_paint(avbv_draw *d, int x, int y, uint8_t color, int border_set, uint8_t border)
{
    x=avbv_half(x,d->half_x); y=avbv_half(y,d->half_y);
    if (!in_layer(d, x, y)) return;
    size_t area = (size_t)d->width * (size_t)d->height;
    size_t start = (size_t)y * d->width + (size_t)x;
    int start_empty = d->coverage[start] == 0;
    uint32_t start_c = paint_key(d, start);
    if (border_set && !start_empty && start_c == border) return;
    uint8_t *seen = calloc(area, 1);
    int *qx = malloc(area * sizeof *qx), *qy = malloc(area * sizeof *qy);
    if (!seen || !qx || !qy) { free(seen); free(qx); free(qy); return; }
    unsigned qn = 0;
    qx[qn] = x; qy[qn] = y; seen[start] = 1; qn++;
    const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
    for (unsigned i = 0; i < qn; i++) {
        int cx = qx[i], cy = qy[i];
        size_t at = (size_t)cy * d->width + (size_t)cx;
        store_pixel(d, at, color);
        for (int k = 0; k < 4; k++) {
            int nx = cx + dx[k], ny = cy + dy[k];
            if (!in_layer(d, nx, ny)) continue;
            size_t nat = (size_t)ny * d->width + (size_t)nx;
            if (seen[nat]) continue;
            int empty = d->coverage[nat] == 0;
            uint32_t c = paint_key(d, nat);
            if (border_set) {
                if (!empty && c == border) continue;
            } else {
                if (empty != start_empty) continue;
                if (!empty && c != start_c) continue;
            }
            seen[nat] = 1; qx[qn] = nx; qy[qn] = ny; qn++;
        }
    }
    free(seen); free(qx); free(qy);
}

int avbv_get_rect(const avbv_draw *d, int x1, int y1, int x2, int y2,
                  uint8_t **index, uint8_t **coverage, int *w, int *h)
{
    x1=avbv_half(x1,d->half_x); x2=avbv_half(x2,d->half_x);
    y1=avbv_half(y1,d->half_y); y2=avbv_half(y2,d->half_y);
    *index = *coverage = NULL; *w = *h = 0;
    if (x2 < x1) { int t = x1; x1 = x2; x2 = t; }
    if (y2 < y1) { int t = y1; y1 = y2; y2 = t; }
    /* Inclusive corners, clipped to the canvas. */
    if (x2 < 0 || y2 < 0 || x1 >= d->width || y1 >= d->height) return 0;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 >= d->width) x2 = d->width - 1;
    if (y2 >= d->height) y2 = d->height - 1;
    int W = x2 - x1 + 1, H = y2 - y1 + 1;
    if (W <= 0 || H <= 0) return 0;
    size_t n = (size_t)W * (size_t)H;
    uint8_t *ix = malloc(n), *cv = malloc(n);
    if (!ix || !cv) { free(ix); free(cv); return 0; }
    for (int row = 0; row < H; row++) {
        const uint8_t *is = d->index + (size_t)(y1 + row) * d->width + x1;
        const uint8_t *cs = d->coverage + (size_t)(y1 + row) * d->width + x1;
        memcpy(ix + (size_t)row * W, is, (size_t)W);
        memcpy(cv + (size_t)row * W, cs, (size_t)W);
        if (d->rgb) for (int col = 0; col < W; ++col) {
            if (cs[col] != AVBV_DIRECT) continue;
            size_t off = (size_t)row*W+col;
            ix[off] = nearest(d, (size_t)(is-d->index)+col);
            cv[off] = 255;
        }
    }
    *index = ix; *coverage = cv; *w = W; *h = H;
    return 1;
}

void avbv_put(avbv_draw *d, int x, int y, int clip_on, int cx2, int cy2,
              const uint8_t *index, const uint8_t *coverage, int w, int h, int action)
{
    if (!index || !coverage || w <= 0 || h <= 0) return;
    x=avbv_half(x,d->half_x); y=avbv_half(y,d->half_y);
    cx2=avbv_half(cx2,d->half_x); cy2=avbv_half(cy2,d->half_y);
    int x1 = x, y1 = y, x2 = x + w - 1, y2 = y + h - 1;
    if (clip_on) {
        int a = x, b = y, c = cx2, e = cy2;
        if (c < a) { int t = a; a = c; c = t; }
        if (e < b) { int t = b; b = e; e = t; }
        if (x1 < a) x1 = a;
        if (y1 < b) y1 = b;
        if (x2 > c) x2 = c;
        if (y2 > e) y2 = e;
    }
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 >= d->width) x2 = d->width - 1;
    if (y2 >= d->height) y2 = d->height - 1;
    if (x1 > x2 || y1 > y2) return;
    for (int yy = y1; yy <= y2; yy++) for (int xx = x1; xx <= x2; xx++) {
        int sx = xx - x, sy = yy - y;
        if ((unsigned)sx >= (unsigned)w || (unsigned)sy >= (unsigned)h) continue;
        size_t si = (size_t)sy * w + (size_t)sx;
        if (!coverage[si]) continue;
        size_t di = (size_t)yy * d->width + (size_t)xx;
        uint8_t src = index[si];
        uint8_t dst = (action == AVB_PUT_AND || action == AVB_PUT_OR || action == AVB_PUT_NOT) && d->coverage[di] ? nearest(d, di) : 0;
        uint8_t out = src;
        if (action == AVB_PUT_PRESET) out = (uint8_t)(src ^ 63);
        else if (action == AVB_PUT_AND) out = (uint8_t)(dst & src);
        else if (action == AVB_PUT_OR) out = (uint8_t)(dst | src);
        else if (action == AVB_PUT_NOT) out = (uint8_t)(dst ^ 63);
        d->index[di] = out;
        d->coverage[di] = 255;
    }
}

static void rot90(int *dx, int *dy, int angle)
{
    int a = angle & 3;
    while (a--) { int nx = *dy, ny = -*dx; *dx = nx; *dy = ny; }
}

static int draw_num(const char *s, unsigned n, unsigned *i, int *val, int allow_sign)
{
    int neg = 0, any = 0;
    if (allow_sign && *i < n && (s[*i] == '+' || s[*i] == '-')) { neg = s[*i] == '-'; ++*i; }
    int v = 0;
    while (*i < n && s[*i] >= '0' && s[*i] <= '9') {
        v = v * 10 + s[(*i)++] - '0';
        if (v > 32767) return 0;
        any = 1;
    }
    if (!any) return 0;
    *val = neg ? -v : v;
    return 1;
}

void avbv_draw_string(avbv_draw *d, avbv_draw_pos *pos, const char *s, unsigned n)
{
    if (!pos->scale) pos->scale = 4;
    int blank = 0, noup = 0;
    unsigned i = 0;
    while (i < n) {
        char c = s[i];
        if (c == ' ' || c == ';' || c == '\t' || c == ',') { i++; continue; }
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        i++;
        if (c == 'B') { blank = 1; continue; }
        if (c == 'N') { noup = 1; continue; }
        if (c == 'C') {
            int v = d->pen;
            if (i < n && s[i] >= '0' && s[i] <= '9') draw_num(s, n, &i, &v, 0);
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            d->direct_pen = 0;
            d->pen = (uint8_t)v;
            blank = noup = 0;
            continue;
        }
        if (c == 'S') {
            int v = pos->scale;
            if (i < n && s[i] >= '0' && s[i] <= '9') draw_num(s, n, &i, &v, 0);
            if (v < 1) v = 1;
            if (v > 255) v = 255;
            pos->scale = v;
            blank = noup = 0;
            continue;
        }
        if (c == 'A') {
            int v = pos->angle;
            if (i < n && s[i] >= '0' && s[i] <= '9') draw_num(s, n, &i, &v, 0);
            pos->angle = v & 3;
            blank = noup = 0;
            continue;
        }
        if (c == 'X') { /* substring execute is not useful over PRINT #-2 */
            while (i < n && s[i] != ';' && s[i] != ' ') i++;
            blank = noup = 0;
            continue;
        }
        int dx = 0, dy = 0, steps = 1, is_move = 0, rel = 0, mx = 0, my = 0;
        if (c == 'U') { dy = -1; }
        else if (c == 'D') { dy = 1; }
        else if (c == 'L') { dx = -1; }
        else if (c == 'R') { dx = 1; }
        else if (c == 'E') { dx = 1; dy = -1; }
        else if (c == 'F') { dx = 1; dy = 1; }
        else if (c == 'G') { dx = -1; dy = 1; }
        else if (c == 'H') { dx = -1; dy = -1; }
        else if (c == 'M') {
            is_move = 1;
            if (i < n && (s[i] == '+' || s[i] == '-')) rel = 1;
            if (!draw_num(s, n, &i, &mx, 1)) { blank = noup = 0; continue; }
            if (i < n && s[i] == ',') i++;
            if (!draw_num(s, n, &i, &my, 1)) { blank = noup = 0; continue; }
        } else {
            blank = noup = 0;
            continue;
        }
        if (!is_move) {
            if (i < n && s[i] >= '0' && s[i] <= '9') {
                int v = 1;
                draw_num(s, n, &i, &v, 0);
                steps = v;
            }
            rot90(&dx, &dy, pos->angle);
            int dist = steps * pos->scale / 4;
            mx = dx * dist; my = dy * dist; rel = 1;
        } else if (!rel) {
            /* absolute, still honour angle around the origin of the current point? ECB M absolute is raw. */
        }
        int x0 = pos->x, y0 = pos->y;
        int x1 = rel ? x0 + mx : mx;
        int y1 = rel ? y0 + my : my;
        if (!blank) line(d, x0, y0, x1, y1);
        if (!noup) { pos->x = x1; pos->y = y1; }
        blank = noup = 0;
    }
}

/* 40 5A PAINT x y color border (6 bytes). 40 5B PRESET x y (4 bytes): background passed as pen by the caller? handled in scene. */
