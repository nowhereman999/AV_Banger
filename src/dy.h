/* dy.h - AV_Banger 1.3: CoCoMp3 compatibility = DY-SV5W MP3 module emulation (GPL-2.0-or-later).
 *
 * The CoCoMp3 board is a DY-SV5W module on the CoCo serial port at 9600 8N1. Programs send
 *   AA CMD LEN DATA SM      SM = (sum of all previous bytes) & FF, 16-bit values high byte first
 * and queries are answered the same way. This file is the module: the "microSD card" is a
 * directory (default BASE/mp3) whose MP3/WAV/OGG files are numbered in sorted order, folders and
 * path play mirror the card layout, and playback goes through the music stream (bus 1).
 * Framing and detection on the serial link are in avbmode.c; this file only sees whole frames.
 * Also decodes legacy DFPlayer Mini frames (7E FF 06 CMD FB HH LL CSH CSL EF) onto the same actions.
 * Implemented from the DY-SV5W datasheet and the documented CoCoMp3 command list; no CoCoMp3
 * library code is used. Portable C (stdio + POSIX dirent), no globals. */
#ifndef DY_H
#define DY_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define DY_MAX_FILES   4096
#define DY_MAX_FOLDERS 512
#define DY_MAX_DEPTH   4
#define DY_VOL_DEFAULT 30          /* CoCoMp3 library: "max 30, which it defaults at startup" (datasheet: 20) */
#define DY_MODE_DEFAULT 2          /* datasheet: single stop at power-on */

typedef struct {
    void     (*play)(void *ctx, const char *path, unsigned tag, int loop, uint32_t start_ms);
    void     (*stop)(void *ctx);
    void     (*pause)(void *ctx);
    void     (*resume)(void *ctx);
    int      (*state)(void *ctx);           /* 0 stopped, 1 playing, 2 paused */
    uint32_t (*pos_ms)(void *ctx);
    uint32_t (*ended)(void *ctx);           /* counts tracks that finished by themselves */
    void     (*volume)(void *ctx, unsigned v255);
    void     (*reply)(void *ctx, const uint8_t *b, unsigned n);
    void     (*log)(void *ctx, const char *msg);
    int      (*track_path)(void *ctx, unsigned t, char *out, unsigned outsz);  /* fallback numbered tracks; may be NULL */
    unsigned (*tag)(void *ctx);             /* tag of what the stream plays now (music_track); may be NULL */
} dy_backend_t;

typedef struct dy_lib dy_lib_t;   /* a scanned card (built without locks, swapped in with dy_set_lib) */
typedef struct dy dy_t;

/* card: root dir with MP3/WAV/OGG files and folders (depth <= 4), numbered in this order:
 * files in a folder by name (case-insensitive), then each sub-folder by name, depth first.
 * If root has no audio files, the numbered tracks NNN.mp3/.wav/.ogg of the music stream
 * (be->track_path) are the card, so track N = music/NNN.* exactly like protocol 0.5. */
dy_lib_t *dy_scan(const char *root, const dy_backend_t *be, void *ctx);
void      dy_lib_free(dy_lib_t *l);

dy_t *dy_new(const dy_backend_t *be, void *ctx);
void  dy_free(dy_t *d);
void  dy_set_lib(dy_t *d, dy_lib_t *l);        /* takes ownership, frees the old one */
void  dy_reset(dy_t *d);                       /* power-on state (volume 30, single stop, EQ normal) */
void  dy_frame(dy_t *d, const uint8_t *f, unsigned n);     /* checked AA frame */
void  dy_dfplayer(dy_t *d, const uint8_t *f, unsigned n);  /* checked DFPlayer frame */
void  dy_tick(dy_t *d);                        /* call every few ms: track ends -> cycle mode, interlude */

/* introspection (tests, logs) */
unsigned    dy_count(const dy_t *d);
unsigned    dy_folders(const dy_t *d);
int         dy_current(const dy_t *d);         /* 1-based, 0 = none */
const char *dy_file(const dy_t *d, unsigned track);   /* relative path of track (1-based) or NULL */
int         dy_resolve(const dy_t *d, const char *path);  /* DY path (with * for .) -> track, 0 = none */
int         dy_mode(const dy_t *d);
int         dy_volume(const dy_t *d);
int         dy_eq(const dy_t *d);
int         dy_interlude(const dy_t *d);
int         dy_online(const dy_t *d);
#ifdef __cplusplus
}
#endif
#endif
