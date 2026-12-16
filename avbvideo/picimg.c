/* Named GET/PUT pictures and sprite-from-picture. SPDX-License-Identifier: GPL-2.0-or-later */
#include "media_limits.h"
#include "scene.h"
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

static void free_slot(avb_picture *p)
{
    free(p->index); free(p->coverage); SDL_FreeSurface(p->rgba);
    memset(p, 0, sizeof *p);
}

void scene_pics_init(scene *s)
{
    memset(s->pics, 0, sizeof s->pics);
    s->draw_pos.x = s->draw_pos.y = 0;
    s->draw_pos.scale = 4; s->draw_pos.angle = 0;
    s->last_get_status = PIC_IO; s->last_get_w = s->last_get_h = 0;
    s->last_get_free = PIC_MAX;
    pic_set_dirs(NULL, NULL);
}

void scene_pics_free(scene *s)
{
    for (int i = 0; i < PIC_MAX; i++) free_slot(&s->pics[i]);
}

static uint8_t nearest(const uint32_t *pal, unsigned n, uint8_t r, uint8_t g, uint8_t b)
{
    int best = 0, bd = 1 << 30;
    for (unsigned i = 0; i < n; i++) {
        int pr = (int)((pal[i] >> 16) & 255), pg = (int)((pal[i] >> 8) & 255), pb = (int)(pal[i] & 255);
        int d = (pr - r) * (pr - r) + (pg - g) * (pg - g) + (pb - b) * (pb - b);
        if (d < bd) { bd = d; best = (int)i; if (!d) break; }
    }
    return (uint8_t)best;
}

static SDL_Surface *rgba_from_indexed(const uint32_t *pal, const uint8_t *ix, const uint8_t *cv, int w, int h)
{
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    if (!s) return NULL;
    for (int y = 0; y < h; y++) {
        uint8_t *row = (uint8_t *)s->pixels + y * s->pitch;
        for (int x = 0; x < w; x++) {
            size_t i = (size_t)y * w + (size_t)x;
            if (!cv[i]) { row[x * 4] = row[x * 4 + 1] = row[x * 4 + 2] = row[x * 4 + 3] = 0; continue; }
            uint32_t c = pal[ix[i]];
            row[x * 4] = (uint8_t)((c >> 16) & 255);
            row[x * 4 + 1] = (uint8_t)((c >> 8) & 255);
            row[x * 4 + 2] = (uint8_t)(c & 255);
            row[x * 4 + 3] = 255;
        }
    }
    return s;
}

static int load_png_indexed(const char *path, const uint32_t *pal, uint8_t **ix, uint8_t **cv, int *w, int *h, SDL_Surface **rgba)
{
    png_image im = { .version = PNG_IMAGE_VERSION };
    if (!avb_regular_media(path,96u*1024*1024)) return 0;
    if (!png_image_begin_read_from_file(&im, path)) return 0;
    if (im.width < 1 || im.height < 1 || im.width > 4096 || im.height > 4096) { png_image_free(&im); return 0; }
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, (int)im.width, (int)im.height, 32, SDL_PIXELFORMAT_RGBA32);
    if (!s) { png_image_free(&im); return 0; }
    im.format = PNG_FORMAT_RGBA;
    int ok = png_image_finish_read(&im, NULL, s->pixels, s->pitch, NULL);
    png_image_free(&im);
    if (!ok) { SDL_FreeSurface(s); return 0; }
    size_t n = (size_t)s->w * (size_t)s->h;
    uint8_t *index = malloc(n), *cov = malloc(n);
    if (!index || !cov) { free(index); free(cov); SDL_FreeSurface(s); return 0; }
    for (int y = 0; y < s->h; y++) {
        const uint8_t *row = (const uint8_t *)s->pixels + y * s->pitch;
        for (int x = 0; x < s->w; x++) {
            const uint8_t *px = row + x * 4;
            size_t i = (size_t)y * s->w + (size_t)x;
            if (px[3] < 128) { index[i] = 0; cov[i] = 0; }
            else { index[i] = nearest(pal, 64, px[0], px[1], px[2]); cov[i] = 255; }
        }
    }
    *ix = index; *cv = cov; *w = s->w; *h = s->h; *rgba = s;
    return 1;
}

static int name_eq(const avb_picture *p, const char *name)
{
    return p->name[0] && !strcmp(p->name, name);
}

