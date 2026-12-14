/* seektest.c - offline harness for 1.4 music start positions and seeks (src/music.c, no ALSA, silent):
 *   seektest FILE RATE SECONDS OUT [START [SEEK_AT SEEK_TO]...]
 * START / SEEK_TO: ms, or NN.NN% (hundredths of a percent); "-" = none. SEEK_AT: output second at which
 * to seek. env LOOP=1 loops; env TRACKDIR=dir: FILE is a track number in that music folder. Writes OUT (raw s16 stereo at RATE) and prints, per seek, the time the
 * decoder took ("seek_ms=") and music_now_ms / music_total_ms before and after. GPL-2.0-or-later. */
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
static atomic_int opened, seeked;
void plat_log(const char *f, ...)
{
    if (!strncmp(f, "music: playing", 14)) atomic_store(&opened, 1);
    if (!strncmp(f, "music: seek", 11)) atomic_store(&seeked, 1);
    va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr);
}
void ev_post(uint8_t t, uint8_t a, uint8_t b, uint8_t c) { (void)t; (void)a; (void)b; (void)c; }
static atomic_int run = 1;
static void *dec(void *u) { (void)u; while (atomic_load(&run)) if (!music_service()) usleep(200); return NULL; }
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static int pos(const char *s, uint32_t *v)
{
    const char *pc = strchr(s, '%');
    if (pc) { *v = (uint32_t)(atof(s) * 100 + 0.5); return MUS_POS_PCT; }
    *v = (uint32_t)strtoul(s, NULL, 10); return MUS_POS_MS;
}
/* run the decoder thread until done() (the flush handshake needs a reader, as the audio thread) */
static void spin(atomic_int *flag)
{
    atomic_store(&run, 1); pthread_t t; pthread_create(&t, NULL, dec, NULL);
    int16_t d[2];
    for (int i = 0; i < 30000 && !atomic_load(flag); i++) { music_read(d, 0); usleep(100); }
    for (int i = 0; i < 50; i++) { music_read(d, 0); usleep(100); }   /* the prefill after the log line */
    atomic_store(&run, 0); pthread_join(t, NULL);
}
int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: seektest FILE RATE SECONDS OUT [START [AT TO]...]\n"); return 2; }
    uint32_t rate = (uint32_t)atoi(argv[2]); double secs = atof(argv[3]);
    FILE *o = fopen(argv[4], "wb"); if (!o) return 2;
    music_init(rate, "/nonexistent");
    int lp = getenv("LOOP") != NULL;
    uint32_t sv = 0; int sm = MUS_POS_MS;
    if (argc > 5 && strcmp(argv[5], "-")) sm = pos(argv[5], &sv);
    /* music_play_file only takes ms: use the track API through a temp dir link for percent starts */
    if (getenv("TRACKDIR")) {                     /* 1.4: a numbered track in a music folder: FILE = the track number */
        unsigned n = (unsigned)atoi(argv[1]); char tp[600];
        music_init(rate, getenv("TRACKDIR"));
        int rc = music_track_path(n, tp, sizeof tp);
        fprintf(stderr, "track %u -> %s (count %u)\n", n, rc ? "not found" : tp, music_track_count());
        if (rc) return 1;
        music_play_at(n, lp, sv, sm);
    } else if (sm == MUS_POS_PCT || getenv("TRACK")) {
        char dir[] = "/tmp/seektestXXXXXX"; if (!mkdtemp(dir)) return 2;
        const char *dot = strrchr(argv[1], '.'); char l[600]; snprintf(l, sizeof l, "%s/001%s", dir, dot ? dot : "");
        char ab[4096]; if (!realpath(argv[1], ab)) return 2;
        if (symlink(ab, l)) return 2;
        music_init(rate, dir); music_play_at(1, lp, sv, sm);
    } else music_play_file(argv[1], 1, lp, sv);
    double t0 = now_s(); spin(&opened);
    fprintf(stderr, "open_ms=%.1f total_ms=%u now_ms=%u state=%d\n", (now_s() - t0) * 1000, music_total_ms(), music_now_ms(), music_state());
    uint32_t total = (uint32_t)(secs * rate), done = 0; int16_t b[1024 * 2];
    int ai = 6;
    while (done < total) {
        uint32_t at = ai + 1 < argc ? (uint32_t)(atof(argv[ai]) * rate) : total;
        while (done < total && done < at) {
            uint32_t n = total - done > 1024 ? 1024 : total - done; if (done + n > at) n = at - done;
            for (int i = 0; i < 64 && music_service(); i++) {}
            uint32_t got = music_read(b, n); if (got < n) memset(b + 2 * got, 0, (size_t)(n - got) * 4);
            fwrite(b, 4, n, o); done += n;
        }
        if (done >= total || ai + 1 >= argc) break;
        uint32_t v; int m = pos(argv[ai + 1], &v);
        uint32_t before = music_now_ms();
        atomic_store(&seeked, 0); t0 = now_s();
        int r = music_seek(v, m);
        if (!r) spin(&seeked);
        fprintf(stderr, "seek rc=%d seek_ms=%.1f before=%u after=%u total=%u state=%d\n", r, (now_s() - t0) * 1000, before, music_now_ms(), music_total_ms(), music_state());
        ai += 2;
    }
    fprintf(stderr, "end now_ms=%u state=%d ended=%u starves=%u\n", music_now_ms(), music_state(), music_ended(), music_starves());
    fclose(o);
    return 0;
}
