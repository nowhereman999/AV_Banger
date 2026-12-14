/* bankrender - render a MIDI file through the calibrated song engine with one sound bank, offline.
 * For comparing banks (tools/fetch_free_banks.py --calibrate uses it to level-match them) and for
 * listening comparisons. Plays nothing: it writes a 44.1 kHz 16-bit stereo WAV (or no file with '-').
 *
 *   bankrender [--raw] [--vlc-guard] BANK MIDI OUT.wav|- [START_S [SECONDS]]
 *
 * The bank's synth.gain comes from banks.txt next to BANK (0.81 when it is not listed), exactly as in
 * avbangerd. Prints one line: frames, peak dBFS, RMS dBFS, gated loudness (dB, 400 ms blocks,
 * absolute gate -70 dB and relative gate -10 dB as in ITU-R BS.1770, without the K-weighting), the
 * gain, then tp (true peak, dBTP: 4x oversampled), raw (the synth's own sample peak before the
 * engine's peak guard, dBFS), guard (deepest guard gain reduction, dB; 0.00 = never acted),
 * guarded (frames it turned down) and step (the largest change of the guard gain from one frame to
 * the next: at most 1/82 for the clean guard, a whole step for --vlc-guard). --raw bypasses the
 * guard (tools/calibrate_bank.py measures the bank itself that way); a WAV written with --raw is
 * clamped to 16 bits, so use '-' for overs.
 * --vlc-guard: the pre-1.5 VLC-player peak guard (as AVB_PEAK_GUARD=vlc in avbangerd). */
#include "../src/vlc_song_engine.h"
#include "../src/sfbank.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put16(FILE *f, unsigned v) { fputc(v & 255, f); fputc(v >> 8 & 255, f); }
static void put32(FILE *f, unsigned v) { put16(f, v & 65535); put16(f, v >> 16); }

/* 4x oversampling interpolator for the true peak: windowed sinc, 4 phases x TPT taps */
#define TPT 24
static float tpc[4][TPT];
static void tp_init(void)
{
    for (int ph = 0; ph < 4; ph++)
        for (int k = 0; k < TPT; k++) {
            double t = (k - TPT / 2 + 1) - ph / 4.0, x = M_PI * t;
            double sinc = fabs(t) < 1e-9 ? 1 : sin(x) / x;
            double w = 0.5 + 0.5 * cos(M_PI * t / (TPT / 2.0));   /* Hann over the span */
            tpc[ph][k] = (float)(sinc * w);
        }
}
static double tp_hist[2][TPT]; static unsigned tp_pos;
static double tp_push(double l, double r)
{
    tp_hist[0][tp_pos] = l; tp_hist[1][tp_pos] = r; tp_pos = (tp_pos + 1) % TPT;
    double m = 0;
    for (int c = 0; c < 2; c++)
        for (int ph = 0; ph < 4; ph++) {
            double a = 0;
            for (int k = 0; k < TPT; k++) a += tpc[ph][k] * tp_hist[c][(tp_pos + TPT - 1 - k) % TPT];
            if (fabs(a) > m) m = fabs(a);
        }
    return m;
}