static int find_cached(scene *s, const char *name)
{
    for (int i = 0; i < PIC_MAX; i++) if (name_eq(&s->pics[i], name)) return i;
    return -1;
}

static int used_by_sprite(const scene *s, int slot)
{
    unsigned id = (unsigned)(slot + 1);
    for (int i = 0; i < 256; i++) if (s->sprites[i].pic == id) return 1;
    return 0;
}

static int evict_or_free(scene *s)
{
    for (int i = 0; i < PIC_MAX; i++) if (!s->pics[i].name[0]) return i;
    for (int i = 0; i < PIC_MAX; i++) if (!used_by_sprite(s, i)) { free_slot(&s->pics[i]); return i; }
    return -1;
}

static int load_into(scene *s, const char *name)
{
    int i = find_cached(s, name);
    if (i >= 0) return i;
    char path[512]; int from = 0;
    if (!pic_find(name, path, &from)) return -1;
    int slot = evict_or_free(s);
    if (slot < 0) return -1;
    avb_picture *p = &s->pics[slot];
    if (!load_png_indexed(path, s->pal, &p->index, &p->coverage, &p->w, &p->h, &p->rgba)) return -1;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->from_game = from;
    return slot;
}

int scene_sprite_cell(const scene *s, int id, int *w, int *h)
{
    unsigned p = s->sprites[id].pic;
    if (p >= 1 && p <= PIC_MAX && s->pics[p - 1].rgba) {
        *w = s->pics[p - 1].w; *h = s->pics[p - 1].h; return 1;
    }
    int sheet = s->sprites[id].sheet;
    if (!s->sheets[sheet] || s->cell_w[sheet] <= 0 || s->cell_h[sheet] <= 0) return 0;
    *w = s->cell_w[sheet]; *h = s->cell_h[sheet]; return 1;
}

SDL_Surface *scene_sprite_sheet(const scene *s, int id, SDL_Rect *src)
{
    unsigned p = s->sprites[id].pic;
    if (p >= 1 && p <= PIC_MAX && s->pics[p - 1].rgba) {
        *src = (SDL_Rect){ 0, 0, s->pics[p - 1].w, s->pics[p - 1].h };
        return s->pics[p - 1].rgba;
    }
    return scene_sheet_frame(s, s->sprites[id].sheet, s->sprites[id].frame, src);
}

SDL_Surface *scene_sheet_frame(const scene *s, uint8_t sheet, uint8_t frame, SDL_Rect *src)
{
    SDL_Surface *im = s->sheets[sheet];
    if (!im) return NULL;
    int w = s->cell_w[sheet], h = s->cell_h[sheet];
    if (w <= 0 || h <= 0 || im->w < w) return NULL;
    int columns = im->w / w;
    *src = (SDL_Rect){ frame % columns * w, frame / columns * h, w, h };
    if (src->y + h > im->h) return NULL;
    return im;
}

