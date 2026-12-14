/* dy.c - AV_Banger 1.3: CoCoMp3 / DY-SV5W MP3 module emulation (see dy.h). GPL-2.0-or-later. */
#define _DEFAULT_SOURCE
#include "dy.h"
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

struct dy_lib {
    int online;                     /* the card directory (or the music fallback) exists */
    int fallback;                   /* numbered music/NNN.* tracks */
    unsigned n, nf;
    char *abs[DY_MAX_FILES];
    char *rel[DY_MAX_FILES];        /* relative to the card root, '/' separated */
    int folder[DY_MAX_FILES];
    struct { char *rel; unsigned first, count; } fold[DY_MAX_FOLDERS];
};

#define QMAX 128
struct dy {
    dy_backend_t be; void *ctx;
    dy_lib_t *lib;
    int cur;                        /* 0-based current track, -1 = none */
    int mode; unsigned times, done; /* cycle mode 0-7, cycle times (0 = endless) and how many done */
    int vol, eq, dev;
    uint32_t ended_seen;
    int active;                     /* a track we started may still end by itself */
    int pend_pause;                 /* pause as soon as the resumed track is playing */
    int il, il_idx, il_state; uint32_t il_pos; int il_q[QMAX]; unsigned il_n, il_i;   /* interlude */
    int cb; int cb_q[QMAX]; unsigned cb_n, cb_i;                                     /* combination */
    uint32_t rng;
    int dfp;                        /* last frame was DFPlayer: report track ends (3D) */
};

