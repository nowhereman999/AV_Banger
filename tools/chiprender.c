/* chiprender - offline renderer for the AV_Banger 1.0 chip engines (no audio device).
 *   chiprender FILE [subtune] [seconds] [out.wav]       chip music file via chipmus backends
 *   chiprender --live TYPE [seconds] [out.wav]          built-in register demo on a live chip
 *                                                       TYPE: sn76489 sn76494 segapsg ay8910 ym2149 sid6581 sid8580 opl2 opl3 opll
 * Prints frames, CPU seconds and real-time load (% of one core) and peak level. */
#define _GNU_SOURCE
#include "chipmus.h"
#include "livechip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

static const char *fmtname[] = { "none", "SID", "VGM", "tracker", "GME", "AdPlug", "YM", "PMD", "MDX", "Musica", "Orch90", "BWII" };

static double peak_db(const char *wav)
{
    FILE *f = fopen(wav, "rb"); if (!f) return -999;
    fseek(f, 44, SEEK_SET); int16_t b[4096]; size_t n; int pk = 0;
    while ((n = fread(b, 2, 4096, f)) > 0) for (size_t i = 0; i < n; i++) { int v = abs(b[i]); if (v > pk) pk = v; }
    fclose(f);
    return pk ? 20.0 * log10(pk / 32768.0) : -999;
}

static void wav_hdr(FILE *f, uint32_t frames, uint32_t rate)
{
    uint32_t data = frames * 4, riff = data + 36, br = rate * 4, fl = 16; uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fl, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f);
    fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

struct ev { double t; int kind; int port; int reg; int val; };
/* demo scripts: a few notes per chip so the render proves sound comes out */
static int live_type(const char *s)
{
    const char *n[] = { "", "sn76489", "sn76494", "segapsg", "ay8910", "ym2149", "sid6581", "sid8580", "opl2", "opl3", "opll" };
    for (int i = 1; i < LC_TYPES; i++) if (!strcmp(s, n[i])) return i;
    return 0;
}

