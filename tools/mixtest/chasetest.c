/* chasetest.c - offline harness for 1.4 song seeking (src/vlc_song_engine.c chase + seek, no ALSA, silent).
 *   chasetest FILE FRAME                      print the schedule length and the chase at FRAME
 *   chasetest FILE FRAME BANK SECS [PRE]      render PRE s from the start, seek to FRAME, render SECS s;
 *                                             prints peaks, the voice count over time and at the end
 * GPL-2.0-or-later. */
#include "../../src/vlc_song_engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: chasetest FILE FRAME [BANK SECS [PRE]]\n"); return 2; }
    midi_schedule_t s = {0}; char err[256];
    if (midi_schedule_load(argv[1], &s, err, sizeof err)) { fprintf(stderr, "load: %s\n", err); return 1; }
    uint64_t fr = strtoull(argv[2], NULL, 10);
    vlc_song_chase_t *c = vlc_song_chase_new(&s, fr);
    if (!c) { fprintf(stderr, "chase failed\n"); return 1; }
    printf("total=%llu events=%u notes=%u\n", (unsigned long long)s.total_frames, vlc_song_chase_events(c), vlc_song_chase_notes(c));
    if (argc < 5) {
        unsigned n; const uint8_t *l = vlc_song_chase_list(c, &n);
        for (unsigned i = 0; i < n; i++) printf("%02X %02X %02X\n", l[3 * i], l[3 * i + 1], l[3 * i + 2]);
        vlc_song_chase_free(c); midi_schedule_free(&s); return 0;
    }
    vlc_song_engine_t *e = vlc_song_engine_new(&s, argv[3], 44100, err, sizeof err);
    if (!e) { fprintf(stderr, "engine: %s\n", err); return 1; }
    static float b[2 * 441];
    double pre = argc > 5 ? atof(argv[5]) : 0, secs = atof(argv[4]);
    for (int k = 0; k < (int)(pre * 100); k++) vlc_song_engine_read(e, b, 441, 100);
    printf("pre_voices=%u\n", vlc_song_engine_voices(e));
    vlc_song_engine_seek(e, c);
    printf("source_frame=%llu\n", (unsigned long long)vlc_song_engine_source_frame(e));
    float pk = 0, pk300 = 0;
    for (int k = 0; k < (int)(secs * 100); k++) {
        size_t got = vlc_song_engine_read(e, b, 441, 100);
        float p = 0; for (size_t i = 0; i < 2 * got; i++) if (fabsf(b[i]) > p) p = fabsf(b[i]);
        if (p > pk) pk = p;
        if (k < 30 && p > pk300) pk300 = p;
        if (k % 25 == 0) printf("t=%.2f voices=%u peak=%.4f\n", k / 100.0, vlc_song_engine_voices(e), p);
        if (!got) break;
    }
    printf("peak300=%.4f peak=%.4f end_voices=%u ended=%d failed=%d frame=%llu\n", pk300, pk, vlc_song_engine_voices(e),
           vlc_song_engine_ended(e), vlc_song_engine_failed(e), (unsigned long long)vlc_song_engine_source_frame(e));
    vlc_song_engine_delete(e); vlc_song_chase_free(c); midi_schedule_free(&s);
    return 0;
}
