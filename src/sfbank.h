/* sfbank.h - song/live-MIDI sound banks (SF2 / SF3 / DLS): one shared copy per bank, and a run-time
 * choice of bank (BASIC SOUNDFONT n / 'NAME', frame 32, CAPS3 0200).
 *
 * Shared copies: one bank per execution domain. Live MIDI (and its reset spare)
 * share domain 1; scheduled song engines and their loop spare share domain 0.
 * FluidSynth sample refcounts are plain integers, so each domain serializes
 * engine calls with its own mutex. The song worker NEVER owns a live-MIDI lock.
 * This uses up to two copies of sample data, not one per engine, and trades that
 * memory for independent execution of the audio and scheduled-MIDI threads.
 *
 * Bank list. soundfonts/banks.txt next to the start-up bank (-G, default
 * soundfonts/AppleGS-vlc-compat.dls) lists the banks, one per line:
 *     FILE GAIN NAME
 * e.g. "FluidR3_GM.sf2 0.81 FLUIDR3". GAIN is FluidSynth's synth.gain for that bank (0.81 is the
 * calibrated default; tools/calibrate_bank.py measures a level-matched gain with headroom for any
 * bank, docs/SOUNDFONTS.md). The engine's peak guard (vlc_song_engine.c) holds every bank at -2 dBTP.
 * NAME is 1-8 letters/digits. Bank numbers are the line order, 1-16. Bank 0 is the start-up bank.
 * SOUNDFONT n is not saved: a restart goes back to the start-up bank. The start-up bank is the -G bank
 * unless soundfonts/default.txt names another (SOUNDFONT DEFAULT n writes it); a missing -G bank falls
 * back to the first bank in banks.txt that is there (see sfbank_startup). */
#ifndef SFBANK_H
#define SFBANK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define SFBANK_GAIN_DEFAULT 0.81
#define SFBANK_MAX     16
#define SFBANK_NAME_MAX 8

/* ---- shared copies (used by vlc_song_engine.c) ---- */
typedef struct sfbank_ref sfbank_ref_t;
/* Load PATH (or take another reference to an already loaded copy). Blocks while it loads.
 * NULL on failure (err gets the reason). Worker threads only. */
sfbank_ref_t *sfbank_acquire(const char *path, char *err, unsigned cap);
void          sfbank_release(sfbank_ref_t *b);          /* the last release frees the bank */
void         *sfbank_sfont(sfbank_ref_t *b);            /* fluid_sfont_t * */
double        sfbank_gain(sfbank_ref_t *b);
unsigned      sfbank_users(const char *path);           /* references to PATH right now (0 = not loaded) */
unsigned      sfbank_loaded(void);                      /* how many banks are in memory */
sfbank_ref_t *sfbank_acquire_live(const char *path, char *err, unsigned cap);
void          sfbank_lock(sfbank_ref_t *b);                        /* see above */
void          sfbank_unlock(sfbank_ref_t *b);
/* GAIN for a bank file: from banks.txt in the same folder, else SFBANK_GAIN_DEFAULT */
double        sfbank_gain_for(const char *path);

/* ---- run-time choice (frame 32) ---- */
enum { SFB_READY = 0, SFB_LOADING = 1, SFB_FAILED = 2 };
/* select status: */
enum { SFB_OK = 0, SFB_NONAME = 1, SFB_NOENTRY = 5, SFB_MISSING = 6, SFB_BUSY = 7 };
/* default_path: the start-up bank (-G, or -F when -G ''). Starts the switch worker. */
void sfbank_init(const char *default_path);
void sfbank_shutdown(void);
/* n 0 = start-up bank, 1-16 = banks.txt line. Starts the switch in the background (seconds for a big
 * bank): songs stop, live MIDI is silent until the new bank is in. Returns SFB_* status. */
int  sfbank_select(unsigned n);
int  sfbank_select_name(const char *name, unsigned len);   /* NAME from banks.txt or the file name */
typedef struct {
    unsigned number;          /* 0 = start-up bank not listed in banks.txt */
    int      state;           /* SFB_READY / SFB_LOADING / SFB_FAILED (the previous bank is back) */
    unsigned count;           /* banks in banks.txt */
    char     name[SFBANK_NAME_MAX + 1];
    unsigned size_mb;         /* file size, MB rounded up */
    unsigned gain_pct;        /* gain x 100 */
    unsigned switches;        /* finished switches since start */
    unsigned default_number;  /* banks.txt line default.txt names (0 = none: the -G bank) */
} sfbank_status_t;
void sfbank_get_status(sfbank_status_t *st);
/* entry i (1-16) of banks.txt: 0 ok, SFB_NOENTRY. present = the file is there. */
int  sfbank_entry(unsigned i, char name[SFBANK_NAME_MAX + 1], int *present, unsigned *size_mb,
                  unsigned *gain_pct, int *current);
/* SOUNDFONT DEFAULT n: write DIR/default.txt (n 1-16: that bank's NAME; 0: remove it) for the next
 * start. Status SFB_OK / SFB_NOENTRY / SFB_MISSING (the file is not there, or default.txt not writable). */
int  sfbank_set_default(unsigned n);
/* The start-up bank for a -G path G (main_linux.c, before the engines load):
 *   1. DIR/default.txt (DIR = G's folder) names a bank that is there (a banks.txt NAME or a file in DIR);
 *   2. else G itself if it is there;
 *   3. else the first bank in DIR/banks.txt that is there (a shipped image without the Apple bank);
 *   4. else NULL: the caller uses the -F bank (FluidR3_GM).
 * Returns OUT (or G when G is ''). Logs why when it is not G. */
const char *sfbank_startup(const char *g, char *out, unsigned cap);
/* tests: wait until no switch is pending (ms), 0 = idle */
int  sfbank_wait_idle(unsigned ms);

#ifdef __cplusplus
}
#endif
#endif
