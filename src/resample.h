/* resample.h - tiny streaming linear-interpolation resampler + format
 * conversion helpers (portable core). Output is always int16 stereo. */
#ifndef RESAMPLE_H
#define RESAMPLE_H
#include <stdint.h>
typedef struct {
    uint32_t step;      /* Q16: src_rate / dst_rate */
    uint32_t pos;       /* Q16 fractional position */
    int16_t  pl, pr;    /* previous input frame */
    int      primed;
} resampler_t;
void     rs_init(resampler_t *r, uint32_t src_rate, uint32_t dst_rate);
/* in: n stereo frames. out: room for max frames. returns frames written.
 * Size out for n*(dst/src)+2 frames. */
uint32_t rs_process(resampler_t *r, const int16_t *in, uint32_t n, int16_t *out, uint32_t max);
/* convert raw PCM (8-bit unsigned, 16- or 24-bit LE, 1 or 2 ch) to int16 stereo */
void     pcm_to_s16_stereo(const uint8_t *src, uint32_t frames, int bits, int ch, int16_t *dst);
/* 1.4 multichannel: the same linear interpolation for 1-8 interleaved channels */
typedef struct { uint32_t step, pos; int16_t prev[8]; int primed, nch; } resampler_n_t;
void     rsn_init(resampler_n_t *r, uint32_t src_rate, uint32_t dst_rate, int nch);
uint32_t rsn_process(resampler_n_t *r, const int16_t *in, uint32_t n, int16_t *out, uint32_t max);
/* raw PCM (8/16/24-bit, ch channels) to int16 with the same channels (24-bit: the top 16 bits) */
void     pcm_to_s16_n(const uint8_t *src, uint32_t frames, int bits, int ch, int16_t *dst);
#endif
