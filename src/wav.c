#include "wav.h"
#include "resample.h"
#include "chmap.h"
#include <stdlib.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

int wav_open(FILE *f, wav_info_t *w)
{
    uint8_t h[12], c[8], fmt[40];
    int have_fmt = 0;
    memset(w, 0, sizeof *w);
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return -1;
    while (fread(c, 1, 8, f) == 8) {
        uint32_t sz = le32(c + 4);
        if (!memcmp(c, "fmt ", 4)) {
            uint32_t n = sz < sizeof fmt ? sz : sizeof fmt;
            if (fread(fmt, 1, n, f) != n) return -1;
            if (sz > n) fseek(f, (long)(sz - n), SEEK_CUR);
            uint16_t tag = le16(fmt);
            if (tag != 1 && tag != 0xFFFE) return -2;     /* PCM / extensible only */
            w->ch = le16(fmt + 2); w->rate = le32(fmt + 4); w->bits = le16(fmt + 14);
            if (tag == 0xFFFE) {                          /* WAVE_FORMAT_EXTENSIBLE: PCM sub-format, channel mask */
                if (n < 40 || le16(fmt + 24) != 1) return -2;
                w->chmask = le32(fmt + 20);
            }
            if (w->ch < 1 || w->ch > 8 || (w->bits != 8 && w->bits != 16 && w->bits != 24) || !w->rate) return -2;
            have_fmt = 1;
        } else if (!memcmp(c, "data", 4)) {
            if (!have_fmt) return -1;
            w->data_bytes = w->data_left = sz;
            w->data_off = ftell(f);
            return 0;
        } else {
            fseek(f, (long)(sz + (sz & 1)), SEEK_CUR);
        }
    }
    return -1;
}

int wav_rewind(FILE *f, wav_info_t *w)
{
    w->data_left = w->data_bytes;
    return fseek(f, w->data_off, SEEK_SET);
}

uint32_t wav_read(FILE *f, wav_info_t *w, int16_t *dst, uint32_t frames)
{
    uint8_t raw[4096];
    uint32_t fb = (uint32_t)(w->ch * w->bits / 8), done = 0;
    while (done < frames && w->data_left >= fb) {
        uint32_t n = frames - done;
        if (n > sizeof raw / fb) n = sizeof raw / fb;
        if (n > w->data_left / fb) n = w->data_left / fb;
        size_t got = fread(raw, fb, n, f);
        if (!got) { w->data_left = 0; break; }
        if (w->ch <= 2) pcm_to_s16_stereo(raw, (uint32_t)got, w->bits, w->ch, dst + 2 * done);
        else {                                        /* 3-8 channels: the stereo downmix */
            int16_t t[sizeof raw]; uint8_t pos[CHMAP_MAXCH];
            pcm_to_s16_n(raw, (uint32_t)got, w->bits, w->ch, t);
            chmap_from_mask(w->chmask, (unsigned)w->ch, pos);
            chmap_to_stereo(t, (uint32_t)got, pos, (unsigned)w->ch, dst + 2 * done);
        }
        done += (uint32_t)got;
        w->data_left -= (uint32_t)got * fb;
    }
    return done;
}

uint32_t wav_read_n(FILE *f, wav_info_t *w, int16_t *dst, uint32_t frames)
{
    uint8_t raw[6144];
    uint32_t fb = (uint32_t)(w->ch * w->bits / 8), done = 0;
    while (done < frames && w->data_left >= fb) {
        uint32_t n = frames - done;
        if (n > sizeof raw / fb) n = sizeof raw / fb;
        if (n > w->data_left / fb) n = w->data_left / fb;
        size_t got = fread(raw, fb, n, f);
        if (!got) { w->data_left = 0; break; }
        pcm_to_s16_n(raw, (uint32_t)got, w->bits, w->ch, dst + (size_t)w->ch * done);
        done += (uint32_t)got;
        w->data_left -= (uint32_t)got * fb;
    }
    return done;
}

int16_t *wav_load_resampled(const char *path, uint32_t rate, uint32_t *frames)
{
    FILE *f = fopen(path, "rb");
    wav_info_t w;
    if (!f) return NULL;
    if (wav_open(f, &w)) { fclose(f); return NULL; }
    uint32_t in_frames = w.data_bytes / (uint32_t)(w.ch * w.bits / 8);
    uint32_t cap = (uint32_t)((uint64_t)in_frames * rate / w.rate) + 16;
    int16_t *out = malloc((size_t)cap * 4), tmp[2 * 1024];
    if (!out) { fclose(f); return NULL; }
    resampler_t rs; rs_init(&rs, w.rate, rate);
    uint32_t n, o = 0;
    while ((n = wav_read(f, &w, tmp, 1024)) > 0)
        o += rs_process(&rs, tmp, n, out + 2 * o, cap - o);
    fclose(f);
    *frames = o;
    return out;
}