static void demo_writes(int slot, int type, int step)
{
    static const double hz[8] = { 261.63, 293.66, 329.63, 349.23, 392.0, 440.0, 493.88, 523.25 };
    double f = hz[step % 8]; uint32_t clk = lc_clock(slot);
    switch (type) {
    case LC_SN76489: case LC_SN76494: case LC_SEGAPSG: {
        double base = type == LC_SN76494 ? clk / 4.0 : clk / 32.0;   /* SN76494 has no /8 prescaler */
        unsigned n = (unsigned)(base / f); if (n > 1023) n = 1023;
        lc_write_data(slot, 0x80 | (n & 15)); lc_write_data(slot, (n >> 4) & 63);
        lc_write_data(slot, 0x90 | 0);                       /* ch0 full volume */
        if (step % 4 == 3) { lc_write_data(slot, 0xE4); lc_write_data(slot, 0xF0 | 4); } else lc_write_data(slot, 0xFF);
        break;
    }
    case LC_AY8910: case LC_YM2149: {
        unsigned n = (unsigned)(clk / (16.0 * f));
        lc_write(slot, 0, 0, n & 255); lc_write(slot, 0, 1, (n >> 8) & 15);
        lc_write(slot, 0, 7, 0x3E); lc_write(slot, 0, 8, 15);
        break;
    }
    case LC_SID6581: case LC_SID8580: {
        unsigned n = (unsigned)(f * 16777216.0 / clk);
        if (step == 0) { lc_write(slot, 0, 24, 15); lc_write(slot, 0, 5, 0x09); lc_write(slot, 0, 6, 0xA0); lc_write(slot, 0, 2, 0); lc_write(slot, 0, 3, 8); }
        lc_write(slot, 0, 4, 0x40);
        lc_write(slot, 0, 0, n & 255); lc_write(slot, 0, 1, n >> 8);
        lc_write(slot, 0, 4, 0x41);                         /* pulse + gate */
        break;
    }
    case LC_OPL2: case LC_OPL3: {
        if (step == 0) {
            if (type == LC_OPL3) lc_write(slot, 1, 0x05, 0x01);   /* OPL3 mode */
            lc_write(slot, 0, 0x01, 0x20);
            lc_write(slot, 0, 0x20, 0x01); lc_write(slot, 0, 0x23, 0x01);
            lc_write(slot, 0, 0x40, 0x10); lc_write(slot, 0, 0x43, 0x00);
            lc_write(slot, 0, 0x60, 0xF2); lc_write(slot, 0, 0x63, 0xF2);
            lc_write(slot, 0, 0x80, 0x55); lc_write(slot, 0, 0x83, 0x55);
            lc_write(slot, 0, 0xC0, 0x31);           /* additive: pure tone */
        }
        /* fnum = f * 2^20 / (clk/72) / 2^(block-1); OPL3 clk/288 */
        double fs = type == LC_OPL3 ? clk / 288.0 : clk / 72.0; int block = 4;
        unsigned fn = (unsigned)(f * (double)(1 << (20 - block)) / fs);
        lc_write(slot, 0, 0xB0, 0x00);
        lc_write(slot, 0, 0xA0, fn & 255); lc_write(slot, 0, 0xB0, 0x20 | (block << 2) | ((fn >> 8) & 3));
        break;
    }
    case LC_OPLL: {
        double fs = clk / 72.0; int block = 4;
        unsigned fn = (unsigned)(f * 262144.0 / fs / (1 << (block - 1)));
        lc_write(slot, 0, 0x30, 0x30);                      /* instrument 3 (piano), vol 0 */
        lc_write(slot, 0, 0x20, 0x00);
        lc_write(slot, 0, 0x10, fn & 255); lc_write(slot, 0, 0x20, 0x10 | (block << 1) | ((fn >> 8) & 1));
        break;
    }
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: chiprender FILE [sub] [secs] [out.wav] | --live TYPE [secs] [out.wav]\n"); return 1; }
    { const char *e = getenv("AVB_SID_ENGINE"); if (e && *e) { chipmus_set_sid_engine(strcmp(e, "residfp") != 0); lc_set_sid_engine(strcmp(e, "residfp") != 0); } }
    if (!strcmp(argv[1], "--live")) {
        if (argc < 3) return 1;
        int t = live_type(argv[2]); if (!t) { fprintf(stderr, "unknown chip %s\n", argv[2]); return 1; }
        double secs = argc > 3 ? atof(argv[3]) : 4.0; const char *out = argc > 4 ? argv[4] : NULL;
        uint32_t rate = 44100;
        lc_init(rate); lc_set_latency(0);
        if (lc_attach(0, (unsigned)t, 0)) return 2;
        uint32_t total = (uint32_t)(secs * rate), done = 0; int step = 0;
        FILE *f = out ? fopen(out, "wb") : NULL; if (f) wav_hdr(f, total, rate);
        int32_t acc[441 * 2]; int16_t o[441 * 2]; int pk = 0;
        struct timespec c0, c1; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c0);
        while (done < total) {
            if (done % (rate / 4) < 441) demo_writes(0, t, step++);
            memset(acc, 0, sizeof acc);
            lc_render_add(acc, 441);
            for (int i = 0; i < 882; i++) { int v = acc[i]; if (v > 32767) v = 32767; if (v < -32768) v = -32768; o[i] = (int16_t)v; if (abs(v) > pk) pk = abs(v); }
            if (f) fwrite(o, 4, 441, f);
            done += 441;
        }
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
        double cpu = (c1.tv_sec - c0.tv_sec) + (c1.tv_nsec - c0.tv_nsec) / 1e9;
        if (f) fclose(f);
        printf("live %-8s %.1f s  cpu %.3f s  load %.2f%% of one core  peak %.1f dBFS\n", argv[2], secs, cpu, 100.0 * cpu / secs,
               pk ? 20 * log10(pk / 32768.0) : -999.0);
        lc_shutdown();
        return pk ? 0 : 3;
    }
    unsigned sub = argc > 2 ? (unsigned)atoi(argv[2]) : 0;
    double secs = argc > 3 ? atof(argv[3]) : 20.0;
    const char *out = argc > 4 ? argv[4] : "/tmp/chiprender.wav";
    double cpu = 0; int fmt = 0;
    long fr = chipmus_render_file(argv[1], sub, secs, out, &cpu, &fmt);
    if (fr < 0) { printf("%s: could not open\n", argv[1]); return 2; }
    double s = fr / 44100.0;
    double pk = peak_db(out);
    printf("%-40s %-8s %6.1f s  cpu %.3f s  load %.2f%% of one core  peak %.1f dBFS\n", argv[1], fmtname[fmt], s, cpu,
           s > 0 ? 100.0 * cpu / s : 0.0, pk);
    return (fr > 0 && pk > -90) ? 0 : 3;
}
