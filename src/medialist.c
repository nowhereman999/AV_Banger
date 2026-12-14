/* Media folder browser (MOVIES / MUSICS / SONGS) skipping macOS dotfiles.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "medialist.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ML_MAX_ITEMS 256
#define ML_LABEL_MAX 13

typedef struct {
    unsigned num;
    char label[ML_LABEL_MAX + 1];
    char raw[128];
} ml_item;

static int has_ext(const char *s, const char *const *exts, unsigned n)
{
    size_t L = strlen(s);
    for (unsigned i = 0; i < n; ++i) {
        size_t e = strlen(exts[i]);
        if (L > e && !strcasecmp(s + L - e, exts[i])) return (int)e;
    }
    return 0;
}

static int ext_len_for(unsigned kind, const char *name)
{
    static const char *const m_exts[] = { ".mp4", ".mkv", ".mov", ".avi", ".webm", ".m4v", ".mpg", ".mpeg", ".ogv", ".ts" };
    static const char *const a_exts[] = { ".mp3", ".wav", ".ogg", ".flac", ".m4a", ".aac" };
    static const char *const s_exts[] = { ".mid" };
    if (kind == MEDIALIST_MOVIES) return has_ext(name, m_exts, sizeof m_exts / sizeof m_exts[0]);
    if (kind == MEDIALIST_MUSIC)  return has_ext(name, a_exts, sizeof a_exts / sizeof a_exts[0]);
    if (kind == MEDIALIST_SONGS)  return has_ext(name, s_exts, sizeof s_exts / sizeof s_exts[0]);
    return 0;
}

static const char *dir_for(unsigned kind)
{
    const char *e = NULL;
    if (kind == MEDIALIST_MOVIES) { e = getenv("AVB_MOVIE_DIR"); return (e && *e) ? e : "/sbdata/movies"; }
    if (kind == MEDIALIST_MUSIC)  { e = getenv("AVB_MUSIC_DIR"); return (e && *e) ? e : "/sbdata/music"; }
    if (kind == MEDIALIST_SONGS)  { e = getenv("AVB_SONGS_DIR"); return (e && *e) ? e : "/sbdata/songs"; }
    return NULL;
}

static int cmp_item(const void *a, const void *b)
{
    const ml_item *x = (const ml_item *)a, *y = (const ml_item *)b;
    if (x->num != y->num) return x->num < y->num ? -1 : 1;
    return strcmp(x->raw, y->raw);
}

static void make_label(const char *after_num, int ext_len, char out[ML_LABEL_MAX + 1])
{
    const char *p = after_num;
    while (*p == '-' || *p == '_' || *p == ' ') p++;
    size_t L = strlen(p);
    if ((int)L > ext_len) L -= (size_t)ext_len;
    else L = 0;
    unsigned k = 0;
    for (size_t i = 0; i < L && k < ML_LABEL_MAX; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32);
        if (c < 32 || c > 95) c = ' ';
        out[k++] = (char)c;
    }
    out[k] = 0;
}

static void put16(uint8_t *p, unsigned v)
{
    if (v > 32767u) v = 32767u;
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

unsigned medialist_query(unsigned kind, unsigned index, uint8_t *out, unsigned outmax)
{
    const char *dir = dir_for(kind);
    ml_item items[ML_MAX_ITEMS];
    unsigned count = 0;

    if (dir) {
        DIR *dp = opendir(dir);
        if (dp) {
            for (struct dirent *e; (e = readdir(dp)) && count < ML_MAX_ITEMS; ) {
                const char *s = e->d_name;
                if (s[0] == '.' || !isdigit((unsigned char)s[0])) continue;
                int el = ext_len_for(kind, s);
                if (!el) continue;
                char *end = NULL;
                unsigned long num = strtoul(s, &end, 10);
                if (!end || end == s || num == 0 || num > 9999) continue;
                if (*end != '.' && *end != '-' && *end != '_' && *end != ' ') continue;
                items[count].num = (unsigned)num;
                snprintf(items[count].raw, sizeof items[count].raw, "%.*s",
                         (int)sizeof items[count].raw - 1, s);
                make_label(end, el, items[count].label);
                count++;
            }
            closedir(dp);
        }
    }
    if (count > 1) qsort(items, count, sizeof items[0], cmp_item);

    if (index == 0) {
        if (outmax < 8) return 0;
        memset(out, 0, 8);
        put16(out + 0, 0);
        put16(out + 2, count);
        put16(out + 4, count ? items[0].num : 0);
        put16(out + 6, count ? items[count - 1].num : 0);
        return 8;
    }
    if (outmax < 32) return 0;
    memset(out, 0, 32);
    if (index > count) {
        put16(out + 0, 1); /* out of range */
        return 32;
    }
    const ml_item *it = &items[index - 1];
    unsigned L = (unsigned)strlen(it->label);
    put16(out + 0, 0);
    put16(out + 2, it->num);
    put16(out + 4, L);
    for (unsigned k = 0; k < L && k < ML_LABEL_MAX; ++k)
        put16(out + 6 + 2 * k, (unsigned char)it->label[k]);
    return 32;
}
