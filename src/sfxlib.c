/* sfxlib.c - named sound-effect library (see sfxlib.h). GPL-2.0-or-later. */
#include "sfxlib.h"
#include "mixer.h"
#include "wav.h"
#include "plat.h"
#include "store.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { char name[SFXLIB_NAME_MAX + 1]; unsigned slot; int from_game; } ent_t;

static uint32_t rate;
static char base_sfx[512], shared_dir[512], shared_dir_override[512], cur_game[SFXLIB_NAME_MAX + 1];
static ent_t shared[SFXLIB_MAX], effective[SFXLIB_MAX];
static unsigned nshared, neff;
static unsigned game_slots[SFXLIB_MAX], ngame_slots;
static uint8_t used[MIX_MAX_SFX];
static unsigned bank_bytes;
static int inited;

static int norm_name(const uint8_t *s, unsigned n, char out[SFXLIB_NAME_MAX + 1])
{
    if (n < 1 || n > SFXLIB_NAME_MAX) return 0;
    for (unsigned i = 0; i < n; i++) {
        char c = (char)s[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        out[i] = c;
    }
    out[n] = 0;
    return 1;
}

static int is_wav(const char *n, unsigned *stem)
{
    unsigned L = (unsigned)strlen(n);
    if (L < 5) return 0;
    const char *e = n + L - 4;
    if (!((e[0] == '.' ) && (e[1] == 'w' || e[1] == 'W') && (e[2] == 'a' || e[2] == 'A') && (e[3] == 'v' || e[3] == 'V')))
        return 0;
    *stem = L - 4;
    return 1;
}

/* stem[0..len): NAME or NNN-NAME. *prefer = suggested slot or -1. returns 1 if a valid library name. */
static int parse_stem(const char *stem, unsigned len, char name[SFXLIB_NAME_MAX + 1], int *prefer)
{
    *prefer = -1;
    if (len == 3 && stem[0] >= '0' && stem[0] <= '9' && stem[1] >= '0' && stem[1] <= '9' && stem[2] >= '0' && stem[2] <= '9')
        return 0;                                                          /* numbered NNN.wav: not a library name */
    if (len >= 5 && stem[0] >= '0' && stem[0] <= '9' && stem[1] >= '0' && stem[1] <= '9' && stem[2] >= '0' && stem[2] <= '9' && stem[3] == '-') {
        unsigned v = (unsigned)(stem[0] - '0') * 100 + (unsigned)(stem[1] - '0') * 10 + (unsigned)(stem[2] - '0');
        if (v <= 254) *prefer = (int)v;
        return norm_name((const uint8_t *)stem + 4, len - 4, name);
    }
    return norm_name((const uint8_t *)stem, len, name);
}

static int take_slot(int prefer)
{
    if (prefer >= 0 && prefer <= (int)SFXLIB_SLOT_HI && prefer != 255 && !used[prefer] && !mixer_sfx_loaded((unsigned)prefer))
        return prefer;
    for (unsigned i = SFXLIB_SLOT_LO; i <= SFXLIB_SLOT_HI; i++)
        if (!used[i] && !mixer_sfx_loaded(i)) return (int)i;
    for (unsigned i = 0; i < 255; i++)
        if (!used[i] && !mixer_sfx_loaded(i)) return (int)i;
    return -1;
}

static unsigned count_free(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 255; i++) if (!used[i] && !mixer_sfx_loaded(i)) n++;
    return n;
}

static int cmp_ent(const void *a, const void *b)
{
    return strcmp(((const ent_t *)a)->name, ((const ent_t *)b)->name);
}

static void sort_eff(void) { if (neff) qsort(effective, neff, sizeof effective[0], cmp_ent); }

static int find_eff(const char *name)
{
    for (unsigned i = 0; i < neff; i++) if (!strcmp(effective[i].name, name)) return (int)i;
    return -1;
}

static int find_shared(const char *name)
{
    for (unsigned i = 0; i < nshared; i++) if (!strcmp(shared[i].name, name)) return (int)i;
    return -1;
}

