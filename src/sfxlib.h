/* sfxlib.h - named sound-effect library (CAPS3 0010, frame 2B). GPL-2.0-or-later.
 * The shared bank is loaded into RAM at start (AVB_SFX_DIR or /sbdata/sfx, plus named
 * files in BASE/sfx). After GAME 'NAME', GAMES/NAME/sfx is loaded into RAM; those names
 * override the shared bank for this game only. Play-by-name uses only the in-memory
 * table: no disk I/O at play time. Numbered NNN.wav slots and SAY (255) are never overwritten.
 */
#ifndef SFXLIB_H
#define SFXLIB_H
#include <stdint.h>
#define SFXLIB_NAME_MAX  8
#define SFXLIB_MAX       64
#define SFXLIB_SLOT_LO   200
#define SFXLIB_SLOT_HI   254
#define SFXLIB_MAX_SEC   5
#define SFXLIB_MAX_BYTES (2u * 1024u * 1024u)
enum { SFXLIB_OK = 0, SFXLIB_BADNAME = 1, SFXLIB_NOTFOUND = 5 };
void        sfxlib_init(uint32_t rate, const char *base); /* after load_sfx(); base is -B */
void        sfxlib_set_shared_dir(const char *dir);       /* tests; NULL = default; call before init */
void        sfxlib_set_game(const char *game);            /* "" / NULL = shared only; loads the game bank into RAM */
const char *sfxlib_game(void);                            /* "" = none */
int         sfxlib_lookup(const uint8_t *name, unsigned nlen); /* slot 0-254, or -1; no disk I/O */
void        sfxlib_info(unsigned *names, unsigned *free_slots, unsigned *game_names);
/* entry i (1-based, alphabetical). name is 0-terminated upper case.
 * *slot = mixer index; *from_game = 1 if this name is from the current game folder. */
int         sfxlib_entry(unsigned i, char name[SFXLIB_NAME_MAX + 1], unsigned *slot, int *from_game);
unsigned    sfxlib_count(void);
#endif
