/* say.h - 1.4 SAY (CAPS2 2000): text to speech through the mixer. GPL-2.0-or-later.
 * The words are made by a separate speech program (never linked in): flite (default; CMU licence,
 * BSD-like), or espeak-ng / espeak (GPL-3.0-or-later), or macOS "say" on a Mac. The program writes a
 * WAV file; it is played as sound effect SAY_SFX (255) on an automatic voice, so VOL 6 / BUSPAN 6 /
 * WAIT SFX [255] / STOP SFX apply. Sentences are spoken one after another (at most SAY_QUEUE waiting).
 * Environment: AVB_TTS = flite | espeak-ng | espeak | say | off (default: the first one found),
 * AVB_TTS_VOICE = the program's voice name (flite -voice, espeak -v, say -v). */
#ifndef SAY_H
#define SAY_H
#include <stdint.h>
#define SAY_SFX     255
#define SAY_QUEUE   4
#define SAY_TEXT_MAX 200
#define SAY_MAX_SEC 30
int         say_init(uint32_t rate);     /* 1 if a speech program was found (CAPS2 2000) */
int         say_available(void);
const char *say_engine(void);            /* "flite", ... or "none" */
void        say_text(const uint8_t *t, unsigned n, uint8_t vol);   /* queue (any thread) */
#endif
