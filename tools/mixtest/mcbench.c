/* mcbench.c - CPU cost of streamed music: decode (music_service) and mix (mixer_render) measured
 * separately, single thread, no audio device:  mcbench FILE [RATE=44100] [SECONDS=60]
 * Output 0 stereo + output 8 7.1 (ALSA order), stream bus on both. Prints CPU ms per second of audio.
 * Build: gcc -O2 -pthread -Isrc tools/mixtest/mcbench.c src/{music,mixer,wav,resample,chmap,mp3_impl,ogg_impl,flac_impl,aac}.c -lm
 *   (+ AAC: -DAVB_HAVE_AAC -Isrc/vendor/faad2/include and the FAAD2 objects, e.g. build/src/vendor/faad2/libfaad/*.o after make)
 * GPL-2.0-or-later. */
#include "../../src/mixer.h"
#include "../../src/music.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
void plat_lock(void) {}
void plat_unlock(void) {}
uint32_t plat_ms(void) { return 0; }
static int opened;
void plat_log(const char *f, ...) { if (!strncmp(f, "music: playing", 14)) opened = 1; va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr); }
void ev_post(uint8_t t, uint8_t a, uint8_t b, uint8_t c) { (void)t; (void)a; (void)b; (void)c; }
static double cpu(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void sink(unsigned o, const int16_t *b, uint32_t n, unsigned nch) { (void)o; (void)b; (void)n; (void)nch; }
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: mcbench FILE [RATE] [SECONDS]\n"); return 2; }
    uint32_t rate = argc > 2 ? (uint32_t)atoi(argv[2]) : 44100; double secs = argc > 3 ? atof(argv[3]) : 60;
    mixer_init(rate); mixer_set_sink(sink);
    int8_t r[8] = { 0, 1, 5, 4, 6, 7, 2, 3 }; mixer_set_output(8, 8, r);
    mixer_route_bus(BUSR_STREAM, MIX_ALLOUT);
    music_init(rate, "/nonexistent");
    music_play_file(argv[1], 1, 1, 0);       /* loop */
    int16_t d[2];
    while (!(opened && music_state() == MUS_PLAY)) { music_service(); music_read(d, 0); }
    double tdec = 0, tmix = 0; static int16_t b[1024 * 2];
    uint32_t total = (uint32_t)(secs * rate);
    for (uint32_t done = 0; done < total; done += 1024) {
        double a = cpu(); while (music_service()) {} double m = cpu();
        mixer_render(b, 1024); double e = cpu();
        tdec += m - a; tmix += e - m;
    }
    printf("%s: decode %.2f ms/s, mix %.2f ms/s (%.2f%% + %.2f%% of one core), starves %u\n", argv[1],
           tdec * 1000 / secs, tmix * 1000 / secs, tdec * 100 / secs, tmix * 100 / secs, music_starves());
    return 0;
}
