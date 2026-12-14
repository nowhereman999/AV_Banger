/* store.c - SAVE / LOAD, per-game folders and high-score tables on persistent storage (see store.h).
 * GPL-2.0-or-later. */
#include "store.h"
#include "plat.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char ddir[512], gdir[512], cur[600], game[STORE_NAME_MAX + 1];
void store_set_dir(const char *d)
{
    if (!d) { d = getenv("AVB_SAVE_DIR"); if (!d || !*d) d = "/sbdata/save"; }
    snprintf(ddir, sizeof ddir, "%s", d);
}
void store_set_games_dir(const char *d)
{
    if (!d) { d = getenv("AVB_GAMES_DIR"); if (!d || !*d) d = "/sbdata/games"; }
    snprintf(gdir, sizeof gdir, "%s", d);
}
const char *store_default_dir(void) { if (!ddir[0]) store_set_dir(NULL); return ddir; }
const char *store_games_dir(void) { if (!gdir[0]) store_set_games_dir(NULL); return gdir; }
const char *store_game(void) { return game; }
const char *store_dir(void)
{
    if (!game[0]) return store_default_dir();
    snprintf(cur, sizeof cur, "%s/%s", store_games_dir(), game);
    return cur;
}

/* -> NAME (upper case, 0-terminated) or 0 if not a good name */
static int good_name(const uint8_t *s, unsigned n, char *o)
{
    if (n < 1 || n > STORE_NAME_MAX) return 0;
    for (unsigned i = 0; i < n; i++) {
        char c = (char)s[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        o[i] = c;
    }
    o[n] = 0;
    return 1;
}
int store_set_game(const uint8_t *name, unsigned nlen)
{
    char nm[STORE_NAME_MAX + 1];
    if (!nlen) { if (game[0]) plat_log("GAME: none (folder %s)", store_default_dir()); game[0] = 0; return ST_OK; }
    if (!good_name(name, nlen, nm)) return ST_BADNAME;
    if (strcmp(nm, game)) { memcpy(game, nm, sizeof game); plat_log("GAME: %s (folder %s)", game, store_dir()); }
    return ST_OK;
}
static int is_entry(const char *f)          /* NAME.SAV with a good name */
{
    size_t L = strlen(f);
    if (L < 5 || L > STORE_NAME_MAX + 4 || strcmp(f + L - 4, ".SAV")) return 0;
    char t[STORE_NAME_MAX + 1];
    return good_name((const uint8_t *)f, (unsigned)(L - 4), t);
}
static int file_size(const char *path, unsigned *size);   /* defined below */
static unsigned count_names(void)
{
    DIR *d = opendir(store_dir()); unsigned n = 0;
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!is_entry(e->d_name)) continue;
        char path[700]; unsigned sz = 0;
        snprintf(path, sizeof path, "%s/%s", store_dir(), e->d_name);
        if (!file_size(path, &sz)) n++;
    }
    closedir(d);
    return n;
}
static int read_file(const char *path, uint8_t *buf, unsigned max, unsigned *size)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return errno == ENOENT ? ST_NOTFOUND : ST_IO;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > (off_t)max) { close(fd); return ST_IO; }
    unsigned n = 0;
    while (n < (unsigned)st.st_size) {
        ssize_t r = read(fd, buf + n, (size_t)st.st_size - n);
        if (r <= 0) { close(fd); return ST_IO; }
        n += (unsigned)r;
    }
    close(fd);
    *size = n;
    return ST_OK;
}
static int make_dir(const char *p)          /* 0 = a real folder is there now */
{
    struct stat st;
    if (!lstat(p, &st)) return S_ISDIR(st.st_mode) ? 0 : (errno = ENOTDIR, -1);
    if (mkdir(p, 0755) && errno != EEXIST) return -1;
    if (lstat(p, &st) || !S_ISDIR(st.st_mode)) return -1;
    plat_log("save: made %s", p);
    return 0;
}
static unsigned count_games(void)
{
    DIR *d = opendir(store_games_dir()); unsigned n = 0;
    if (!d) return 0;
    struct dirent *e; char t[STORE_NAME_MAX + 1];
    while ((e = readdir(d))) n += (unsigned)good_name((const uint8_t *)e->d_name, (unsigned)strlen(e->d_name), t);
    closedir(d);
    return n;
}
static int ensure_dir(void)                 /* ST_OK, ST_FULL (too many game folders) or ST_IO */
{
    if (!game[0]) {
        struct stat st;
        if (!stat(store_dir(), &st)) return S_ISDIR(st.st_mode) ? ST_OK : ST_IO;
        return make_dir(store_dir()) ? ST_IO : ST_OK;
    }
    struct stat st;
    if (!lstat(store_dir(), &st)) return S_ISDIR(st.st_mode) ? ST_OK : ST_IO;
    if (make_dir(store_games_dir())) return ST_IO;
    if (count_games() >= STORE_GAMES_MAX) return ST_FULL;
    return make_dir(store_dir()) ? ST_IO : ST_OK;
}
static int dir_ok(void)                     /* reading: the game folder may be missing, never a symlink */
{
    struct stat st;
    if (!game[0] || lstat(store_dir(), &st)) return 1;
    return S_ISDIR(st.st_mode);
}
static void sync_dir(void) { int fd = open(store_dir(), O_RDONLY); if (fd >= 0) { fsync(fd); close(fd); } }
static int write_file(const char *path, const char *tmp, const void *buf, unsigned sz)
{
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
    if (fd < 0) return ST_IO;
    int ok = write(fd, buf, sz) == (ssize_t)sz && !fsync(fd);
    if (close(fd)) ok = 0;
    if (!ok || rename(tmp, path)) { unlink(tmp); return ST_IO; }
    sync_dir();
    return ST_OK;
}

