/* store.h - 1.4 SAVE / LOAD (CAPS2 1000), per-game folders and high-score tables (CAPS3 0001),
 * file cabinet DIR / KILL / text / 4 KB blobs (CAPS3 0004).
 * GPL-2.0-or-later.
 * A name is 1-8 letters or digits (a-z is taken as A-Z); it is stored as DIR/NAME.SAV. A blob holds
 * 0-4096 bytes; a folder holds at most 64 names. Writes go to a temp file, are flushed, and are then
 * renamed over (and the folder is fsynced).
 *
 * DIR is the current game's folder: GAMES/GAME (GAMES = AVB_GAMES_DIR, else /sbdata/games) after
 * GAME 'NAME' (frame 1C); with no game set it is the default folder (AVB_SAVE_DIR, else /sbdata/save),
 * exactly as before. A game name follows the same rule as a save name, so it can never leave GAMES.
 * Folders are made on the first write; at most 256 game folders.
 *
 * High scores: DIR/HISCORE.TXT, the top 10 of the current game, best first, one "score name" line each
 * (score 0-99999999, name 1-10 printable characters). Equal scores keep the older entry first. */
#ifndef STORE_H
#define STORE_H
#include <stdint.h>
#define STORE_MAX_BYTES  4096
#define STORE_MAX_NAMES  64
#define STORE_NAME_MAX   8
#define STORE_GAMES_MAX  256
#define HS_MAX           10
#define HS_NAME_MAX      10
#define HS_SCORE_MAX     99999999u
enum { ST_OK = 0, ST_BADNAME = 1, ST_TOOBIG = 2, ST_FULL = 3, ST_IO = 4, ST_NOTFOUND = 5 };
void        store_set_dir(const char *dir);       /* default folder. NULL: AVB_SAVE_DIR or /sbdata/save */
void        store_set_games_dir(const char *dir); /* NULL: AVB_GAMES_DIR or /sbdata/games */
const char *store_default_dir(void);
const char *store_games_dir(void);
const char *store_dir(void);                      /* the folder in use now (game folder or default) */
/* GAME: nlen 0 = back to the default folder. ST_BADNAME leaves the current game as it was. */
int         store_set_game(const uint8_t *name, unsigned nlen);
const char *store_game(void);                     /* "" = none */
/* names saved in the current folder, names still free, high-score entries */
void        store_info(unsigned *names, unsigned *free_names, unsigned *hiscores);
/* name: nlen bytes (not 0-terminated). SAVE: off 0 = the blob becomes exactly d[0..n) (n 0 deletes it);
 * off > 0 = bytes off..off+n-1 are replaced, the rest kept (a gap is zeros). *size = blob size after,
 * *free_names = names still free. Returns ST_*. */
int store_save(const uint8_t *name, unsigned nlen, unsigned off, const uint8_t *d, unsigned n,
               unsigned *size, unsigned *free_names);
/* buf: STORE_MAX_BYTES. Returns ST_*; *size = 0 unless ST_OK. */
int store_load(const uint8_t *name, unsigned nlen, uint8_t *buf, unsigned *size);
/* DIR entry i (1-based, A-Z then 0-9 by name). name is STORE_NAME_MAX+1, 0-terminated, upper case.
 * *size = bytes in the blob. ST_NOTFOUND = no such entry (name cleared, *size 0). Symlinks skipped. */
int store_dir_entry(unsigned i, char name[STORE_NAME_MAX + 1], unsigned *size);

typedef struct { uint32_t score; char name[HS_NAME_MAX + 1]; } hs_entry;
/* add a score: name nlen bytes, printable ASCII (spaces at either end are dropped). *rank = place 1-10
 * it took, 0 = not good enough; *count = entries after. ST_BADNAME, ST_TOOBIG (score), ST_IO. */
int hs_add(const uint8_t *name, unsigned nlen, uint32_t score, unsigned *rank, unsigned *count);
/* entry i (1-10). ST_NOTFOUND = no such entry (e zeroed). *count = entries. */
int hs_get(unsigned i, hs_entry *e, unsigned *count);
int hs_clear(void);
#endif
