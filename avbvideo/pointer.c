#include "pointer.h"
#include <sys/socket.h>

void av_pointer_event(int fd,const SDL_Event *e,int ww,int wh,int pw,int ph,
                      SDL_Rect dst,int cw,int ch)
{
    static unsigned char buttons,keys,previous[4]={32,24,0};
    if (fd<0 || ww<1 || wh<1 || dst.w<1 || dst.h<1) return;
    int x,y;
    if (e->type==SDL_KEYDOWN || e->type==SDL_KEYUP) {
        unsigned mask=0, key_mask=0;
        switch (e->key.keysym.sym) {
        case SDLK_u: key_mask=128; break;
        case SDLK_t: key_mask=64; break;
        case SDLK_r: key_mask=32; break;
        case SDLK_s: key_mask=16; break;
        case SDLK_g: key_mask=1; break;
        case SDLK_q: key_mask=2; break;
        case SDLK_y: key_mask=4; break;
        case SDLK_n: key_mask=8; break;
        case SDLK_v: mask=8; break;
        case SDLK_c: mask=2; break;
        case SDLK_b: mask=32; break;
        case SDLK_TAB: mask=64; break;
        case SDLK_ESCAPE: mask=128; break;
        default: return;
        }
        if (e->type==SDL_KEYDOWN) {
            keys |= key_mask;
            buttons |= mask;
            if (mask==8 && (e->key.keysym.mod & KMOD_SHIFT)) buttons |= 16;
        } else {
            keys &= ~key_mask;
            buttons &= ~(mask==8 ? 24 : mask);
        }
        unsigned char packet[]={previous[0],previous[1],buttons,keys};
        if (SDL_memcmp(previous,packet,sizeof packet) && send(fd,packet,sizeof packet,MSG_DONTWAIT)==4)
            SDL_memcpy(previous,packet,sizeof packet);
        return;
    }
    if (e->type==SDL_MOUSEMOTION) {
        x=e->motion.x; y=e->motion.y;
    } else if (e->type==SDL_MOUSEBUTTONDOWN || e->type==SDL_MOUSEBUTTONUP) {
        unsigned mask=e->button.button==SDL_BUTTON_LEFT?1:e->button.button==SDL_BUTTON_RIGHT?4:0;
        if (!mask) return;
        if (e->type==SDL_MOUSEBUTTONDOWN) buttons|=mask; else buttons&=~mask;
        x=e->button.x; y=e->button.y;
    } else if (e->type==SDL_WINDOWEVENT &&
               (e->window.event==SDL_WINDOWEVENT_LEAVE || e->window.event==SDL_WINDOWEVENT_FOCUS_LOST)) {
        /* Release buttons and park in the middle to stop edge scrolling. */
        unsigned char parked[]={32,24,0,0};
        buttons=keys=0;
        SDL_ShowCursor(SDL_ENABLE);
        if (send(fd,parked,sizeof parked,MSG_DONTWAIT)==4) SDL_memcpy(previous,parked,sizeof parked);
        return;
    } else return;
    x=(x*pw/ww-dst.x)*cw/dst.w;
    y=(y*ph/wh-dst.y)*ch/dst.h;
    SDL_ShowCursor(x>=0 && x<512 && y>=0 && y<320 ? SDL_DISABLE : SDL_ENABLE);
    /* Inverse of the CoCo's six-bit Deluxe Color Mouse mapping. */
    int rx=x/10, ry=y*64/450;
    if (x<512 && rx>50) rx=50;
    if (y>=320 && ry<46) ry=46;
    unsigned char packet[]={SDL_clamp(rx,0,63),SDL_clamp(ry,0,63),buttons,keys};
    if (SDL_memcmp(previous,packet,sizeof packet) && send(fd,packet,sizeof packet,MSG_DONTWAIT)==4)
        SDL_memcpy(previous,packet,sizeof packet);
}