int scene_pic_get(scene *s, const char *name, int x1, int y1, int x2, int y2)
{
    uint8_t *ix = NULL, *cv = NULL; int w = 0, h = 0;
    s->last_get_w = s->last_get_h = 0;
    s->last_get_free = pic_free_slots();
    if (!pic_valid_name((const uint8_t *)name, (unsigned)strlen(name))) {
        s->last_get_status = PIC_BADNAME; return PIC_BADNAME;
    }
    char nm[PIC_NAME_MAX + 1];
    pic_upper_name(nm, (const uint8_t *)name, (unsigned)strlen(name));
    if (!avbv_get_rect(&s->draw, x1, y1, x2, y2, &ix, &cv, &w, &h)) {
        s->last_get_status = PIC_BADRECT; return PIC_BADRECT;
    }
    int exists = 0; char dummy[512]; int from = 0;
    exists = pic_find(nm, dummy, &from);
    if (!exists && pic_count() >= PIC_MAX) {
        free(ix); free(cv); s->last_get_status = PIC_FULL; return PIC_FULL;
    }
    char path[512];
    int st = pic_write_path(nm, path);
    if (st) { free(ix); free(cv); s->last_get_status = st; return st; }
    SDL_Surface *rgba = rgba_from_indexed(s->pal, ix, cv, w, h);
    if (!rgba || !save_png(path, rgba)) {
        if (rgba) SDL_FreeSurface(rgba);
        free(ix); free(cv);
        s->last_get_status = PIC_IO; return PIC_IO;
    }
    int slot = find_cached(s, nm);
    if (slot < 0) slot = evict_or_free(s);
    if (slot < 0) { SDL_FreeSurface(rgba); free(ix); free(cv); s->last_get_status = PIC_FULL; return PIC_FULL; }
    if (s->pics[slot].name[0]) free_slot(&s->pics[slot]);
    avb_picture *p = &s->pics[slot];
    snprintf(p->name, sizeof p->name, "%s", nm);
    p->index = ix; p->coverage = cv; p->w = w; p->h = h; p->rgba = rgba;
    p->from_game = pic_game()[0] ? 1 : 0;
    /* Refresh any sprite already bound to this name. */
    unsigned id = (unsigned)(slot + 1);
    for (int i = 0; i < 256; i++) if (s->sprites[i].pic) {
        /* re-bind by name later if we evicted? bindings use slot numbers: if we reused a slot, ok. */
        (void)id;
    }
    for (int i = 0; i < 256; i++) {
        unsigned sp = s->sprites[i].pic;
        if (sp >= 1 && sp <= PIC_MAX && name_eq(&s->pics[sp - 1], nm)) s->sprites[i].pic = (uint8_t)(slot + 1);
    }
    s->last_get_status = PIC_OK;
    s->last_get_w = w; s->last_get_h = h;
    s->last_get_free = pic_free_slots();
    s->dirty = 1;
    return PIC_OK;
}

int scene_pic_put(scene *s, const char *name, int x, int y, int clip, int x2, int y2, int action)
{
    char nm[PIC_NAME_MAX + 1];
    if (!pic_valid_name((const uint8_t *)name, (unsigned)strlen(name))) return PIC_BADNAME;
    pic_upper_name(nm, (const uint8_t *)name, (unsigned)strlen(name));
    int slot = load_into(s, nm);
    if (slot < 0) return PIC_NOTFOUND;
    avb_picture *p = &s->pics[slot];
    if (action < 0 || action > 4) action = AVB_PUT_PSET;
    avbv_put(&s->draw, x, y, clip, x2, y2, p->index, p->coverage, p->w, p->h, action);
    s->dirty = 1;
    return PIC_OK;
}

int scene_pic_bind(scene *s, unsigned sprite, const char *name)
{
    char nm[PIC_NAME_MAX + 1];
    if (sprite > 255) return PIC_BADNAME;
    if (!pic_valid_name((const uint8_t *)name, (unsigned)strlen(name))) return PIC_BADNAME;
    pic_upper_name(nm, (const uint8_t *)name, (unsigned)strlen(name));
    int slot = load_into(s, nm);
    if (slot < 0) { s->sprites[sprite].pic = 0; s->sprites[sprite].visible = 0; return PIC_NOTFOUND; }
    s->sprites[sprite].pic = (uint8_t)(slot + 1);
    s->sprites[sprite].visible = 1;
    s->sprites[sprite].anim_speed = 0; /* a picture is one frame */
    s->dirty = 1;
    return PIC_OK;
}

int scene_pic_kill(scene *s, const char *name)
{
    char nm[PIC_NAME_MAX + 1];
    if (!pic_valid_name((const uint8_t *)name, (unsigned)strlen(name))) return PIC_BADNAME;
    pic_upper_name(nm, (const uint8_t *)name, (unsigned)strlen(name));
    int slot = find_cached(s, nm);
    if (slot >= 0) {
        unsigned id = (unsigned)(slot + 1);
        for (int i = 0; i < 256; i++) if (s->sprites[i].pic == id) {
            s->sprites[i].pic = 0; s->sprites[i].visible = 0;
        }
        free_slot(&s->pics[slot]);
        s->dirty = 1;
    }
    return PIC_OK;
}

void scene_pic_set_game(scene *s, const char *game)
{
    pic_set_game(game);
    for (int i = 0; i < PIC_MAX; i++) {
        unsigned id = (unsigned)(i + 1);
        for (int k = 0; k < 256; k++) if (s->sprites[k].pic == id) { s->sprites[k].pic = 0; s->sprites[k].visible = 0; }
        free_slot(&s->pics[i]);
    }
    s->dirty = 1;
}
