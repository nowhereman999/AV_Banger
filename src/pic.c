/* pic.c - named GET/PUT picture paths. SPDX-License-Identifier: GPL-2.0-or-later */
#include "pic.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char shared[256], games[256], cur_game[PIC_NAME_MAX + 1];

static int is_alnum(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static int join_path(char path[512], const char *dir, const char *a, const char *b)
{
    size_t nd = strlen(dir), na = a ? strlen(a) : 0, nb = b ? strlen(b) : 0;
    size_t need = nd + (na ? 1 + na : 0) + (nb ? 1 + nb : 0) + 1;
    if (need > 512) return 0;
    char *p = path;
    memcpy(p, dir, nd); p += nd;
    if (na) { *p++ = '/'; memcpy(p, a, na); p += na; }
    if (nb) { *p++ = '/'; memcpy(p, b, nb); p += nb; }
    *p = 0;
    return 1;
}

int pic_valid_name(const uint8_t *n, unsigned nlen)
{
    if (!n || nlen < 1 || nlen > PIC_NAME_MAX) return 0;
    for (unsigned i = 0; i < nlen; i++) {
        char c = (char)n[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!is_alnum(c)) return 0;
    }
    return 1;
}

void pic_upper_name(char out[PIC_NAME_MAX + 1], const uint8_t *n, unsigned nlen)
{
    unsigned i;
    if (nlen > PIC_NAME_MAX) nlen = PIC_NAME_MAX;
    for (i = 0; i < nlen; i++) {
        char c = (char)n[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        out[i] = c;
    }
    out[i] = 0;
}

void pic_set_dirs(const char *pic_dir, const char *games_dir)
{
    const char *p = pic_dir, *g = games_dir;
    if (p && *p) snprintf(shared, sizeof shared, "%s", p);
    else if (!shared[0]) {
        p = getenv("AVB_PIC_DIR"); if (!p || !*p) p = "/sbdata/pic";
        snprintf(shared, sizeof shared, "%s", p);
    }
    if (g && *g) snprintf(games, sizeof games, "%s", g);
    else if (!games[0]) {
        g = getenv("AVB_GAMES_DIR"); if (!g || !*g) g = "/sbdata/games";
        snprintf(games, sizeof games, "%s", g);
    }
}

void pic_set_game(const char *game)
{
    cur_game[0] = 0;
    if (!game || !*game) return;
    unsigned n = (unsigned)strlen(game);
    if (!pic_valid_name((const uint8_t *)game, n)) return;
    pic_upper_name(cur_game, (const uint8_t *)game, n);
}

const char *pic_game(void) { return cur_game; }
const char *pic_shared_dir(void)
{
    if (!shared[0]) pic_set_dirs(NULL, NULL);
    return shared;
}

const char *pic_game_dir(char buf[512])
{
    if (!shared[0]) pic_set_dirs(NULL, NULL);
    if (!cur_game[0]) { buf[0] = 0; return buf; }
    if (!join_path(buf, games, cur_game, "pic")) { buf[0] = 0; return buf; }
    return buf;
}

int pic_ensure_dir(const char *dir)
{
    if (!dir || !*dir) return -1;
    /* mkdir parents: a/b/c from a, a/b, a/b/c */
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", dir);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) && access(tmp, W_OK) != 0) return -1;
    return 0;
}

static int png_size(const char *path, int *w, int *h)
{
    unsigned char b[24];
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(b, 1, 24, f);
    fclose(f);
    static const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    if (n < 24 || memcmp(b, sig, 8) || memcmp(b + 12, "IHDR", 4)) return 0;
    *w = (int)((unsigned)b[16] << 24 | (unsigned)b[17] << 16 | (unsigned)b[18] << 8 | b[19]);
    *h = (int)((unsigned)b[20] << 24 | (unsigned)b[21] << 16 | (unsigned)b[22] << 8 | b[23]);
    if (*w < 1 || *h < 1 || *w > 4096 || *h > 4096) return 0;
    return 1;
}

static int name_from_dent(const char *fn, char out[PIC_NAME_MAX + 1])
{
    size_t L = strlen(fn);
    if (L < 5 || L > (size_t)PIC_NAME_MAX + 4) return 0;
    if (fn[L - 4] != '.' || (fn[L - 3] != 'P' && fn[L - 3] != 'p')
        || (fn[L - 2] != 'N' && fn[L - 2] != 'n')
        || (fn[L - 1] != 'G' && fn[L - 1] != 'g')) return 0;
    unsigned n = (unsigned)(L - 4);
    if (!pic_valid_name((const uint8_t *)fn, n)) return 0;
    pic_upper_name(out, (const uint8_t *)fn, n);
    return 1;
}

typedef struct { char name[PIC_NAME_MAX + 1]; int from_game, w, h; } pic_ent;

static int cmp_ent(const void *a, const void *b)
{
    return strcmp(((const pic_ent *)a)->name, ((const pic_ent *)b)->name);
}

static unsigned collect(pic_ent *list, unsigned max)
{
    char gdir[512], path[600], nm[PIC_NAME_MAX + 1];
    unsigned n = 0;
    if (!shared[0]) pic_set_dirs(NULL, NULL);
    const char *dirs[2];
    int gameish[2];
    unsigned nd = 0;
    dirs[nd] = shared; gameish[nd++] = 0;
    if (cur_game[0]) { pic_game_dir(gdir); dirs[nd] = gdir; gameish[nd++] = 1; }
    for (unsigned d = 0; d < nd; d++) {
        DIR *dp = opendir(dirs[d]);
        if (!dp) continue;
        for (struct dirent *e; (e = readdir(dp));) {
            if (!name_from_dent(e->d_name, nm)) continue;
            if (!join_path(path, dirs[d], e->d_name, NULL)) continue;
            int w = 0, h = 0; png_size(path, &w, &h);
            unsigned i;
            for (i = 0; i < n; i++) if (!strcmp(list[i].name, nm)) break;
            if (i < n) {
                if (gameish[d]) { list[i].from_game = 1; list[i].w = w; list[i].h = h; }
                continue;
            }
            if (n >= max) continue;
            memset(&list[n], 0, sizeof list[n]);
            memcpy(list[n].name, nm, PIC_NAME_MAX + 1);
            list[n].from_game = gameish[d];
            list[n].w = w; list[n].h = h;
            n++;
        }
        closedir(dp);
    }
    qsort(list, n, sizeof *list, cmp_ent);
    return n;
}

int pic_count(void)
{
    pic_ent list[256];
    unsigned n = collect(list, 256);
    return (int)n;
}

int pic_free_slots(void)
{
    int n = pic_count();
    return n >= PIC_MAX ? 0 : PIC_MAX - n;
}

int pic_entry(unsigned i, char name[PIC_NAME_MAX + 1], int *from_game, int *w, int *h)
{
    pic_ent list[256];
    unsigned n = collect(list, 256);
    if (!i || i > n || i > PIC_MAX) return 0;
    memcpy(name, list[i - 1].name, PIC_NAME_MAX + 1);
    if (from_game) *from_game = list[i - 1].from_game;
    if (w) *w = list[i - 1].w;
    if (h) *h = list[i - 1].h;
    return 1;
}

static int find_in_dir(const char *dir, const char *nm, char path[512])
{
    DIR *dp = opendir(dir);
    char got[PIC_NAME_MAX + 1];
    if (!dp) return 0;
    for (struct dirent *e; (e = readdir(dp));) {
        if (!name_from_dent(e->d_name, got) || strcmp(got, nm)) continue;
        if (!join_path(path, dir, e->d_name, NULL)) continue;
        closedir(dp);
        return 1;
    }
    closedir(dp);
    return 0;
}

int pic_find(const char *name, char path[512], int *from_game)
{
    char nm[PIC_NAME_MAX + 1], gdir[512];
    if (!pic_valid_name((const uint8_t *)name, (unsigned)strlen(name))) return 0;
    pic_upper_name(nm, (const uint8_t *)name, (unsigned)strlen(name));
    if (!shared[0]) pic_set_dirs(NULL, NULL);
    if (cur_game[0]) {
        pic_game_dir(gdir);
        if (find_in_dir(gdir, nm, path)) { if (from_game) *from_game = 1; return 1; }
    }
    if (find_in_dir(shared, nm, path)) { if (from_game) *from_game = 0; return 1; }
    return 0;
}

int pic_write_path(const char *name, char path[512])
{
    char nm[PIC_NAME_MAX + 1], fn[PIC_NAME_MAX + 5], gdir[512];
    if (!pic_valid_name((const uint8_t *)name, (unsigned)strlen(name))) return PIC_BADNAME;
    pic_upper_name(nm, (const uint8_t *)name, (unsigned)strlen(name));
    memcpy(fn, nm, strlen(nm));
    memcpy(fn + strlen(nm), ".PNG", 5);
    if (!shared[0]) pic_set_dirs(NULL, NULL);
    if (cur_game[0]) {
        pic_game_dir(gdir);
        if (pic_ensure_dir(gdir)) return PIC_IO;
        if (!join_path(path, gdir, fn, NULL)) return PIC_IO;
        return PIC_OK;
    }
    if (pic_ensure_dir(shared)) return PIC_IO;
    if (!join_path(path, shared, fn, NULL)) return PIC_IO;
    return PIC_OK;
}

int pic_kill(const char *name)
{
    char path[512];
    int from = 0;
    if (!pic_valid_name((const uint8_t *)name, (unsigned)strlen(name))) return PIC_BADNAME;
    if (!pic_find(name, path, &from)) return PIC_NOTFOUND;
    if (unlink(path)) return PIC_IO;
    return PIC_OK;
}
