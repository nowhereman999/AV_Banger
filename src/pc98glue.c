/* pc98glue.c - see pc98glue.h. Mirrors 98fmplayer's own player setup
 * (common/fmplayer_common.c) without the GUI, sound output or any ROM: the YM2608 rhythm
 * section needs Yamaha's drum ROM, which AV_Banger does not use, so rhythm parts are silent. */
#include "pc98glue.h"
#include <stdlib.h>
#include <string.h>
#include <fmdriver/fmdriver.h>
#include <fmdriver/ppz8.h>
#include <libopna/opna.h>
#include <libopna/opnatimer.h>
#include <common/fmplayer_file.h>

enum { SRATE = 55467, CHUNK = 1024 };

struct pc98song {
    struct fmplayer_file *ff;
    struct fmdriver_work work;
    struct opna opna;
    struct opna_timer timer;
    struct ppz8 ppz;
    uint8_t adpcm_ram[0x40000];
    unsigned out_rate;
    uint32_t step, pos;              /* Q16 linear resampler 55467 -> out_rate */
    int16_t buf[CHUNK * 2]; unsigned have, idx; int16_t prev[2];
};

static void w_writereg(struct fmdriver_work *w, unsigned a, unsigned d) { opna_timer_writereg((struct opna_timer *)w->opna, a, d); }
static unsigned w_readreg(struct fmdriver_work *w, unsigned a) { return opna_readreg(((struct opna_timer *)w->opna)->opna, a); }
static uint8_t w_status(struct fmdriver_work *w, bool a1) { uint8_t s = opna_timer_status((struct opna_timer *)w->opna); return a1 ? s : (uint8_t)(s & 0x83); }
static void int_cb(void *u) { struct fmdriver_work *w = u; w->driver_opna_interrupt(w); }
static void mix_cb(void *u, int16_t *b, unsigned n) { ppz8_mix(u, b, n); }

int pc98_valid_pmd(const uint8_t *h, int n)
{
    if (n < 1 + 0x1a || h[0] > 1) return 0;
    unsigned first = h[1] | h[2] << 8;
    if (first != 0x18 && first != 0x1a) return 0;
    for (int i = 0; i < 12; i++) if ((unsigned)(h[1 + 2 * i] | h[2 + 2 * i] << 8) < 0x18) return 0;
    return 1;
}

static void start(pc98song *s)
{
    opna_reset(&s->opna);
    memset(s->adpcm_ram, 0, sizeof s->adpcm_ram);
    opna_adpcm_set_ram_256k(&s->opna.adpcm, s->adpcm_ram);
    opna_timer_reset(&s->timer, &s->opna);
    ppz8_init(&s->ppz, SRATE, 0xa000);
    memset(&s->work, 0, sizeof s->work);
    s->work.opna_writereg = w_writereg;
    s->work.opna_readreg = w_readreg;
    s->work.opna_status = w_status;
    s->work.opna = &s->timer;
    s->work.ppz8 = &s->ppz;
    s->work.ppz8_functbl = &ppz8_functbl;
    opna_timer_set_int_callback(&s->timer, int_cb, &s->work);
    opna_timer_set_mix_callback(&s->timer, mix_cb, &s->ppz);
    fmplayer_file_load(&s->work, s->ff, 1);
    s->pos = 0; s->have = s->idx = 0; s->prev[0] = s->prev[1] = 0;
}

pc98song *pc98_open(const char *path, unsigned out_rate, const char **err)
{
    enum fmplayer_file_error e = FMPLAYER_FILE_ERR_OK;
    struct fmplayer_file *ff = fmplayer_file_alloc(path, &e);
    if (!ff) { *err = fmplayer_file_strerror(e); return 0; }
    pc98song *s = calloc(1, sizeof *s);
    if (!s) { fmplayer_file_free(ff); *err = "out of memory"; return 0; }
    s->ff = ff;
    s->out_rate = out_rate ? out_rate : 48000;
    s->step = (uint32_t)(((uint64_t)SRATE << 16) / s->out_rate);
    start(s);
    return s;
}

void pc98_restart(pc98song *s) { start(s); }

static int16_t *next_frame(pc98song *s)
{
    if (s->idx >= s->have) {
        memset(s->buf, 0, sizeof s->buf);          /* opna_timer_mix adds into the buffer */
        opna_timer_mix(&s->timer, s->buf, CHUNK);
        s->have = CHUNK; s->idx = 0;
    }
    return &s->buf[2 * s->idx++];
}

void pc98_render(pc98song *s, int16_t *out, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        /* advance whole source frames */
        while (s->pos >= 0x10000) {
            int16_t *f = next_frame(s);
            s->prev[0] = f[0]; s->prev[1] = f[1];
            s->pos -= 0x10000;
        }
        /* peek the next frame without consuming it */
        if (s->idx >= s->have) { next_frame(s); s->idx--; }
        const int16_t *nx = &s->buf[2 * s->idx];
        int32_t fr = (int32_t)s->pos;
        out[2 * i]     = (int16_t)(s->prev[0] + (((nx[0] - s->prev[0]) * fr) >> 16));
        out[2 * i + 1] = (int16_t)(s->prev[1] + (((nx[1] - s->prev[1]) * fr) >> 16));
        s->pos += s->step;
    }
}

unsigned pc98_loop_count(const pc98song *s) { return s->work.loop_cnt; }
int pc98_playing(const pc98song *s) { return s->work.playing; }

const char *pc98_title(pc98song *s)
{
    const char *t = s->work.get_comment ? s->work.get_comment(&s->work, 0) : 0;
    return t ? t : "";
}

void pc98_close(pc98song *s)
{
    if (!s) return;
    fmplayer_file_free(s->ff);
    free(s);
}
