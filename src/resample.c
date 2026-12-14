#include "resample.h"
#include <stddef.h>

static int16_t s24(const uint8_t *s)
{
    return (int16_t)(s[1] | s[2] << 8);       /* top 16 bits (truncated, as dr_flac's s16 output) */
}

void rs_init(resampler_t *r, uint32_t src, uint32_t dst)
{
    r->step = (uint32_t)(((uint64_t)src << 16) / dst);
    r->pos = 0; r->pl = r->pr = 0; r->primed = 0;
}

uint32_t rs_process(resampler_t *r, const int16_t *in, uint32_t n, int16_t *out, uint32_t max)
{
    uint32_t o = 0;
    if (r->step == 65536) {                 /* same rate: copy */
        if (n > max) n = max;
        for (uint32_t i = 0; i < n * 2; i++) out[i] = in[i];
        return n;
    }
    for (uint32_t i = 0; i < n; i++) {
        int16_t cl = in[2 * i], cr = in[2 * i + 1];
        if (!r->primed) { r->pl = cl; r->pr = cr; r->primed = 1; continue; }
        while (r->pos < 65536 && o < max) {
            int32_t f = (int32_t)r->pos;
            out[2 * o]     = (int16_t)(r->pl + (((int32_t)(cl - r->pl) * f) >> 16));
            out[2 * o + 1] = (int16_t)(r->pr + (((int32_t)(cr - r->pr) * f) >> 16));
            o++;
            r->pos += r->step;
        }
        r->pos -= 65536;
        r->pl = cl; r->pr = cr;
    }
    return o;
}

void pcm_to_s16_stereo(const uint8_t *s, uint32_t frames, int bits, int ch, int16_t *d)
{
    for (uint32_t i = 0; i < frames; i++) {
        int16_t l, r;
        if (bits == 8) {
            l = (int16_t)((s[0] - 128) << 8);
            r = ch == 2 ? (int16_t)((s[1] - 128) << 8) : l;
            s += ch;
        } else if (bits == 24) {
            l = s24(s);
            r = ch == 2 ? s24(s + 3) : l;
            s += 3 * ch;
        } else {
            l = (int16_t)(s[0] | (s[1] << 8));
            r = ch == 2 ? (int16_t)(s[2] | (s[3] << 8)) : l;
            s += 2 * ch;
        }
        d[2 * i] = l; d[2 * i + 1] = r;
    }
}

void rsn_init(resampler_n_t *r, uint32_t src, uint32_t dst, int nch)
{
    r->step = (uint32_t)(((uint64_t)src << 16) / dst);
    r->pos = 0; r->primed = 0; r->nch = nch < 1 ? 1 : nch > 8 ? 8 : nch;
    for (int c = 0; c < 8; c++) r->prev[c] = 0;
}
uint32_t rsn_process(resampler_n_t *r, const int16_t *in, uint32_t n, int16_t *out, uint32_t max)
{
    const int nc = r->nch;
    uint32_t o = 0;
    if (r->step == 65536) {
        if (n > max) n = max;
        for (uint32_t i = 0; i < n * (uint32_t)nc; i++) out[i] = in[i];
        return n;
    }
    for (uint32_t i = 0; i < n; i++) {
        const int16_t *cur = in + (size_t)i * nc;
        if (!r->primed) { for (int c = 0; c < nc; c++) r->prev[c] = cur[c]; r->primed = 1; continue; }
        while (r->pos < 65536 && o < max) {
            int32_t f = (int32_t)r->pos;
            for (int c = 0; c < nc; c++) out[(size_t)o * nc + c] = (int16_t)(r->prev[c] + (((int32_t)(cur[c] - r->prev[c]) * f) >> 16));
            o++;
            r->pos += r->step;
        }
        r->pos -= 65536;
        for (int c = 0; c < nc; c++) r->prev[c] = cur[c];
    }
    return o;
}
void pcm_to_s16_n(const uint8_t *s, uint32_t frames, int bits, int ch, int16_t *d)
{
    uint32_t n = frames * (uint32_t)ch;
    if (bits == 8) for (uint32_t i = 0; i < n; i++) d[i] = (int16_t)((s[i] - 128) << 8);
    else if (bits == 24) for (uint32_t i = 0; i < n; i++) d[i] = s24(s + 3 * i);
    else for (uint32_t i = 0; i < n; i++) d[i] = (int16_t)(s[2 * i] | (s[2 * i + 1] << 8));
}