static void lg(const dy_t *d, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void lg(const dy_t *d, const char *fmt, ...)
{
    if (!d->be.log) return;
    char b[300]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    d->be.log(d->ctx, b);
}

/* ------------------------------------------------------------------ card scan */
static int is_audio(const char *n)
{
    const char *e = strrchr(n, '.');
    return e && (!strcasecmp(e, ".mp3") || !strcasecmp(e, ".wav") || !strcasecmp(e, ".ogg") || !strcasecmp(e, ".flac") ||
                !strcasecmp(e, ".m4a") || !strcasecmp(e, ".aac"));
}
static int ci_cmp(const void *a, const void *b)
{
    int r = strcasecmp(*(char *const *)a, *(char *const *)b);
    return r ? r : strcmp(*(char *const *)a, *(char *const *)b);
}
static char *dupstr(const char *s) { size_t n = strlen(s) + 1; char *p = malloc(n); if (p) memcpy(p, s, n); return p; }

typedef struct { char **v; unsigned n, cap; } names_t;
static void names_add(names_t *a, const char *s)
{
    if (a->n == a->cap) {
        unsigned c = a->cap ? a->cap * 2 : 32;
        char **v = realloc(a->v, c * sizeof *v);
        if (!v) return;
        a->v = v; a->cap = c;
    }
    char *p = dupstr(s);
    if (p) a->v[a->n++] = p;
}
static void names_free(names_t *a) { for (unsigned i = 0; i < a->n; i++) free(a->v[i]); free(a->v); }

static void scan_dir(dy_lib_t *l, const char *abs, const char *rel, int depth)
{
    DIR *dp = opendir(abs);
    if (!dp) return;
    names_t files = { 0 }, dirs = { 0 };
    struct dirent *e;
    char p[1024];
    while ((e = readdir(dp))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", abs, e->d_name);
        struct stat st;
        if (stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) names_add(&dirs, e->d_name);
        else if (S_ISREG(st.st_mode) && is_audio(e->d_name)) names_add(&files, e->d_name);
    }
    closedir(dp);
    if (files.n) qsort(files.v, files.n, sizeof *files.v, ci_cmp);
    if (dirs.n) qsort(dirs.v, dirs.n, sizeof *dirs.v, ci_cmp);
    int fi = -1;
    if (files.n && l->nf < DY_MAX_FOLDERS && l->n < DY_MAX_FILES) {
        fi = (int)l->nf++;
        l->fold[fi].rel = dupstr(rel); l->fold[fi].first = l->n; l->fold[fi].count = 0;
    }
    for (unsigned i = 0; i < files.n && l->n < DY_MAX_FILES; i++) {
        snprintf(p, sizeof p, "%s/%s", abs, files.v[i]);
        char r[1024]; snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", files.v[i]);
        l->abs[l->n] = dupstr(p); l->rel[l->n] = dupstr(r); l->folder[l->n] = fi < 0 ? 0 : fi;
        if (!l->abs[l->n] || !l->rel[l->n]) { free(l->abs[l->n]); free(l->rel[l->n]); break; }
        l->n++;
        if (fi >= 0) l->fold[fi].count++;
    }
    if (depth < DY_MAX_DEPTH)
        for (unsigned i = 0; i < dirs.n; i++) {
            char a2[1024], r2[1024];
            snprintf(a2, sizeof a2, "%s/%s", abs, dirs.v[i]);
            snprintf(r2, sizeof r2, "%s%s%s", rel, *rel ? "/" : "", dirs.v[i]);
            scan_dir(l, a2, r2, depth + 1);
        }
    names_free(&files); names_free(&dirs);
}

dy_lib_t *dy_scan(const char *root, const dy_backend_t *be, void *ctx)
{
    dy_lib_t *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    struct stat st;
    if (root && *root && !stat(root, &st) && S_ISDIR(st.st_mode)) { l->online = 1; scan_dir(l, root, "", 0); }
    if (!l->n && be && be->track_path) {        /* no card files: the numbered music stream tracks */
        char p[600];
        for (unsigned t = 1; t <= 999 && l->n < DY_MAX_FILES; t++) {
            if (be->track_path(ctx, t, p, sizeof p)) break;
            const char *b = strrchr(p, '/');
            l->abs[l->n] = dupstr(p); l->rel[l->n] = dupstr(b ? b + 1 : p); l->folder[l->n] = 0;
            if (!l->abs[l->n] || !l->rel[l->n]) break;
            l->n++;
        }
        if (l->n) { l->fallback = 1; l->online = 1; l->nf = 1; l->fold[0].rel = dupstr(""); l->fold[0].first = 0; l->fold[0].count = l->n; }
    }
    return l;
}
void dy_lib_free(dy_lib_t *l)
{
    if (!l) return;
    for (unsigned i = 0; i < l->n; i++) { free(l->abs[i]); free(l->rel[i]); }
    for (unsigned i = 0; i < l->nf; i++) free(l->fold[i].rel);
    free(l);
}

/* ------------------------------------------------------------------ paths */
static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
/* case-insensitive glob on one path component; dot_star: '*' stands for '.' only (DY file names) */
static int match(const char *p, const char *s, int dot_star)
{
    for (; *p; p++, s++) {
        if (*p == '*') {
            if (dot_star) { if (*s != '.') return 0; continue; }
            while (p[1] == '*') p++;
            if (!p[1]) return 1;
            for (; *s; s++) if (match(p + 1, s, 0)) return 1;
            return 0;
        }
        if (!*s) return 0;
        if (*p != '?' && up((unsigned char)*p) != up((unsigned char)*s)) return 0;
    }
    return !*s;
}
static unsigned split(char *s, char **c, unsigned max)
{
    unsigned n = 0;
    for (char *t = strtok(s, "/"); t && n < max; t = strtok(NULL, "/")) c[n++] = t;
    return n;
}
static int match_path(const char *pat, const char *rel, int dot_star)
{
    char a[600], b[1100]; char *pc[16], *rc[16];
    snprintf(a, sizeof a, "%s", pat); snprintf(b, sizeof b, "%s", rel);
    unsigned np = split(a, pc, 16), nr = split(b, rc, 16);
    if (!np || np != nr) return 0;
    for (unsigned i = 0; i < np; i++) {
        int ds = dot_star && i == np - 1;
        if (!match(pc[i], rc[i], ds)) return 0;
    }
    return 1;
}
/* every track matching a DY path, in track order. Pass 1: '*' means '.' (00001*MP3 = 00001.MP3);
 * pass 2: '*' is a wildcard (FOLDER02 + *MP3, DY* folders); else a folder name = its tracks. */
static unsigned resolve_all(const dy_t *d, const char *path, int *out, unsigned max)
{
    const dy_lib_t *l = d->lib;
    unsigned n = 0;
    if (!l) return 0;
    for (int pass = 0; pass < 2 && !n; pass++)
        for (unsigned i = 0; i < l->n && n < max; i++) if (match_path(path, l->rel[i], !pass)) out[n++] = (int)i;
    for (unsigned f = 0; f < l->nf && !n; f++)
        if (*l->fold[f].rel && match_path(path, l->fold[f].rel, 0))
            for (unsigned i = 0; i < l->fold[f].count && n < max; i++) out[n++] = (int)(l->fold[f].first + i);
    return n;
}
int dy_resolve(const dy_t *d, const char *path) { int i; return resolve_all(d, path, &i, 1) ? i + 1 : 0; }
static void frame_path(const uint8_t *s, unsigned n, char *out, unsigned outsz)
{
    unsigned k = 0;
    for (unsigned i = 0; i < n && k + 1 < outsz && s[i]; i++) out[k++] = (char)s[i];
    out[k] = 0;
}

/* ------------------------------------------------------------------ engine */
static unsigned cnt(const dy_t *d) { return d->lib ? d->lib->n : 0; }
static int folder_of(const dy_t *d, int i) { return d->lib && i >= 0 && (unsigned)i < d->lib->n ? d->lib->folder[i] : 0; }
static uint32_t rnd(dy_t *d) { d->rng ^= d->rng << 13; d->rng ^= d->rng >> 17; d->rng ^= d->rng << 5; return d->rng; }

static void reply(dy_t *d, uint8_t c, const uint8_t *data, unsigned len)
{
    uint8_t b[16]; unsigned n = 0; uint8_t s;
    b[n++] = 0xAA; b[n++] = c; b[n++] = (uint8_t)len;
    for (unsigned i = 0; i < len; i++) b[n++] = data[i];
    s = 0; for (unsigned i = 0; i < n; i++) s = (uint8_t)(s + b[i]);
    b[n++] = s;
    if (d->be.reply) d->be.reply(d->ctx, b, n);
}
static void reply16(dy_t *d, uint8_t c, unsigned v) { uint8_t r[2] = { (uint8_t)(v >> 8), (uint8_t)v }; reply(d, c, r, 2); }

static void play_idx(dy_t *d, int i, uint32_t start_ms)
{
    if (!d->lib || i < 0 || (unsigned)i >= d->lib->n) return;
    d->cur = i; d->active = 1; d->pend_pause = 0;
    if (start_ms) lg(d, "cocomp3: track %d %s from %u ms", i + 1, d->lib->rel[i], (unsigned)start_ms);
    else lg(d, "cocomp3: track %d %s", i + 1, d->lib->rel[i]);
    d->be.play(d->ctx, d->lib->abs[i], (unsigned)i + 1, 0, start_ms);
    d->ended_seen = d->be.ended ? d->be.ended(d->ctx) : 0;
}
static void stop_all(dy_t *d)
{
    d->il = 0; d->cb = 0; d->active = 0; d->pend_pause = 0;
    d->be.stop(d->ctx);
}
static void manual(dy_t *d) { d->il = 0; d->cb = 0; d->done = 0; }   /* a user choice ends interlude/combination */
static void set_vol(dy_t *d, int v)
{
    v = v < 0 ? 0 : v > 30 ? 30 : v;
    if (v != d->vol) lg(d, "cocomp3: volume %d", v);
    d->vol = v;
    if (d->be.volume) d->be.volume(d->ctx, (unsigned)(d->vol * 255 / 30));
}
static int dir_mode(const dy_t *d) { return d->mode >= 4 && d->mode <= 6; }
static int step(const dy_t *d, int dir)          /* previous / next track, inside the folder in folder modes */
{
    int n = (int)cnt(d), i = d->cur;
    if (!n) return -1;
    if (dir_mode(d) && d->lib->nf) {
        int f = folder_of(d, i < 0 ? 0 : i), a = (int)d->lib->fold[f].first, c = (int)d->lib->fold[f].count;
        if (i < a || i >= a + c) return dir > 0 ? a : a + c - 1;
        return a + ((i - a + dir + c) % c);
    }
    if (i < 0) return dir > 0 ? 0 : n - 1;
    return (i + dir + n) % n;
}
static int random_in(dy_t *d, int a, int c)
{
    if (c <= 1) return a;
    int r;
    do r = a + (int)(rnd(d) % (unsigned)c); while (r == d->cur);
    return r;
}
static int random_pick(dy_t *d)
{
    if (d->mode == 5 && d->lib->nf) { int f = folder_of(d, d->cur < 0 ? 0 : d->cur); return random_in(d, (int)d->lib->fold[f].first, (int)d->lib->fold[f].count); }
    return random_in(d, 0, (int)cnt(d));
}
static void folder_step(dy_t *d, int dir)
{
    if (!d->lib || !d->lib->nf) return;
    int nf = (int)d->lib->nf, f = d->cur < 0 ? (dir > 0 ? -1 : 0) : folder_of(d, d->cur);
    f = (f + dir + nf) % nf;
    manual(d); play_idx(d, (int)d->lib->fold[f].first, 0);
}
static void interlude(dy_t *d, const int *q, unsigned n)
{
    if (!n) return;
    if (!d->il) {                                      /* remember what was interrupted */
        d->il_idx = d->cur; d->il_state = d->be.state(d->ctx);
        d->il_pos = d->il_state ? (d->be.pos_ms ? d->be.pos_ms(d->ctx) : 0) : 0;
    }
    d->cb = 0;
    d->il_n = n > QMAX ? QMAX : n; memcpy(d->il_q, q, d->il_n * sizeof *q); d->il_i = 0; d->il = 1;
    lg(d, "cocomp3: interlude %u track(s), then back to track %d at %u ms", d->il_n, d->il_idx + 1, (unsigned)d->il_pos);
    play_idx(d, d->il_q[0], 0);
}
static void interlude_end(dy_t *d)
{
    d->il = 0;
    if (d->il_idx >= 0 && d->il_state) {
        play_idx(d, d->il_idx, d->il_pos);
        if (d->il_state == 2) d->pend_pause = 1;
    } else { d->cur = d->il_idx; d->active = 0; d->be.stop(d->ctx); }
}
static void dfp_send(dy_t *d, uint8_t cmd, unsigned v)
{
    uint8_t b[10] = { 0x7E, 0xFF, 0x06, cmd, 0x00, (uint8_t)(v >> 8), (uint8_t)v, 0, 0, 0xEF };
    unsigned s = 0; for (int i = 1; i <= 6; i++) s += b[i];
    uint16_t c = (uint16_t)(0x10000u - s); b[7] = (uint8_t)(c >> 8); b[8] = (uint8_t)c;
    if (d->be.reply) d->be.reply(d->ctx, b, 10);
}

static void track_end(dy_t *d)
{
    if (d->il) { if (++d->il_i < d->il_n) play_idx(d, d->il_q[d->il_i], 0); else interlude_end(d); return; }
    if (d->dfp) dfp_send(d, 0x3D, (unsigned)d->cur + 1);         /* DFPlayer "TF track finished" */
    if (d->cb) { if (++d->cb_i < d->cb_n) play_idx(d, d->cb_q[d->cb_i], 0); else { d->cb = 0; d->active = 0; } return; }
    int n = (int)cnt(d), i = d->cur, nx = -1;
    if (!n || i < 0) { d->active = 0; return; }
    int f = folder_of(d, i), a = d->lib->nf ? (int)d->lib->fold[f].first : 0, c = d->lib->nf ? (int)d->lib->fold[f].count : n;
    switch (d->mode) {
    case 0: nx = i + 1; if (nx >= n) { nx = 0; if (d->times && ++d->done >= d->times) nx = -1; } break;   /* all, repeat */
    case 1: nx = d->times && ++d->done >= d->times ? -1 : i; break;                                     /* repeat one */
    case 3: case 5: nx = d->times && ++d->done >= d->times ? -1 : random_pick(d); break;                  /* random */
    case 4: nx = i + 1; if (nx >= a + c) { nx = a; if (d->times && ++d->done >= d->times) nx = -1; } break; /* folder repeat */
    case 6: nx = i + 1 < a + c ? i + 1 : -1; break;                                                     /* folder once */
    case 7: nx = i + 1 < n ? i + 1 : -1; break;                                                         /* all once */
    default: nx = -1; break;                                                                            /* 2: single stop */
    }
    if (nx >= 0) play_idx(d, nx, 0); else d->active = 0;
}

void dy_tick(dy_t *d)
{
    if (!d || !d->be.ended) return;
    if (d->pend_pause && d->be.state(d->ctx) == 1) { d->be.pause(d->ctx); d->pend_pause = 0; }
    uint32_t e = d->be.ended(d->ctx);
    if (e == d->ended_seen) return;
    d->ended_seen = e;
    /* only our own track: a protocol 1.x stream track that ends is not a CoCoMp3 track end */
    if (d->active && (!d->be.tag || d->be.tag(d->ctx) == (unsigned)d->cur + 1)) track_end(d);
    else d->active = 0;
}

static void combination(dy_t *d, const uint8_t *s, unsigned n)
{
    int q[QMAX]; unsigned k = 0;
    int ascii = n >= 2 && !(n & 1);
    for (unsigned i = 0; i < n && ascii; i++)
        ascii = (s[i] >= '0' && s[i] <= '9') || (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z');
    if (ascii) {                                       /* DY-SV5W: two-character names in the ZH folder */
        for (unsigned i = 0; i + 1 < n && k < QMAX; i += 2) {
            char p[32]; snprintf(p, sizeof p, "ZH/%c%c*", s[i], s[i + 1]);
            int t = dy_resolve(d, p);
            if (t) q[k++] = t - 1;
        }
    } else if (n == 4) {                               /* CoCoMp3 library: tracks x to y */
        int x = s[0] << 8 | s[1], y = s[2] << 8 | s[3], dir = y >= x ? 1 : -1;
        for (int t = x; k < QMAX; t += dir) { if (t >= 1 && t <= (int)cnt(d)) q[k++] = t - 1; if (t == y) break; }
    }
    if (!k) { lg(d, "cocomp3: combination play: no tracks"); return; }
    manual(d);
    memcpy(d->cb_q, q, k * sizeof *q); d->cb_n = k; d->cb_i = 0; d->cb = 1;
    lg(d, "cocomp3: combination play of %u track(s)", k);
    play_idx(d, d->cb_q[0], 0);
}

void dy_frame(dy_t *d, const uint8_t *f, unsigned n)
{
    if (!d || n < 4 || f[0] != 0xAA || (unsigned)f[2] + 4u != n) return;
    uint8_t c = f[1]; const uint8_t *a = f + 3; unsigned len = f[2];
    uint8_t r[2]; int st, t, q[QMAX]; unsigned k; char p[300];
    d->dfp = 0;
    switch (c) {
    case 0x01: r[0] = (uint8_t)d->be.state(d->ctx); reply(d, c, r, 1); break;
    case 0x02:
        st = d->be.state(d->ctx);
        if (st == 2) d->be.resume(d->ctx);
        else if (st == 0 && cnt(d)) { if (d->cur < 0) d->cur = 0; d->done = 0; play_idx(d, d->cur, 0); }
        d->pend_pause = 0;
        break;
    case 0x03: d->be.pause(d->ctx); d->pend_pause = 0; break;
    case 0x04: stop_all(d); break;
    case 0x05: case 0x06:
        t = d->mode == 3 || d->mode == 5 ? (cnt(d) ? random_pick(d) : -1) : step(d, c == 0x06 ? 1 : -1);
        manual(d); if (t >= 0) play_idx(d, t, 0);
        break;
    case 0x07:
        if (len < 2) break;
        t = a[0] << 8 | a[1];
        if (t >= 1 && t <= (int)cnt(d)) { manual(d); play_idx(d, t - 1, 0); }
        else lg(d, "cocomp3: track %d not on the card (%u tracks)", t, cnt(d));
        break;
    case 0x08: case 0x17:
        if (len < 2) break;
        d->dev = a[0]; frame_path(a + 1, len - 1, p, sizeof p);
        k = resolve_all(d, p, q, QMAX);
        if (!k) { lg(d, "cocomp3: path %s not on the card", p); break; }
        if (c == 0x08) { manual(d); play_idx(d, q[0], 0); } else interlude(d, q, k);
        break;
    case 0x09: r[0] = d->lib && d->lib->online ? 0x02 : 0x00; reply(d, c, r, 1); break;   /* online devices: SD */
    case 0x0A: r[0] = d->lib && d->lib->online ? 0x01 : 0xFF; reply(d, c, r, 1); break;   /* playing device: SD */
    case 0x0B: if (len >= 1) d->dev = a[0]; break;                                        /* only the SD card */
    case 0x0C: reply16(d, c, cnt(d)); break;
    case 0x0D: reply16(d, c, d->cur >= 0 ? (unsigned)d->cur + 1 : cnt(d) ? 1u : 0u); break;
    case 0x0E: folder_step(d, -1); break;
    case 0x0F: folder_step(d, 1); break;
    case 0x10: if (d->il) interlude_end(d); else stop_all(d); break;
    case 0x11: reply16(d, c, d->lib && d->lib->nf ? d->lib->fold[folder_of(d, d->cur < 0 ? 0 : d->cur)].first + 1 : 0); break;
    case 0x12: reply16(d, c, d->lib && d->lib->nf ? d->lib->fold[folder_of(d, d->cur < 0 ? 0 : d->cur)].count : 0); break;
    case 0x13: if (len >= 1) set_vol(d, a[0]); break;
    case 0x14: set_vol(d, d->vol + 1); break;
    case 0x15: set_vol(d, d->vol - 1); break;
    case 0x16:
        if (len < 3) break;
        t = a[1] << 8 | a[2]; d->dev = a[0];
        if (t >= 1 && t <= (int)cnt(d)) { q[0] = t - 1; interlude(d, q, 1); }
        break;
    case 0x18: if (len >= 1 && a[0] <= 7) { d->mode = a[0]; d->done = 0; } break;
    case 0x19: if (len >= 2) { d->times = (unsigned)(a[0] << 8 | a[1]); d->done = 0; } break;
    case 0x1A: if (len >= 1 && a[0] <= 4) { if (d->eq != a[0]) lg(d, "cocomp3: EQ %u (accepted, not applied)", a[0]); d->eq = a[0]; } break;
    case 0x1B: combination(d, a, len); break;
    case 0x1C: if (d->cb) stop_all(d); break;
    case 0x1F:
        if (len < 2) break;
        t = a[0] << 8 | a[1];
        if (t >= 1 && t <= (int)cnt(d)) { stop_all(d); d->cur = t - 1; }
        break;
    default: break;                                  /* unknown: ignored like the module */
    }
}

/* ------------------------------------------------------------------ DFPlayer Mini (legacy) */
void dy_dfplayer(dy_t *d, const uint8_t *f, unsigned n)
{
    if (!d || (n != 10 && n != 8) || f[0] != 0x7E) return;
    uint8_t c = f[3]; unsigned p = (unsigned)(f[5] << 8 | f[6]), k; int q[QMAX], t; char s[40];
    d->dfp = 1;
    switch (c) {
    case 0x01: case 0x02:
        t = step(d, c == 0x01 ? 1 : -1); manual(d); if (t >= 0) play_idx(d, t, 0); break;
    case 0x03: if (p >= 1 && p <= cnt(d)) { manual(d); play_idx(d, (int)p - 1, 0); } break;
    case 0x04: set_vol(d, d->vol + 1); break;
    case 0x05: set_vol(d, d->vol - 1); break;
    case 0x06: set_vol(d, (int)(p & 0xFF)); break;
    case 0x07: d->eq = (int)(p & 7); break;
    case 0x08: if (p >= 1 && p <= cnt(d)) { manual(d); d->mode = 1; d->times = 0; play_idx(d, (int)p - 1, 0); } break;
    case 0x0A: case 0x16: stop_all(d); break;       /* standby, stop */
    case 0x0C: stop_all(d); dy_reset(d); break;
    case 0x0D: dy_frame(d, (const uint8_t[]){ 0xAA, 0x02, 0x00, 0xAC }, 4); d->dfp = 1; break;
    case 0x0E: d->be.pause(d->ctx); break;
    case 0x0F: case 0x12: case 0x14:
        if (c == 0x0F) snprintf(s, sizeof s, "%02u/%03u*", f[5], f[6]);
        else if (c == 0x12) snprintf(s, sizeof s, "MP3/%04u*", p);
        else snprintf(s, sizeof s, "%02u/%04u*", p >> 12, p & 0xFFF);
        if ((k = resolve_all(d, s, q, 1))) { manual(d); play_idx(d, q[0], 0); }
        break;
    case 0x11: if (p & 1) { d->mode = 0; d->done = 0; if (d->be.state(d->ctx) == 0 && cnt(d)) play_idx(d, d->cur < 0 ? 0 : d->cur, 0); } else stop_all(d); break;
    case 0x13: snprintf(s, sizeof s, "ADVERT/%04u*", p); if ((k = resolve_all(d, s, q, QMAX))) interlude(d, q, k); break;
    case 0x15: if (d->il) interlude_end(d); break;
    case 0x17: snprintf(s, sizeof s, "%02u", p & 0xFF); if ((k = resolve_all(d, s, q, 1))) { manual(d); d->mode = 4; play_idx(d, q[0], 0); } break;
    case 0x18: if (cnt(d)) { manual(d); d->mode = 3; play_idx(d, random_in(d, 0, (int)cnt(d)), 0); } break;
    case 0x19: d->mode = (p & 1) ? 2 : 1; break;
    /* queries */
    case 0x3F: dfp_send(d, 0x3F, d->lib && d->lib->online ? 0x02 : 0x00); break;
    case 0x42: dfp_send(d, 0x42, 0x0200u | (unsigned)d->be.state(d->ctx)); break;
    case 0x43: dfp_send(d, 0x43, (unsigned)d->vol); break;
    case 0x44: dfp_send(d, 0x44, (unsigned)d->eq); break;
    case 0x45: dfp_send(d, 0x45, d->mode == 0 ? 0u : d->mode == 4 ? 1u : d->mode == 1 ? 2u : d->mode == 3 ? 3u : 4u); break;
    case 0x46: dfp_send(d, 0x46, 0x08); break;
    case 0x47: case 0x48: dfp_send(d, c, cnt(d)); break;
    case 0x49: dfp_send(d, 0x49, 0); break;
    case 0x4B: case 0x4C: dfp_send(d, c, d->cur >= 0 ? (unsigned)d->cur + 1 : 0u); break;
    case 0x4D: dfp_send(d, 0x4D, 0); break;
    case 0x4E: snprintf(s, sizeof s, "%02u", p & 0xFF); dfp_send(d, 0x4E, resolve_all(d, s, q, QMAX)); break;
    case 0x4F: dfp_send(d, 0x4F, d->lib ? d->lib->nf : 0); break;
    default: break;                                  /* 09 source, 0B normal, 10 gain, 1A DAC: nothing to do */
    }
    if (f[4] == 1 && c < 0x3F) dfp_send(d, 0x41, 0);  /* feedback requested: ACK */
}

/* ------------------------------------------------------------------ setup */
void dy_reset(dy_t *d)
{
    d->cur = -1; d->mode = DY_MODE_DEFAULT; d->times = d->done = 0; d->vol = DY_VOL_DEFAULT; d->eq = 0; d->dev = 1;
    d->active = d->pend_pause = d->il = d->cb = 0; d->dfp = 0;
}
dy_t *dy_new(const dy_backend_t *be, void *ctx)
{
    dy_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->be = *be; d->ctx = ctx; d->rng = 0x2545F491u;
    dy_reset(d);
    return d;
}
void dy_free(dy_t *d) { if (d) { dy_lib_free(d->lib); free(d); } }
void dy_set_lib(dy_t *d, dy_lib_t *l)
{
    dy_lib_t *old = d->lib;
    int same = old && l && old->n == l->n;
    for (unsigned i = 0; same && i < l->n; i++) same = !strcmp(old->abs[i], l->abs[i]);
    d->lib = l;
    if (same) { dy_lib_free(old); return; }        /* nothing changed: keep interlude/combination */
    if (d->cur >= (int)cnt(d)) d->cur = -1;
    if (d->il && d->il_idx >= (int)cnt(d)) d->il_idx = -1;
    d->il = 0; d->cb = 0;
    dy_lib_free(old);
}
unsigned dy_count(const dy_t *d) { return cnt(d); }
unsigned dy_folders(const dy_t *d) { return d->lib ? d->lib->nf : 0; }
int dy_current(const dy_t *d) { return d->cur + 1; }
const char *dy_file(const dy_t *d, unsigned t) { return d->lib && t >= 1 && t <= d->lib->n ? d->lib->rel[t - 1] : NULL; }
int dy_mode(const dy_t *d) { return d->mode; }
int dy_volume(const dy_t *d) { return d->vol; }
int dy_eq(const dy_t *d) { return d->eq; }
int dy_interlude(const dy_t *d) { return d->il; }
int dy_online(const dy_t *d) { return d->lib && d->lib->online; }