/* Load path into slot and record it. from_game: 0 shared, 1 game (overrides an existing name). 0 ok, -1 skip. */
static int load_file(const char *path, const char *name, int prefer, int from_game)
{
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode)) return -1;
    if (st.st_size <= 0 || (uint64_t)st.st_size > SFXLIB_MAX_BYTES) { plat_log("sfxlib: %s too big, skipped", path); return -1; }
    if (from_game) {
        if (neff >= SFXLIB_MAX && find_eff(name) < 0) { plat_log("sfxlib: game bank full, skipped %s", name); return -1; }
    } else if (nshared >= SFXLIB_MAX || find_shared(name) >= 0) return -1;
    if (!from_game && bank_bytes + (unsigned)st.st_size > SFXLIB_MAX_BYTES) { plat_log("sfxlib: shared bank memory cap, skipped %s", name); return -1; }
    int slot = take_slot(prefer);
    if (slot < 0) { plat_log("sfxlib: no free slot for %s", name); return -1; }
    uint32_t fr = 0;
    int16_t *d = wav_load_resampled(path, rate, &fr);
    if (!d || !fr) { free(d); plat_log("sfxlib: %s: unsupported/bad wav", path); return -1; }
    if (fr > rate * SFXLIB_MAX_SEC) fr = rate * SFXLIB_MAX_SEC;
    unsigned bytes = fr * 4;                                           /* s16 stereo */
    if (from_game && bank_bytes + bytes > SFXLIB_MAX_BYTES) { free(d); plat_log("sfxlib: game bank memory cap, skipped %s", name); return -1; }
    mixer_set_sfx((unsigned)slot, d, fr);
    used[slot] = 1;
    bank_bytes += bytes;
    if (from_game) {
        game_slots[ngame_slots++] = (unsigned)slot;
        int k = find_eff(name);
        if (k >= 0) { effective[k].slot = (unsigned)slot; effective[k].from_game = 1; }
        else if (neff < SFXLIB_MAX) {
            memcpy(effective[neff].name, name, SFXLIB_NAME_MAX + 1);
            effective[neff].slot = (unsigned)slot; effective[neff].from_game = 1; neff++;
        }
    } else {
        memcpy(shared[nshared].name, name, SFXLIB_NAME_MAX + 1);
        shared[nshared].slot = (unsigned)slot; shared[nshared].from_game = 0; nshared++;
    }
    return 0;
}

static void scan_dir(const char *dir, int from_game)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        unsigned stem = 0;
        if (!is_wav(e->d_name, &stem)) continue;
        char name[SFXLIB_NAME_MAX + 1]; int prefer = -1;
        if (!parse_stem(e->d_name, stem, name, &prefer)) continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        load_file(path, name, prefer, from_game);
    }
    closedir(d);
}

static void pick_shared_dir(const char *base)
{
    if (shared_dir_override[0]) { snprintf(shared_dir, sizeof shared_dir, "%s", shared_dir_override); return; }
    const char *e = getenv("AVB_SFX_DIR");
    if (e && *e) { snprintf(shared_dir, sizeof shared_dir, "%s", e); return; }
    if (!access("/sbdata/sfx", R_OK | X_OK)) { snprintf(shared_dir, sizeof shared_dir, "/sbdata/sfx"); return; }
    snprintf(shared_dir, sizeof shared_dir, "%s/sfx", base ? base : ".");
}

static void rebuild_effective_from_shared(void)
{
    neff = nshared;
    memcpy(effective, shared, nshared * sizeof shared[0]);
    sort_eff();
}

static void free_game_slots(void)
{
    for (unsigned i = 0; i < ngame_slots; i++) {
        unsigned s = game_slots[i];
        mixer_set_sfx(s, NULL, 0);
        used[s] = 0;
    }
    ngame_slots = 0;
    cur_game[0] = 0;
}

