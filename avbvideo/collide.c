/* Sprite questions for BASIC HIT / WHERE / HITTILE / TILEAT and protocol frame 13 (SPRASK).
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Answers are four signed 16-bit words. Sprite-sprite hits are pixel exact: two sprites touch when
 * a pixel with alpha >= 128 in one covers a pixel with alpha >= 128 in the other, where they are
 * drawn on the canvas (world sprites follow the map scroll, screen-space sprites do not; flips count).
 * Hidden sprites, and sprites whose sheet is not loaded, touch nothing. Tile questions use map
 * coordinates and also work for a hidden sprite (an invisible probe), as long as its sheet is loaded. */
#include "scene.h"
#include "xform.h"
#include <string.h>

enum { ASK_WHERE, ASK_HIT, ASK_HITANY, ASK_HITTILE, ASK_TILEAT };

typedef struct { SDL_Surface *im; SDL_Rect src, dst; int flip; xform t; } placed;   /* dst = covered box */

/* The sprite's cell in its sheet and where scene_frame() draws it. 0 = no sheet / bad cell. */
static int place(const scene *s, int id, placed *p)
{
    SDL_Rect src; SDL_Surface *im=scene_sprite_sheet(s,id,&src);
    if (!im) return 0;
    int w=src.w, h=src.h;
    p->im=im; p->flip=s->sprites[id].flip&3;
    p->src=src;
    p->dst=(SDL_Rect){s->sprites[id].x, s->sprites[id].y, w, h};
    if (s->map_visible && !s->sprites[id].screen_space) {
        SDL_Rect v=(s->view.w>0 && s->view.h>0) ? s->view : (SDL_Rect){0,0,s->w,s->h};
        p->dst.x+=v.x-s->scroll_x; p->dst.y+=v.y-s->scroll_y;
    }
    xform_set(&p->t,p->dst.x,p->dst.y,w,h,s->sprites[id].scale,s->sprites[id].angle);   /* SCALE / ROTATE (CAPS2 4000) */
    p->dst=(SDL_Rect){p->t.x0,p->t.y0,p->t.x1-p->t.x0,p->t.y1-p->t.y0};
    return 1;
}

/* Alpha of the sprite pixel at (u,v) inside its cell, flips applied. */
static int solid(const placed *p, int u, int v)
{
    if (p->flip&1) u=p->src.w-1-u;
    if (p->flip&2) v=p->src.h-1-v;
    const SDL_Surface *im=p->im;
    const uint8_t *px=(const uint8_t*)im->pixels+(size_t)(p->src.y+v)*im->pitch+(size_t)(p->src.x+u)*4;
    if (im->format->format==SDL_PIXELFORMAT_RGBA32) return px[3]>=128;
    uint32_t c; memcpy(&c,px,4);
    uint8_t r,g,b,a; SDL_GetRGBA(c,im->format,&r,&g,&b,&a);
    return a>=128;
}

/* Is the canvas pixel (x,y) a solid pixel of the placed sprite (scale, turn and flips as drawn)? */
static int solid_at(const placed *p, int x, int y)
{
    int u, v;
    return xform_cell(&p->t,x,y,&u,&v) && solid(p,u,v);
}

static int visible_placed(const scene *s, int id, placed *p) { return s->sprites[id].visible && place(s,id,p); }

/* The box of every canvas pixel a scaled / turned sprite covers (any alpha), for "boxes overlap". */
static SDL_Rect drawn_box(const placed *p)
{
    if (!p->t.on) return p->dst;
    int x0=p->t.x1, y0=p->t.y1, x1=p->t.x0, y1=p->t.y0, u, v;
    for (int y=p->t.y0;y<p->t.y1;++y) for (int x=p->t.x0;x<p->t.x1;++x)
        if (xform_cell(&p->t,x,y,&u,&v)) { if (x<x0) x0=x; if (x>=x1) x1=x+1; if (y<y0) y0=y; if (y>=y1) y1=y+1; }
    return x1>x0 ? (SDL_Rect){x0,y0,x1-x0,y1-y0} : (SDL_Rect){0,0,0,0};
}
static int drawn_boxes_meet(const placed *a, const placed *b)
{
    SDL_Rect ra=drawn_box(a), rb=drawn_box(b), r;
    return SDL_IntersectRect(&ra,&rb,&r) ? 1 : 0;
}

