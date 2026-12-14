/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVB_VIEWPORT_H
#define AVB_VIEWPORT_H
#include <SDL.h>

/* Keep rendering and pointer input on the same centred rectangle. */
static inline SDL_Rect avb_viewport(int width, int height, int w, int h, int aspect, int mirror)
{
    SDL_Rect dst={0,0,width,height};
    if (width<=0 || height<=0 || w<=0 || h<=0) return dst;
    if (mirror) aspect=1;
    if (aspect==2) return dst;
    int scale=SDL_min(width/w,height/h);
    if (aspect==0 && scale>=1) {
        dst.w=w*scale;
        dst.h=h*scale;
    } else {
        if (aspect==1) { w=4; h=3; }
        if ((int64_t)width*h>(int64_t)height*w)
            dst.w=SDL_max(1,(int)((int64_t)height*w/h));
        else
            dst.h=SDL_max(1,(int)((int64_t)width*h/w));
    }
    dst.x=(width-dst.w)/2;
    dst.y=(height-dst.h)/2;
    return dst;
}
#endif
