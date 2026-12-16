/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "avbvideo/scene.h"
#include <assert.h>
#include <stdio.h>

static scene s;
#define SEND(...) scene_apply(&s,(const uint8_t[]){__VA_ARGS__})
static uint32_t pixel(int x, int y) {
    SDL_Surface *f=scene_frame(&s);
    return ((uint32_t*)((uint8_t*)f->pixels+y*f->pitch))[x]&0xffffff;
}
int main(void) {
    assert(scene_init(&s,640,360,3,"/nonexistent"));
    s.overview_image=1;
    s.overview_scale=2;
    s.overview_x=128; s.overview_y=32;
    s.cols=s.rows=128;
    s.images[1]=SDL_CreateRGBSurfaceWithFormat(0,640,360,32,SDL_PIXELFORMAT_ARGB8888);
    s.sheets[5]=SDL_CreateRGBSurfaceWithFormat(0,4,2,32,SDL_PIXELFORMAT_ARGB8888);
    assert(s.images[1] && s.sheets[5]);
    s.cell_w[5]=s.cell_h[5]=2;
    SDL_FillRect(s.images[1],NULL,0xff000011);
    SDL_FillRect(s.sheets[5],NULL,0xffff0000);
    SDL_FillRect(s.sheets[5],&(SDL_Rect){2,0,2,2},0xff00ff00);
    SEND(0x40,9,1);
    for (int i=0;i<256;i++) SEND(0x41,6,0xe2,i,5,0,i%128,126+i/128);
    for (int i=0;i<256;i++) {
        assert(!s.sprites[i].visible);
        assert(pixel(128+2*(i%128),284+2*(i/128))==0xff0000);
    }
    SEND(0x41,6,0xe2,255,5,1,0,126);
    assert(pixel(128,284)==0x00ff00 && pixel(382,286)==0x11);
    SEND(0x41,6,0xe2,255,5,0,128,0);
    SEND(0x41,6,0xe2,255,5,2,0,0);
    SEND(0x41,6,0xe2,255,255,0,1,2);
    SEND(0x41,3,0xe2,255,0);
    assert(pixel(128,284)==0x00ff00);
    SEND(0x41,2,0xe2,255);
    assert(pixel(128,284)==0xff0000);
    SEND(0x40,0x11,0,0,128,1,28);
    SEND(0x40,0x10,0,5,1);
    assert(pixel(128,284)==0x00ff00);
    SEND(0x41,2,0xe2,0);
    assert(s.sprites[0].visible && pixel(128,284)==0x00ff00);
    SEND(0x40,0);
    SEND(0x40,9,1);
    assert(pixel(130,284)==0x11);
    for (int i=0;i<256;i++) assert(!s.markers[i].visible);
    /* A synthetic world and HUD anchor. Keep the camera at top left. */
    s.tile_w=s.tile_h=8;
    s.terrain=SDL_CreateRGBSurfaceWithFormat(0,8,8,32,SDL_PIXELFORMAT_ARGB8888);
    s.map=calloc(128*128,sizeof *s.map);
    s.mini.cache=SDL_CreateRGBSurfaceWithFormat(0,128,128,32,SDL_PIXELFORMAT_ARGB8888);
    assert(s.terrain && s.map && s.mini.cache);
    s.mini.x=400; s.mini.y=20; s.mini.anchor=254;
    s.mini.cols=s.mini.rows=128;
    s.mini.view_w=s.mini.view_h=128;
    s.mini.dots[5]=2; s.mini.marker_dots[5]=3;
    s.mini.colors[15]=0xff0088ff; s.mini.colors[0]=0xff00ff88;
    SEND(0x40,0x30,1,0);
    SEND(0x40,0x24,254,1);
    SEND(0x40,0x10,254,5,0);
    SEND(0x41,9,0xe3,17,2,0,2,0,5,0,15);
    assert(pixel(464,84)==0x0088ff);
    SEND(0x41,9,0xe3,17,2,0,2,0,5,1,0);
    SEND(0x40,0x10,17,5,0);
    SEND(0x40,0x11,17,2,0,2,0);
    SEND(0x41,8,0xe3,17,0,0,0,0,5,1);
    SEND(0x41,9,0xe3,17,0,0,0,0,5,1,16);
    SEND(0x41,9,0xe3,17,0,0,0,0,5,2,1);
    assert(pixel(464,84)==0x00ff88 && s.mini.valid);
    SEND(0x41,2,0xe0,1);
    assert(!s.mini.valid && pixel(464,84)==0);
    SEND(0x41,6,0xe2,17,5,0,127,127);
    assert(pixel(527,147)==0xffff48);
    SEND(0x40,0x33,1,0,80,0,80);
    assert(s.mini.valid && pixel(410,30)==0xffffff);
    SEND(0x41,11,0xe1,4,8,128,0,0,0,128,0,0,0);
    assert(!s.mini.valid && pixel(464,84)==0x00ff88);
    SEND(0x41,9,0xe3,17,255,240,0,0,5,0,15);
    assert(s.sprites[17].x==-16 && pixel(464,84)!=0x00ff88);
    SEND(0x40,0);
    assert(!s.markers[17].visible && !s.sprites[17].mini_color && !s.mini.valid);
    scene_free(&s);
    puts("PASS 256 overview markers, overlap, invalid packets, independent sprites and reset");
}
