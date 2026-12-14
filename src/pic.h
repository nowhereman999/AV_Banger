/* pic.h - named GET/PUT pictures (CAPS3 0100, frame 31). GPL-2.0-or-later.
 * Shared path helpers used by the daemon (IMAGES / KILPIC / GET reply) and
 * the renderer (load / save). Pictures live as NAME.PNG in AVB_PIC_DIR
 * (default /sbdata/pic) or, after GAME 'NAME', in GAMES/NAME/pic
 * (GAMES = AVB_GAMES_DIR, default /sbdata/games). A game file of the same
 * name hides the shared one. Names are 1-8 letters or digits. At most
 * PIC_MAX pictures in the catalog for a new GET. */
#ifndef AVB_PIC_H
#define AVB_PIC_H
#include <stdint.h>
#define PIC_NAME_MAX 8
#define PIC_MAX      32
enum {
    PIC_OK = 0,
    PIC_BADNAME = 1,
    PIC_BADRECT = 2,
    PIC_FULL = 3,
    PIC_IO = 4,
    PIC_NOTFOUND = 5
};
int         pic_valid_name(const uint8_t *n, unsigned nlen);
void        pic_upper_name(char out[PIC_NAME_MAX + 1], const uint8_t *n, unsigned nlen);
void        pic_set_dirs(const char *pic_dir, const char *games_dir); /* NULL = env / default */
void        pic_set_game(const char *game);          /* NULL / "" = shared only */
const char *pic_game(void);                          /* "" = none */
const char *pic_shared_dir(void);
/* Game picture folder, or "" if no game. buf is filled when a game is set. */
const char *pic_game_dir(char buf[512]);
int         pic_ensure_dir(const char *dir);
int         pic_count(void);                         /* effective names (game wins) */
int         pic_free_slots(void);                    /* PIC_MAX - count, min 0 */
/* 1-based alphabetical entry. 0 = no such i. w/h from the PNG header, or 0. */
int         pic_entry(unsigned i, char name[PIC_NAME_MAX + 1], int *from_game, int *w, int *h);
/* Existing file: game then shared. 1 = found (path filled). */
int         pic_find(const char *name, char path[512], int *from_game);
/* Where a new GET should write (game folder if a game is set, else shared). */
int         pic_write_path(const char *name, char path[512]);
/* Delete the effective file (game copy if present, else shared). PIC_OK or PIC_NOTFOUND / PIC_BADNAME. */
int         pic_kill(const char *name);
#endif