int store_save(const uint8_t *name, unsigned nlen, unsigned off, const uint8_t *d, unsigned n,
               unsigned *size, unsigned *free_names)
{
    char nm[STORE_NAME_MAX + 1], path[700], tmp[700];
    uint8_t buf[STORE_MAX_BYTES]; unsigned have = 0;
    *size = 0; *free_names = 0;
    if (!good_name(name, nlen, nm)) return ST_BADNAME;
    if (off + n > STORE_MAX_BYTES) return ST_TOOBIG;
    if (!off && !n) {                                       /* delete: no folder needed */
        if (!dir_ok()) return ST_IO;
        snprintf(path, sizeof path, "%s/%s.SAV", store_dir(), nm);
        unsigned used = count_names();
        int st = read_file(path, buf, STORE_MAX_BYTES, &have);
        if (st == ST_IO) return ST_IO;
        int exists = st == ST_OK;
        if (exists && unlink(path)) return ST_IO;
        if (exists) sync_dir();
        *free_names = STORE_MAX_NAMES - (used - (unsigned)exists);
        return ST_OK;
    }
    int e = ensure_dir();
    if (e) { plat_log("save: no folder %s (%s)", store_dir(), e == ST_FULL ? "too many game folders" : strerror(errno)); return e; }
    snprintf(path, sizeof path, "%s/%s.SAV", store_dir(), nm);
    snprintf(tmp, sizeof tmp, "%s/%s.TMP", store_dir(), nm);
    int st = read_file(path, buf, STORE_MAX_BYTES, &have);
    if (st == ST_IO) return ST_IO;
    int exists = st == ST_OK; unsigned used = count_names();
    if (!exists && used >= STORE_MAX_NAMES) return ST_FULL;
    if (!exists || !off) have = 0;
    unsigned sz = off + n > have ? off + n : have;
    if (off > have) memset(buf + have, 0, off - have);
    memcpy(buf + off, d, n);
    if (write_file(path, tmp, buf, sz)) return ST_IO;
    *size = sz; *free_names = STORE_MAX_NAMES - (used + !exists);
    return ST_OK;
}

int store_load(const uint8_t *name, unsigned nlen, uint8_t *buf, unsigned *size)
{
    char nm[STORE_NAME_MAX + 1], path[700];
    *size = 0;
    if (!good_name(name, nlen, nm)) return ST_BADNAME;
    if (!dir_ok()) return ST_IO;
    snprintf(path, sizeof path, "%s/%s.SAV", store_dir(), nm);
    unsigned n = 0; int st = read_file(path, buf, STORE_MAX_BYTES, &n);
    if (st == ST_OK) *size = n;
    return st;
}


static int file_size(const char *path, unsigned *size)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return errno == ENOENT ? ST_NOTFOUND : ST_IO;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > (off_t)STORE_MAX_BYTES) { close(fd); return ST_IO; }
    close(fd);
    *size = (unsigned)st.st_size;
    return ST_OK;
}
typedef struct { char n[STORE_NAME_MAX + 1]; unsigned sz; } dent;
static int dent_cmp(const void *a, const void *b)
{
    return strcmp(((const dent *)a)->n, ((const dent *)b)->n);
}
int store_dir_entry(unsigned i, char name[STORE_NAME_MAX + 1], unsigned *size)
{
    dent t[STORE_MAX_NAMES];
    unsigned n = 0;
    memset(name, 0, STORE_NAME_MAX + 1);
    *size = 0;
    if (!dir_ok()) return ST_IO;
    DIR *d = opendir(store_dir());
    if (!d) return ST_NOTFOUND;
    struct dirent *e;
    while ((e = readdir(d)) && n < STORE_MAX_NAMES) {
        if (!is_entry(e->d_name)) continue;
        unsigned L = (unsigned)strlen(e->d_name) - 4;
        char path[700]; unsigned sz = 0;
        snprintf(path, sizeof path, "%s/%s", store_dir(), e->d_name);
        if (file_size(path, &sz)) continue;          /* symlink or unreadable: not listed */
        memcpy(t[n].n, e->d_name, L); t[n].n[L] = 0; t[n].sz = sz;
        n++;
    }
    closedir(d);
    if (n) qsort(t, n, sizeof t[0], dent_cmp);
    if (i < 1 || i > n) return ST_NOTFOUND;
    memcpy(name, t[i - 1].n, STORE_NAME_MAX + 1);
    *size = t[i - 1].sz;
    return ST_OK;
}

