/* pc98glue.h - C wrapper around 98fmplayer's fmdriver (PMD/FMP) + libopna, whose
 * headers are C99-only (C11 atomics, enum forward declarations) and cannot be
 * included from C++. One handle = one song instance; no globals. */
#ifndef PC98GLUE_H
#define PC98GLUE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct pc98song pc98song;
/* returns 0 and sets *err (static string) on failure. No ROM is used: OPNA rhythm is silent */
pc98song *pc98_open(const char *path, unsigned out_rate, const char **err);
int  pc98_valid_pmd(const uint8_t *h, int n);   /* cheap MC.EXE header check (for ".m") */
void pc98_restart(pc98song *s);
/* render n interleaved stereo frames at out_rate */
void pc98_render(pc98song *s, int16_t *out, unsigned n);
unsigned pc98_loop_count(const pc98song *s);    /* increments each time the song passes its end */
int  pc98_playing(const pc98song *s);
const char *pc98_title(pc98song *s);            /* raw CP932 title / first comment, may be "" */
void pc98_close(pc98song *s);
#ifdef __cplusplus
}
#endif
#endif
