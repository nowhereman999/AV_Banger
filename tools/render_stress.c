/* render_stress.c - offline stress render of the mixer to a WAV (no ALSA/UART).
 * Usage: render_stress on|off NVOICES SECONDS out.wav [basedir]
 *        render_stress midi NOTES SECONDS out.wav [sf2]
 *        render_stress song N SECONDS out.wav NSFX [basedir] [gs.sf2]
 *   song mode (v0.4): plays song N from basedir/songs through the song player (worker
 *   thread loads/renders the bank) plus NSFX looping sample voices; paced in real time.
 *   midi mode: GM reset, then NOTES notes (e.g. 64) spread over 15 melodic channels
 *   (different programs, pans, mod wheel, expression, sustain, reverb/chorus sends, pitch
 *   bend) plus a drum pattern on channel 10, all through the protocol-level MIDI parser
 *   (midi_in_byte, running status). Prints peak, synth voices and render CPU vs real time.
 * Starts NVOICES sfx (001..016, looping, vol 255) staggered 20 ms apart at master 255,
 * prints peak and hard-clip counts. Build: make render_stress */
#include "../src/mixer.h"
#include "../src/wav.h"
#include "../src/midi.h"
#include "../src/song.h"
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
void plat_lock(void) {} void plat_unlock(void) {}
uint32_t plat_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
void plat_log(const char *f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr); }
uint32_t music_read(int16_t *o, uint32_t n) { (void)o; (void)n; return 0; }
uint32_t music_read_mc(int16_t *o, uint32_t n, unsigned *nch, uint8_t *pos) { (void)o; (void)n; (void)pos; *nch = 2; return 0; }
static void put32(FILE *f, uint32_t v) { fwrite(&v, 4, 1, f); }
static void put16(FILE *f, uint16_t v) { fwrite(&v, 2, 1, f); }
static midi_in_t mi;
static void M(int n, ...) { va_list a; va_start(a, n); for (int i = 0; i < n; i++) midi_in_byte(&mi, (uint8_t)va_arg(a, int)); va_end(a); }
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void hdr(FILE *f, uint32_t rate, uint32_t total)
{
    fwrite("RIFF", 1, 4, f); put32(f, 36 + total * 4); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 2); put32(f, rate); put32(f, rate * 4); put16(f, 4); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, total * 4);
}
static const int prog[16] = { 0, 48, 33, 24, 40, 56, 65, 73, 19, 0, 11, 89, 4, 61, 71, 52 };
static void dense_setup(void)
{
    M(6, 0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7);                        /* GM System On */
    for (int c = 0; c < 16; c++) if (c != 9) {
        M(2, 0xC0 | c, prog[c]);
        M(3, 0xB0 | c, 7, 100); M(2, 10, (c * 37) % 128); M(2, 11, 110);  /* vol, pan, expr (running status) */
        M(2, 91, 60); M(2, 93, 30);                                   /* reverb, chorus sends */
    }
}
/* Dense live pattern every 250 ms; repeat=1 restarts it every 5 s for long CPU runs. */
static void dense_step(uint32_t ms, int notes, unsigned *stepp, int *onp, int repeat)
{
    unsigned step = *stepp; int on = *onp;
    if (ms < step * 250) return;
    unsigned s = repeat ? step % 20 : step;
    if (repeat && s == 0) on = 0;
    M(3, 0x99, 36, 110); M(2, 42, 90); if (s & 1) M(2, 38, 100);      /* drums, running status */
    if (on < notes && s < 8) {                                       /* ramp up held notes */
        int per = (notes + 7) / 8;
        for (int i = 0; i < per && on < notes; i++, on++) {
            int c = on % 15; if (c >= 9) c++;
            M(3, 0x90 | c, 36 + (on * 7) % 60, 70 + on % 50);
        }
        for (int c = 0; c < 16; c++) if (c != 9) M(3, 0xB0 | c, 64, 127);  /* sustain */
    }
    if (s == 10) for (int c = 0; c < 16; c++) M(3, 0xB0 | c, 1, 100);   /* vibrato */
    if (s == 12) for (int c = 0; c < 16; c++) M(3, 0xE0 | c, 0x00, 0x50); /* bend up */
    if (s == 13) for (int c = 0; c < 16; c++) M(3, 0xD0 | c, 90);         /* ch pressure (2 bytes) */
    if (s == 14) { for (int c = 0; c < 16; c++) { M(3, 0xE0 | c, 0, 0x40); M(3, 0xB0 | c, 1, 0); } }
    if (s == 16) for (int c = 0; c < 16; c++) { M(3, 0xB0 | c, 64, 0); M(3, 0xB0 | c, 123, 0); }
    *onp = on; *stepp = step + 1;
}
static int midi_main(int argc, char **argv)
{
    int notes = atoi(argv[2]); double sec = atof(argv[3]);
    const char *sf = argc > 5 ? argv[5] : "/usr/share/sounds/sf2/FluidR3_GM.sf2";
    uint32_t rate = 44100, total = (uint32_t)(sec * rate), blk = 441, done = 0;
    mixer_init(rate); mixer_set_limiter(1); mixer_set_master(255);
    if (midi_init(sf, rate, notes > 128 ? notes + 32 : 256)) return 1;
    mixer_set_aux(midi_render_add);
    while (!midi_ready()) usleep(20000);
    midi_in_reset(&mi);
    dense_setup();
    FILE *f = fopen(argv[4], "wb"); hdr(f, rate, total);
    int16_t *buf = malloc(blk * 4); int peak = 0, on = 0, maxv = 0; double cpu = 0;
    unsigned step = 0;
    while (done < total) {
        uint32_t ms = (uint32_t)((uint64_t)done * 1000 / rate);
        dense_step(ms, notes, &step, &on, 0);
        double t0 = now_s();
        mixer_render(buf, blk);
        cpu += now_s() - t0;
        unsigned v = midi_active_voices(); if ((int)v > maxv) maxv = (int)v;
        for (uint32_t k = 0; k < blk * 2; k++) { int a = abs(buf[k]); if (a > peak) peak = a; }
        fwrite(buf, 4, blk, f); done += blk;
    }
    fclose(f);
    printf("midi: notes=%d events=%u max_synth_voices=%d peak=%d (%.2f dBFS) clips=%u render_cpu=%.1f%% of real time (one core)\n",
           notes, midi_events(), maxv, peak, peak ? 20.0 * __builtin_log10(peak / 32767.0) : -999.0, mixer_clips(), 100.0 * cpu / sec);
    return peak > 100 ? 0 : 2;
}
static int song_main(int argc, char **argv)
{
    unsigned n = (unsigned)atoi(argv[2]); double sec = atof(argv[3]); int nv = argc > 5 ? atoi(argv[5]) : 0;
    const char *base = argc > 6 ? argv[6] : ".";
    char gs[512]; snprintf(gs, sizeof gs, "%s", argc > 7 ? argv[7] : "");
    if (!gs[0]) snprintf(gs, sizeof gs, "%s/soundfonts/AppleGS-vlc-compat.dls", base);
    uint32_t rate = 44100, total = (uint32_t)(sec * rate), blk = 441, done = 0;
    mixer_init(rate); mixer_set_limiter(1); mixer_set_master(255);
    char p[512];
    for (unsigned i = 1; i <= 16; i++) { uint32_t fr; snprintf(p, sizeof p, "%s/sfx/%03u.wav", base, i);
        int16_t *d = wav_load_resampled(p, rate, &fr); if (d) mixer_set_sfx(i, d, fr); }
    const char *gm = "/usr/share/sounds/sf2/FluidR3_GM.sf2";
    int live_notes = getenv("RENDER_LIVE_NOTES") ? atoi(getenv("RENDER_LIVE_NOTES")) : 0;
    int legacy = getenv("RENDER_LEGACY_LIVE") != NULL;
    midi_set_profile(legacy);
    if (midi_init(legacy ? gm : gs, rate, 128)) return 1;   /* v0.5: live uses the song bank */
    mixer_set_aux(midi_render_add);
    snprintf(p, sizeof p, "%s/songs", base);
    song_init(p, gm, gs, 0);
    int16_t *buf = malloc(blk * 4);
    uint32_t t0 = plat_ms();
    { double speed = getenv("RENDER_TEMPO") ? atof(getenv("RENDER_TEMPO")) : 100.0;
      int q=(int)(speed+0.5); if(q>255)q=255; if(q<10)q=10; song_set_tempo((uint8_t)q); }
    song_play(n, 1);
      unsigned skip = getenv("RENDER_SKIP_FRAMES") ? (unsigned)strtoul(getenv("RENDER_SKIP_FRAMES"),NULL,10) : 0;
    while (song_state() == SONG_LOADING && plat_ms() - t0 < 10000) usleep(1000);
    if (song_state() != SONG_PLAY) { fprintf(stderr, "song failed to start\n"); return 1; }
    printf("song %u: state=%d type=%d start latency %u ms\n", n, song_state(), song_type(), (unsigned)(plat_ms() - t0));
    while (skip) { uint32_t q=skip>441?441:skip; while(!song_buffer_ready(q))usleep(1000); mixer_render(buf,q); skip-=q; }
    FILE *f = fopen(argv[4], "wb"); hdr(f, rate, total);
    for (int v = 0; v < nv; v++) mixer_play_sfx(v, v % 16 + 1, 120, 1);
    int peak = 0, maxv = 0, on = 0; double cpu = 0, worst = 0; unsigned step = 0;
    if (live_notes) { while (!midi_ready()) usleep(20000); midi_in_reset(&mi); dense_setup(); }
    while(!song_buffer_ready(blk))usleep(1000);
    double deadline=now_s();
    while (done < total) {
        if (live_notes) dense_step((uint32_t)((uint64_t)done * 1000 / rate), live_notes, &step, &on, 1);
        double a = now_s(); mixer_render(buf, blk); double dt = now_s() - a; cpu += dt; if (dt > worst) worst = dt;
        unsigned v = midi_active_voices(); if ((int)v > maxv) maxv = (int)v;
        for (uint32_t k = 0; k < blk * 2; k++) { int x = abs(buf[k]); if (x > peak) peak = x; }
        fwrite(buf, 4, blk, f); done += blk;
        deadline+=(double)blk/rate;double delay=deadline-now_s();if(delay>0)usleep((unsigned)(delay*1e6));
    }
    fclose(f);
    printf("song: sfx_voices=%d live_notes=%d (%s live) mask=0x%04X max_synth_voices=%d peak=%d clips=%u consumer_time=%.1f%% of real time (excludes worker), worst 441-frame block %.2f ms of 10.00 ms\n",
           nv, live_notes, legacy ? "legacy" : "calibrated", mixer_active_mask(), maxv, peak, mixer_clips(), 100.0 * cpu / sec, worst * 1000.0);
    unsigned starves=song_buffer_underruns();printf("song PCM underflows=%u\n",starves);
    song_shutdown();midi_shutdown();free(buf);
    return peak > 100 && !starves ? 0 : 2;
}
int main(int argc, char **argv)
{
    if (argc >= 5 && !strcmp(argv[1], "song")) return song_main(argc, argv);
    if (argc >= 5 && !strcmp(argv[1], "midi")) return midi_main(argc, argv);
    if (argc < 5) { fprintf(stderr, "usage: render_stress on|off N SEC out.wav [base]\n"); return 1; }
    int on = strcmp(argv[1], "off") != 0, nv = atoi(argv[2]); double sec = atof(argv[3]);
    const char *base = argc > 5 ? argv[5] : ".";
    uint32_t rate = 44100, total = (uint32_t)(sec * rate), blk = 441, done = 0;
    mixer_init(rate); mixer_set_limiter(on); mixer_set_master(255);
    char p[512];
    for (unsigned i = 1; i <= 16; i++) { uint32_t fr; snprintf(p, sizeof p, "%s/sfx/%03u.wav", base, i);
        int16_t *d = wav_load_resampled(p, rate, &fr); if (d) mixer_set_sfx(i, d, fr); }
    FILE *f = fopen(argv[4], "wb");
    fwrite("RIFF", 1, 4, f); put32(f, 36 + total * 4); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 2); put32(f, rate); put32(f, rate * 4); put16(f, 4); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, total * 4);
    int16_t *buf = malloc(blk * 4); int started = 0; long fullscale = 0; int peak = 0;
    while (done < total) {
        while (started < nv && done >= (uint32_t)started * 882) { mixer_play_sfx(started, started % 16 + 1, 255, 1); started++; }
        mixer_render(buf, blk);
        for (uint32_t k = 0; k < blk * 2; k++) { int a = abs(buf[k]); if (a > peak) peak = a; if (a >= 32767) fullscale++; }
        fwrite(buf, 4, blk, f); done += blk;
    }
    fclose(f);
    printf("limiter=%s voices=%d peak=%d (%.2f dBFS) internal_clips=%u fullscale_samples=%ld\n",
           on ? "on" : "off", nv, peak, 20.0 * __builtin_log10(peak / 32767.0), mixer_clips(), fullscale);
    return 0;
}