int main(int argc, char **argv)
{
    int raw = 0;
    for (;;) {
        if (argc > 1 && !strcmp(argv[1], "--raw")) { raw = 1; argv++; argc--; }
        else if (argc > 1 && !strcmp(argv[1], "--vlc-guard")) { setenv("AVB_PEAK_GUARD", "vlc", 1); argv++; argc--; }
        else break;
    }
    if (argc < 4) { fprintf(stderr, "usage: bankrender [--raw] [--vlc-guard] BANK MIDI OUT.wav|- [START_S [SECONDS]]\n"); return 2; }
    tp_init();
    double start = argc > 4 ? atof(argv[4]) : 0, secs = argc > 5 ? atof(argv[5]) : 0;
    midi_schedule_t s; char err[256];
    memset(&s, 0, sizeof s);
    if (midi_schedule_load(argv[2], &s, err, sizeof err)) { fprintf(stderr, "midi: %s\n", err); return 1; }
    vlc_song_engine_t *e = vlc_song_engine_new(&s, argv[1], 44100, err, sizeof err);
    if (!e) { fprintf(stderr, "bank: %s\n", err); return 1; }
    vlc_song_engine_guard_bypass(e, raw);
    FILE *f = NULL;
    if (strcmp(argv[3], "-")) {
        f = fopen(argv[3], "wb");
        if (!f) { perror(argv[3]); return 1; }
        fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, f); put32(f, 16); put16(f, 1); put16(f, 2);
        put32(f, 44100); put32(f, 44100 * 4); put16(f, 4); put16(f, 16); fwrite("data\0\0\0\0", 1, 8, f);
    }
    uint64_t skip = (uint64_t)(start * 44100), want = secs > 0 ? (uint64_t)(secs * 44100) : UINT64_MAX;
    uint64_t pos = 0, out = 0; float b[441 * 2]; double peak = 0, sum = 0, blk = 0, tpk = 0;
    size_t nb = 0, cap = 0; double *blocks = NULL; unsigned inblk = 0;
    for (;;) {
        size_t got = vlc_song_engine_read(e, b, 441, 100);
        for (size_t i = 0; i < got && out < want; i++, pos++) {
            if (pos < skip) continue;
            double l = b[i * 2], r = b[i * 2 + 1];
            if (fabs(l) > peak) peak = fabs(l);
            if (fabs(r) > peak) peak = fabs(r);
            { double t = tp_push(l, r); if (t > tpk) tpk = t; }
            sum += l * l + r * r; blk += l * l + r * r;
            if (++inblk == 17640) {
                if (nb == cap) { cap = cap ? cap * 2 : 256; blocks = realloc(blocks, cap * sizeof *blocks); }
                blocks[nb++] = blk / (2.0 * inblk); blk = 0; inblk = 0;
            }
            if (f) {
                for (int c = 0; c < 2; c++) {
                    double v = (c ? r : l) * 32767.0;
                    if (v > 32767) v = 32767;
                    if (v < -32768) v = -32768;
                    put16(f, (unsigned)(int)lrint(v) & 65535);
                }
            }
            out++;
        }
        if (got < 441 || vlc_song_engine_ended(e) || out >= want) break;
    }
    /* gated loudness */
    double g1 = 0; size_t n1 = 0, n2 = 0; double g2 = 0;
    for (size_t i = 0; i < nb; i++) if (10 * log10(blocks[i] + 1e-30) > -70) { g1 += blocks[i]; n1++; }
    double rel = n1 ? 10 * log10(g1 / n1) - 10 : -70;
    for (size_t i = 0; i < nb; i++) if (10 * log10(blocks[i] + 1e-30) > -70 && 10 * log10(blocks[i] + 1e-30) > rel) { g2 += blocks[i]; n2++; }
    double loud = n2 ? 10 * log10(g2 / n2) : -99;
    float rawpk, ming; uint64_t guarded;
    vlc_song_engine_guard_stats(e, &rawpk, &ming, &guarded);
    if (tpk < peak) tpk = peak;
    printf("frames %llu peak %.2f rms %.2f loud %.2f gain %.3f tp %.2f raw %.2f guard %.2f guarded %llu step %.5f\n",
           (unsigned long long)out, 20 * log10(peak + 1e-12), 10 * log10(sum / (2.0 * (out ? out : 1)) + 1e-30),
           loud, sfbank_gain_for(argv[1]), 20 * log10(tpk + 1e-12), 20 * log10(rawpk + 1e-12),
           -20 * log10(ming), (unsigned long long)guarded, vlc_song_engine_guard_step(e));
    if (f) {
        unsigned data = (unsigned)(out * 4);
        fseek(f, 4, SEEK_SET); put32(f, 36 + data); fseek(f, 40, SEEK_SET); put32(f, data); fclose(f);
    }
    vlc_song_engine_delete(e); midi_schedule_free(&s); free(blocks);
    return 0;
}
