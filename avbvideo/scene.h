/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVB_SCENE_H
#define AVB_SCENE_H
#include "vdraw.h"
#include "../src/pic.h"
#include <SDL.h>
#define AVB_MODE_COUNT 13
#define WELCOME_USB_ROW 9  /* status, adapter, optional second adapter or driver hint */
#define AVB_PATH_MAX 63   /* points per path: a 41 block holds 63 x 4 bytes */
typedef struct { int x,y,w,h, col,row; } text_window;
typedef struct { int defined,x,y,digits,flags,value; } number_slot;
typedef struct { int defined,x,y,w,h,fg,bg,value; } bar_slot;
typedef struct { char name[PIC_NAME_MAX+1]; int w,h,from_game; uint8_t *index,*coverage; SDL_Surface *rgba; } avb_picture;
typedef struct {
    unsigned welcome_end; /* first row after USB section */
    uint32_t welcome_color; /* RGB mask for adapter lines, zero in normal mirror */
    uint8_t mirror_on, mirror_cells[512], mirror_rendered[512], mirror_valid, transparent_bg;
    SDL_Surface *mirror_frame;
    int aspect, text_scale;
    int mode,native_w,native_h,w,h,bank_mode,bank,load,bg,border,image,font,fg,paper,window;
    struct {
        int x,y,x16,y16,mx16,my16,tx16,ty16;
        unsigned move_total,move_left;
        uint8_t sheet,frame,visible,screen_space,flip,z;
        uint32_t mini_color; /* zero selects the bank default */
        uint8_t anim_first,anim_last,anim_speed,anim_mode,anim_timer,anim_dir;
        uint8_t path_on,path_id,path_speed,path_mode,path_i; int8_t path_dir; /* SPRPATH */
        uint8_t scale,angle;   /* SPRSCALE (41 03 84 n s: 16ths, 0 = 16) / SPRROT (41 03 85 n a: 256ths of a turn), CAPS2 4000 */
        uint8_t pic;           /* 0 = sheet/frame, 1-32 = pics[pic-1] (GET picture as a sprite) */
    } sprites[256];
    int16_t path_x[256][AVB_PATH_MAX], path_y[256][AVB_PATH_MAX]; /* PATHDEF (41 len 83 id pts) */
    uint8_t path_n[256];
    int fade_from,fade_to,fade_white;          /* FADE: level 0 (clear) - 255 (all black/white) */
    unsigned fade_total,fade_left;
    uint8_t tint_r,tint_g,tint_b,tint_a;       /* TINT r g b amount (0 = off) */
    int depth_first, depth_count;
    SDL_Surface *sheets[256];
    int cell_w[256],cell_h[256];
    SDL_Surface *terrain;
    uint16_t *map,*initial_map;
    SDL_Surface *overview_tiles;
    int overview_image,overview_x,overview_y,overview_scale;
    /* Optional cached overview inset, composited just above a HUD sprite. */
    struct {
        SDL_Surface *cache;
        int anchor,x,y,cols,rows,view_w,view_h,valid;
        uint32_t colors[16];
        uint8_t marker_color[256]; /* palette index + 1, zero keeps the default */
        uint8_t marker_dots[256]; /* explicit tile markers, independent of sprites */
        uint8_t dots[256];  /* world sprite sheet -> marker size, 0 = none */
    } mini;
    /* Tile-anchored overview annotations, independent of sprite state. */
    struct { uint8_t visible, sheet, frame, x, y; } markers[256];
    int cols,rows,tile_w,tile_h,scroll_x,scroll_y,map_visible;
    SDL_Rect view;           /* bank `view 1 x y w h`; empty = the whole canvas */
    int scroll_fx,scroll_fy; /* SCROLLV 1/16-pixel remainders */
    int scroll_vx,scroll_vy; /* SCROLLV: 1/16 px per tick (signed) */
    int glide_x0,glide_y0,glide_x1,glide_y1;
    unsigned glide_total,glide_left; /* SCROLLTO glide */
    int camera,camera_dz;
    int map_pending;         /* MAP 0 arrived while a BANK was loading: show the new bank's map */    /* CAMERA: followed sprite + 1 (0 = off), dead zone in pixels */
    int terrain_fog;
    uint8_t sight[128*128/8], explored[128*128/8];
    uint8_t layers;
    uint32_t pal[256], bank_pal[256];
    SDL_Surface *images[256], *frame;
    uint8_t *image_colors[256]; /* PNG palettes as loaded, for VRESET */
    uint8_t *image_indices[256]; /* original palette indices for PAL edits */
    uint8_t glyph[128][8], bank_glyph[256][128][32];
    uint8_t font_w[256],font_h[256]; /* BDF banks up to 8x32 */
    avbv_draw draw,text;
    text_window windows[8];
    number_slot numbers[16];
    bar_slot bars[16];
    avb_picture pics[PIC_MAX];
    avbv_draw_pos draw_pos;
    int last_get_status, last_get_w, last_get_h, last_get_free;
    const char *bank_dir;
    unsigned vsync_period;
    int dirty, bank_ready;
} scene;
int scene_init(scene *s, int native_w,int native_h,int mode,const char *dir);
void scene_free(scene *s);
scene *read_bank(const char *dir, int mode, unsigned id);
void install_bank(scene *s, scene *bank);
void discard_bank(scene *bank);
void scene_mode(scene *s,int mode);
void scene_palette(uint32_t *pal);
void scene_apply(scene *s,const uint8_t *cmd);
void scene_tick(scene *s);
int scene_fade_level(const scene *s);   /* current FADE level 0-255 */
/* collide.c: sprite question kind 0-4 (WHERE, HIT pair, HIT any, HITTILE, TILEAT) -> four words */
void scene_ask(const scene *s, unsigned kind, unsigned n, unsigned param, int16_t out[4]);
SDL_Surface *scene_frame(scene *s);
int save_png(const char *path,SDL_Surface *surf);
void scene_pics_init(scene *s);
void scene_pics_free(scene *s);
int  scene_pic_get(scene *s, const char *name, int x1, int y1, int x2, int y2);
int  scene_pic_put(scene *s, const char *name, int x, int y, int clip, int x2, int y2, int action);
int  scene_pic_bind(scene *s, unsigned sprite, const char *name);
int  scene_pic_kill(scene *s, const char *name);
void scene_pic_set_game(scene *s, const char *game);
int  scene_sprite_cell(const scene *s, int id, int *w, int *h);
SDL_Surface *scene_sheet_frame(const scene *s, uint8_t sheet, uint8_t frame, SDL_Rect *src);
SDL_Surface *scene_sprite_sheet(const scene *s, int id, SDL_Rect *src);
#endif