/* ---- high scores: DIR/HISCORE.TXT ---- */
#define HS_FILE_MAX 2048
static const char hs_head[] = "# AV_Banger high scores, best first: score name\n";
/* name -> trimmed copy (cut to HS_NAME_MAX); 0 = empty or not printable ASCII */
static int hs_name(const uint8_t *s, unsigned n, char *o)
{
    while (n && s[0] == ' ') { s++; n--; }
    while (n && s[n - 1] == ' ') n--;
    if (!n) return 0;
    for (unsigned i = 0; i < n; i++) if (s[i] < 32 || s[i] > 126) return 0;
    if (n > HS_NAME_MAX) { n = HS_NAME_MAX; while (n && s[n - 1] == ' ') n--; }
    memcpy(o, s, n); o[n] = 0;
    return 1;
}
static unsigned hs_read(hs_entry *t)        /* entries found (bad lines skipped), best first */
{
    char path[700]; uint8_t buf[HS_FILE_MAX + 1]; unsigned size = 0, n = 0;
    if (!dir_ok()) return 0;
    snprintf(path, sizeof path, "%s/HISCORE.TXT", store_dir());
    if (read_file(path, buf, HS_FILE_MAX, &size)) return 0;
    buf[size] = 0;
    char *p = (char *)buf;
    while (*p && n < HS_MAX) {
        char *eol = strchr(p, '\n'); if (eol) *eol = 0;
        size_t L = strlen(p); if (L && p[L - 1] == '\r') p[--L] = 0;
        if (p[0] >= '0' && p[0] <= '9') {
            char *q = p; uint32_t v = 0; unsigned dg = 0;
            while (*q >= '0' && *q <= '9' && dg < 9) { v = v * 10 + (uint32_t)(*q - '0'); q++; dg++; }
            if (*q == ' ' && v <= HS_SCORE_MAX && hs_name((const uint8_t *)q + 1, (unsigned)strlen(q + 1), t[n].name)) {
                t[n].score = v;
                unsigned k = n++;                           /* keep best first even after a hand edit */
                while (k && t[k - 1].score < t[k].score) { hs_entry x = t[k]; t[k] = t[k - 1]; t[k - 1] = x; k--; }
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    return n;
}
static int hs_write(const hs_entry *t, unsigned n)
{
    char path[700], tmp[700], out[HS_FILE_MAX]; unsigned o = 0;
    int e = ensure_dir();
    if (e) { plat_log("hiscore: no folder %s", store_dir()); return e; }
    snprintf(path, sizeof path, "%s/HISCORE.TXT", store_dir());
    snprintf(tmp, sizeof tmp, "%s/HISCORE.TXT.TMP", store_dir());
    o += (unsigned)snprintf(out + o, sizeof out - o, "%s", hs_head);
    for (unsigned i = 0; i < n; i++) o += (unsigned)snprintf(out + o, sizeof out - o, "%lu %s\n", (unsigned long)t[i].score, t[i].name);
    return write_file(path, tmp, out, o);
}
int hs_add(const uint8_t *name, unsigned nlen, uint32_t score, unsigned *rank, unsigned *count)
{
    hs_entry t[HS_MAX + 1], e;
    unsigned n = hs_read(t), pos = 0;
    *rank = 0; *count = n;
    if (!hs_name(name, nlen, e.name)) return ST_BADNAME;
    if (score > HS_SCORE_MAX) return ST_TOOBIG;
    e.score = score;
    while (pos < n && t[pos].score >= score) pos++;        /* equal scores: the older one stays above */
    if (pos >= HS_MAX) return ST_OK;
    memmove(t + pos + 1, t + pos, (n - pos) * sizeof t[0]);
    t[pos] = e;
    if (n < HS_MAX) n++;
    int st = hs_write(t, n);
    if (st) return st;
    *rank = pos + 1; *count = n;
    plat_log("hiscore: %s place %u: %lu %s", game[0] ? game : "(no game)", pos + 1, (unsigned long)score, e.name);
    return ST_OK;
}
int hs_get(unsigned i, hs_entry *e, unsigned *count)
{
    hs_entry t[HS_MAX];
    memset(e, 0, sizeof *e);
    unsigned n = hs_read(t);
    *count = n;
    if (i < 1 || i > n) return ST_NOTFOUND;
    *e = t[i - 1];
    return ST_OK;
}
int hs_clear(void)
{
    char path[700];
    if (!dir_ok()) return ST_IO;
    snprintf(path, sizeof path, "%s/HISCORE.TXT", store_dir());
    if (unlink(path) && errno != ENOENT) return ST_IO;
    sync_dir();
    return ST_OK;
}
void store_info(unsigned *names, unsigned *free_names, unsigned *hiscores)
{
    hs_entry t[HS_MAX];
    *names = dir_ok() ? count_names() : 0;
    *free_names = STORE_MAX_NAMES - (*names > STORE_MAX_NAMES ? STORE_MAX_NAMES : *names);
    *hiscores = hs_read(t);
}
