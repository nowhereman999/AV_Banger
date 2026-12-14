/* mctest.c - offline harness for streamed music through the real music + mixer cores (no ALSA):
 *   mctest FILE RATE LAYOUT SECONDS OUTPREFIX [START_MS]      (env PLACE=mode:pos places the stream bus,
 *   LOOP=1 loops the file, TRACKDIR=dir plays numbered track FILE (a number) from dir instead of a path)
 * LAYOUT of output 8: 71alsa (FL FR RL RR FC LFE SL SR), 51alsa (FL FR RL RR FC LFE), 2, 1 (mono).
 * The stream bus plays on outputs 0 (stereo) and 8; writes OUTPREFIX.o0 / .o8 (raw s16 interleaved).
 * Uses only 1.3 APIs so the same file builds against older sources (stereo bit-identity test).
 * GPL-2.0-or-later. */
#include "../../src/mixer.h"
#include "../../src/music.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
void plat_lock(void) {}
void plat_unlock(void) {}
uint32_t plat_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static atomic_int opened;
void plat_log(const char *f, ...)
{
    if (!strncmp(f, "music: playing", 14)) atomic_store(&opened, 1);
    va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr);
}
void ev_post(uint8_t t, uint8_t a, uint8_t b, uint8_t c) { (void)t; (void)a; (void)b; (void)c; }
static atomic_int run = 1;
static void *dec(void *u) { (void)u; while (atomic_load(&run)) if (!music_service()) usleep(200); return NULL; }
static FILE *o8;
static void sink(unsigned o, const int16_t *b, uint32_t n, unsigned nch) { if (o == 8) fwrite(b, 2, (size_t)n * nch, o8); }
int main(int argc, char **argv)
{
    if (argc < 6) { fprintf(stderr, "usage: mctest FILE RATE LAYOUT SECONDS OUTPREFIX\n"); return 2; }
    uint32_t rate = (uint32_t)atoi(argv[2]); double secs = atof(argv[4]);
    char p[600]; snprintf(p, sizeof p, "%s.o0", argv[5]); FILE *o0 = fopen(p, "wb");
    snprintf(p, sizeof p, "%s.o8", argv[5]); o8 = fopen(p, "wb");
    mixer_init(rate); mixer_set_limiter(0); mixer_set_sink(sink);
    if (!strcmp(argv[3], "71alsa")) { int8_t r[8] = { 0, 1, 5, 4, 6, 7, 2, 3 }; mixer_set_output(8, 8, r); }
    else if (!strcmp(argv[3], "51alsa")) { int8_t r[8] = { 0, 1, 5, 4, 2, 3, -1, -1 }; mixer_set_output(8, 6, r); }
    else mixer_set_output(8, (unsigned)atoi(argv[3]), NULL);
    mixer_route_bus(BUSR_STREAM, MIX_ALLOUT);
    const char *pl = getenv("PLACE");
    if (pl) { unsigned m = 0, q = 0; sscanf(pl, "%u:%x", &m, &q); mixer_place_bus(BUSR_STREAM, m, (uint8_t)q); }
    const char *td = getenv("TRACKDIR"); int lp = getenv("LOOP") != NULL;
    music_init(rate, td ? td : "/nonexistent");
    pthread_t t; pthread_create(&t, NULL, dec, NULL);
    if (td) music_play((unsigned)atoi(argv[1]), lp);
    else music_play_file(argv[1], 1, lp, argc > 6 ? (uint32_t)atoi(argv[6]) : 0);
    int16_t dummy[2];                       /* n = 0 reads only answer the decoder's flush, as the audio thread would */
    for (int i = 0; i < 3000 && !(atomic_load(&opened) && music_state() == MUS_PLAY); i++) { music_read(dummy, 0); usleep(1000); }
    if (music_state() != MUS_PLAY) { fprintf(stderr, "not playing\n"); return 1; }
    /* from here on the decoder runs in step with the renderer (deterministic, no starves): the thread only
     * served the start-up flush handshake */
    atomic_store(&run, 0); pthread_join(t, NULL);
    uint32_t total = (uint32_t)(secs * rate); int16_t b[1024 * 2];
    for (uint32_t done = 0; done < total; ) {
        uint32_t n = total - done > 1024 ? 1024 : total - done;
        for (int i = 0; i < 64 && music_service(); i++) {}
        mixer_render(b, n); fwrite(b, 4, n, o0); done += n;
    }
    fprintf(stderr, "starves=%u\n", music_starves());
    fclose(o0); fclose(o8);
    return 0;
}
