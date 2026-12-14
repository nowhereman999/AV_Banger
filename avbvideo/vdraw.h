/* Persistent indexed and RGB draw layer, transparent wherever coverage is zero. */
#ifndef AVB_VDRAW_H
#define AVB_VDRAW_H
#include <stdint.h>
typedef struct {
    int width, height;
    uint8_t *index, *coverage;
    uint8_t pen;
    uint32_t direct_pen; /* zero for indexed, opaque ARGB otherwise */
    uint32_t *rgb;       /* allocated only on first RGB command */
    const uint32_t *palette;
    int half_x, half_y; /* PMODE drawing uses a 256 by 192 coordinate grid */
} avbv_draw;
/* Floor division keeps negative points outside the canvas. */
static inline int avbv_half(int v, int half)
{
    return half ? v/2 - (v<0 && v%2!=0) : v;
}
enum { AVBV_DIRECT = 254 }; /* coverage tag, never an alpha value */
void avbv_rgb(avbv_draw *d, const uint8_t *a, unsigned n);
void avbv_draw_command(avbv_draw *layer, unsigned sub, const uint8_t *args, unsigned count);
/* PAINT: 4-connected flood fill. border_set=0 fills every touching pixel of the
 * start colour (including empty). border_set=1 stops at border (no-op if the
 * start pixel is already the border colour). Empty (coverage 0) is its own colour. */
void avbv_paint(avbv_draw *d, int x, int y, uint8_t color, int border_set, uint8_t border);
/* PRESET a point: write background without changing the pen. */
void avbv_preset(avbv_draw *d, int x, int y, uint8_t bg);
/* Copy an inclusive rectangle. 0 = empty / off-canvas (w/h left 0). Caller frees. */
int avbv_get_rect(const avbv_draw *d, int x1, int y1, int x2, int y2,
                  uint8_t **index, uint8_t **coverage, int *w, int *h);
/* PUT actions: 0 PSET, 1 PRESET (complement of source colour, ^63), 2 AND, 3 OR, 4 NOT.
 * Only source pixels with coverage != 0 are applied. clip_on=1 clips to inclusive (cx2,cy2). */
enum { AVB_PUT_PSET = 0, AVB_PUT_PRESET = 1, AVB_PUT_AND = 2, AVB_PUT_OR = 3, AVB_PUT_NOT = 4 };
void avbv_put(avbv_draw *d, int x, int y, int clip_on, int cx2, int cy2,
              const uint8_t *index, const uint8_t *coverage, int w, int h, int action);
/* ECB DRAW cursor and string. scale defaults to 4 (one pixel per unit), angle 0-3 CCW. */
typedef struct { int x, y, scale, angle; } avbv_draw_pos;
void avbv_draw_string(avbv_draw *d, avbv_draw_pos *pos, const char *s, unsigned n);
#endif