/* 2 = pixels touch, 1 = only the boxes overlap, 0 = apart */
static int touch(const placed *a, const placed *b)
{
    SDL_Rect r;
    if (!SDL_IntersectRect(&a->dst,&b->dst,&r)) return 0;
    for (int y=r.y;y<r.y+r.h;++y) for (int x=r.x;x<r.x+r.w;++x)
        if (solid_at(a,x,y) && solid_at(b,x,y)) return 2;
    /* the covered box of a scaled / turned sprite has a safety margin: compare the boxes of the pixels it covers */
    return a->t.on || b->t.on ? drawn_boxes_meet(a,b) : 1;
}

/* The sprite's top-left corner in map pixels. */
static void map_origin(const scene *s, int id, int *mx, int *my)
{
    *mx=s->sprites[id].x; *my=s->sprites[id].y;
    if (s->sprites[id].screen_space) {
        SDL_Rect v=(s->view.w>0 && s->view.h>0) ? s->view : (SDL_Rect){0,0,s->w,s->h};
        *mx+=s->scroll_x-v.x; *my+=s->scroll_y-v.y;
    }
}
static int has_map(const scene *s) { return s->map && s->terrain && s->tile_w>0 && s->tile_h>0 && s->cols>0 && s->rows>0; }
static int floordiv(int a, int b) { return a>=0 ? a/b : -((-a+b-1)/b); }
static int tile_at(const scene *s, int mx, int my)
{
    if (!has_map(s) || mx<0 || my<0) return -1;
    int col=mx/s->tile_w, row=my/s->tile_h;
    if (col>=s->cols || row>=s->rows) return -1;
    return s->map[row*s->cols+col];
}

void scene_ask(const scene *s, unsigned kind, unsigned n, unsigned param, int16_t out[4])
{
    placed a, b;
    out[0]=out[1]=out[2]=out[3]=0;
    n&=255;
    switch (kind) {
    case ASK_WHERE: {
        out[0]=(int16_t)s->sprites[n].x; out[1]=(int16_t)s->sprites[n].y; out[2]=s->sprites[n].frame;
        out[3]=(s->sprites[n].visible?1:0) | (s->sprites[n].move_left||s->sprites[n].path_on?2:0) | (s->sprites[n].anim_speed?4:0)
              | (s->sprites[n].screen_space?8:0) | (s->sheets[s->sprites[n].sheet]?16:0) | (s->sprites[n].path_on?32:0)
              | ((s->sprites[n].scale && s->sprites[n].scale!=16) || s->sprites[n].angle ? 64:0);   /* 64: scaled / turned */
        break;
    }
    case ASK_HIT: {
        unsigned m=param&255;
        if (m==n || !visible_placed(s,(int)n,&a) || !visible_placed(s,(int)m,&b)) break;
        int t=touch(&a,&b);
        out[0]=t==2; out[1]=t>=1;
        break;
    }
    case ASK_HITANY: {
        out[0]=out[2]=-1;
        if (!visible_placed(s,(int)n,&a)) break;
        for (int id=0;id<256;++id) {
            if (id==(int)n || !visible_placed(s,id,&b) || touch(&a,&b)!=2) continue;
            if (!out[1]) out[0]=(int16_t)id;     /* lowest */
            out[2]=(int16_t)id;           /* highest */
            ++out[1];
        }
        break;
    }
    case ASK_HITTILE: case ASK_TILEAT: {
        int mx, my, cx, cy, ok=place(s,(int)n,&a);
        map_origin(s,(int)n,&mx,&my);
        cx=mx+(ok?a.src.w/2:0); cy=my+(ok?a.src.h/2:0);
        int centre=tile_at(s,cx,cy);
        int col=has_map(s)?floordiv(cx,s->tile_w):-1, row=has_map(s)?floordiv(cy,s->tile_h):-1;
        if (kind==ASK_TILEAT) { out[0]=(int16_t)centre; out[1]=(int16_t)col; out[2]=(int16_t)row; break; }
        out[1]=(int16_t)centre; out[2]=(int16_t)col; out[3]=(int16_t)row;
        if (!ok || !has_map(s)) break;
        xform m;   /* the same pixels in map coordinates (scale / turn about the same centre) */
        xform_set(&m,mx,my,a.src.w,a.src.h,s->sprites[n].scale,s->sprites[n].angle);
        for (int y=m.y0;y<m.y1 && !out[0];++y) for (int x=m.x0;x<m.x1;++x) {
            int u, v;
            if (!xform_cell(&m,x,y,&u,&v)) continue;
            int t=tile_at(s,x,y);
            if (t>=0 && (unsigned)t==param && solid(&a,u,v)) { out[0]=1; break; }
        }
        break;
    }
    default: out[0]=-32768; break;
    }
}
