/* stubs.c - platform stand-ins so tools/test_mixer.py can drive src/mixer.c through ctypes.
 * GPL-2.0-or-later. */
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <math.h>
void plat_lock(void) {}
void plat_unlock(void) {}
uint32_t plat_ms(void) { return 0; }
void plat_log(const char *fmt, ...) { (void)fmt; }
void ev_post(uint8_t t, uint8_t a, uint8_t b, uint8_t c) { (void)t; (void)a; (void)b; (void)c; }
/* stream bus: a 330 Hz saw while stream_on */
int stream_on; static uint32_t sp;
uint32_t music_read(int16_t *out, uint32_t n)
{
    if (!stream_on) return 0;
    for (uint32_t k = 0; k < n; k++, sp++) { int16_t v = (int16_t)((sp * 330u * 65536u / 44100u) & 0xFFFF) / 3; out[2 * k] = v; out[2 * k + 1] = (int16_t)-v; }
    return n;
}
/* 1.4 multichannel stream: stream_mc channels (0 = the stereo saw above), channel s a constant
 * stream_mc_val[s] at positions stream_mc_pos[] */
int stream_mc; int16_t stream_mc_val[8]; uint8_t stream_mc_pos[8];
uint32_t music_read_mc(int16_t *out, uint32_t n, unsigned *nch, uint8_t pos[8])
{
    if (!stream_mc) { *nch = 2; return music_read(out, n); }
    *nch = (unsigned)stream_mc; for (int s = 0; s < 8; s++) pos[s] = stream_mc_pos[s];
    if (!stream_on) return 0;
    for (uint32_t k = 0; k < n; k++) for (int s = 0; s < stream_mc; s++) out[(uint32_t)stream_mc * k + (uint32_t)s] = stream_mc_val[s];
    return n;
}
/* aux sources: a ducked 440 Hz tone (left-heavy) and a dry 1 kHz tone (right) */
static uint32_t ad, an;
void test_aux_d(int32_t *a, uint32_t n) { for (uint32_t k = 0; k < n; k++, ad++) { int32_t v = (int32_t)(6000.0 * sin(ad * 6.2831853 * 440.0 / 44100.0)); a[2 * k] += v; a[2 * k + 1] += v / 2; } }
void test_aux_d2(int32_t *a, uint32_t n) { for (uint32_t k = 0; k < n; k++) { a[2 * k] += 1000; a[2 * k + 1] -= 1000; } }
void test_aux_n(int32_t *a, uint32_t n) { for (uint32_t k = 0; k < n; k++, an++) { int32_t v = (int32_t)(4000.0 * sin(an * 6.2831853 * 1000.0 / 44100.0)); a[2 * k + 1] += v; } }
void *test_aux_d_ptr(void) { return (void *)test_aux_d; }
void *test_aux_d2_ptr(void) { return (void *)test_aux_d2; }
void *test_aux_n_ptr(void) { return (void *)test_aux_n; }
void test_reset(void) { sp = ad = an = 0; }
/* sink: copies of outputs 1-8 for the test */
int16_t sink_buf[9][44100 * 8]; uint32_t sink_frames[9], sink_nch[9];
void test_sink(unsigned o, const int16_t *b, uint32_t n, unsigned nch)
{
    for (uint32_t k = 0; k < n * nch && (sink_frames[o] * nch + k) < 44100u * 8u; k++) sink_buf[o][sink_frames[o] * nch + k] = b[k];
    sink_frames[o] += n; sink_nch[o] = nch;
}
void *test_sink_ptr(void) { return (void *)test_sink; }
void test_sink_clear(void) { for (int o = 0; o < 9; o++) sink_frames[o] = 0; }