void sfxlib_set_shared_dir(const char *dir)
{
    shared_dir_override[0] = 0;
    if (dir && *dir) snprintf(shared_dir_override, sizeof shared_dir_override, "%s", dir);
}

void sfxlib_init(uint32_t r, const char *base)
{
    rate = r ? r : 44100;
    memset(used, 0, sizeof used);
    used[255] = 1;                                                     /* SAY */
    for (unsigned i = 0; i < 255; i++) if (mixer_sfx_loaded(i)) used[i] = 1;
    nshared = neff = ngame_slots = 0; bank_bytes = 0; cur_game[0] = 0;
    snprintf(base_sfx, sizeof base_sfx, "%s/sfx", base ? base : ".");
    pick_shared_dir(base);
    scan_dir(shared_dir, 0);
    if (strcmp(base_sfx, shared_dir)) scan_dir(base_sfx, 0);           /* extra named files in BASE/sfx */
    rebuild_effective_from_shared();
    inited = 1;
    plat_log("sfxlib: %u named sound%s from %s (slots 200-254 preferred, 255 reserved)",
             nshared, nshared == 1 ? "" : "s", shared_dir);
}

void sfxlib_set_game(const char *game)
{
    if (!inited) return;
    unsigned prev_bytes = 0;
    /* keep shared byte count: free game samples first, then reload */
    free_game_slots();
    rebuild_effective_from_shared();
    /* bank_bytes currently includes freed game PCM that is gone; recount from shared only by
     * not decrementing precisely — reset to a high watermark of shared by scanning again is
     * hard without sizes. Cap only applies to the load being added: start game bytes at 0
     * and keep shared_bytes separately. For simplicity, allow a fresh SFXLIB_MAX_BYTES for the game. */
    unsigned saved = bank_bytes; bank_bytes = 0; (void)prev_bytes; (void)saved;
    if (!game || !*game) { bank_bytes = saved; sort_eff(); plat_log("sfxlib: shared library only (%u names)", neff); return; }
    char g[SFXLIB_NAME_MAX + 1];
    if (!norm_name((const uint8_t *)game, (unsigned)strlen(game), g)) { bank_bytes = saved; return; }
    snprintf(cur_game, sizeof cur_game, "%s", g);
    char dir[768];
    snprintf(dir, sizeof dir, "%s/%s/sfx", store_games_dir(), g);
    scan_dir(dir, 1);
    bank_bytes = saved;                                                /* cap for a later game starts fresh in this function */
    sort_eff();
    unsigned gn = 0; for (unsigned i = 0; i < neff; i++) if (effective[i].from_game) gn++;
    plat_log("sfxlib: game %s, %u name%s (%u from the game folder) from %s", g, neff, neff == 1 ? "" : "s", gn, dir);
}

const char *sfxlib_game(void) { return cur_game; }

int sfxlib_lookup(const uint8_t *name, unsigned nlen)
{
    char n[SFXLIB_NAME_MAX + 1];
    if (!norm_name(name, nlen, n)) return -1;
    int k = find_eff(n);
    return k >= 0 ? (int)effective[k].slot : -1;
}

void sfxlib_info(unsigned *names, unsigned *free_slots, unsigned *game_names)
{
    unsigned gn = 0;
    for (unsigned i = 0; i < neff; i++) if (effective[i].from_game) gn++;
    if (names) *names = neff;
    if (free_slots) *free_slots = count_free();
    if (game_names) *game_names = gn;
}

int sfxlib_entry(unsigned i, char name[SFXLIB_NAME_MAX + 1], unsigned *slot, int *from_game)
{
    if (name) name[0] = 0;
    if (slot) *slot = 0;
    if (from_game) *from_game = 0;
    if (i < 1 || i > neff) return SFXLIB_NOTFOUND;
    ent_t *e = &effective[i - 1];
    if (name) memcpy(name, e->name, SFXLIB_NAME_MAX + 1);
    if (slot) *slot = e->slot;
    if (from_game) *from_game = e->from_game;
    return SFXLIB_OK;
}

unsigned sfxlib_count(void) { return neff; }
