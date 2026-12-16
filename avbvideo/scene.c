#include "../src/mirror3_wire.h"
/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "scene.h"
#include "terminal_font.h"
#include "xform.h"
#include "../src/vproto.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Original compact bitmap alphabet for the demo (hex digits encode four ink pixels per row). */
static void builtin(scene *s)
{
    const char *letters[]={"699F999","E99E99E","6988896","E99999E","F88E88F","F88E888",
        "698B996","999F999","E44444E","7111196","9ACECA9","888888F","9FF9999","9DDDBB9",
        "6999996","E99E888","69999A5","E99EA99","6986196","F222222","9999996","9999966",
        "9999FF9","9966699","9996222","F12488F"};
    const char *lower[]={"0006979","888E99E","0007887","1117997","0006F87","3464E44",
        "0079716","888E999","2022222","1011196","888ACAA","4444443","000EF99",
        "000E999","0006996","00E9E88","0079711","000E888","000786E","044E443",
        "0009997","0009996","00099F6","0009669","0099716","000F24F"};
    const char *digits[]={"6999996","2622227","691248F","E11611E","99F1111","F88E11E","688E996","F112244","6996996","6997116"};
    for (unsigned ch=0;ch<128;++ch) {
        const char *rows="6912202";
        if (ch>='A'&&ch<='Z') rows=letters[ch-'A'];
        if (ch>='a'&&ch<='z') rows=lower[ch-'a'];
        if (ch>='0'&&ch<='9') rows=digits[ch-'0'];
        switch(ch) {
        case ' ': rows="0000000";break; case '-':rows="000F000";break;
        case '.': rows="0000002";break; case ':':rows="0020020";break;
        case '!': rows="2222202";break; case '/':rows="1122448";break;
        case ',': rows="0000024";break; case '+':rows="0027200";break;
        case '=': rows="00F0F00";break;
        case '"':rows="5500000";break; case 39:rows="2200000";break;
        case '#':rows="5F55F50";break; case '$':rows="27AC52E";break;
        case '%':rows="9152490";break; case '&':rows="4A4A956";break;
        case '(':rows="2444442";break; case ')':rows="4222224";break;
        case '*':rows="006F600";break; case ';':rows="0020024";break;
        case '<':rows="0124210";break; case '>':rows="0842480";break;
        case '@':rows="699BBA7";break; case '[':rows="6444446";break;
        case 92:rows="8844221";break; case ']':rows="6222226";break;
        case '^':rows="2690000";break; case '_':rows="000000F";break;
        case 96:rows="4200000";break; case '{':rows="3224223";break;
        case '|':rows="2222222";break; case '}':rows="C44244C";break;
        case '~':rows="0005A00";break;
        }
        for (int y=0;y<7;++y) s->glyph[ch][y]=(rows[y]<='9'?rows[y]-'0':rows[y]-'A'+10)<<2;
    }
}
static int signed_word(const uint8_t *p) { int n=p[0]*256+p[1]; return n<32768?n:n-65536; }
static void sprite_xy(scene *s,unsigned id,int x,int y)
{
    s->sprites[id].x=x; s->sprites[id].y=y;
    s->sprites[id].x16=x*16; s->sprites[id].y16=y*16;
    s->sprites[id].move_left=0; s->sprites[id].path_on=0;
}

/* SPRPATH: next waypoint; 0 when a once-path is finished. */
static int path_advance(scene *s,unsigned id)
{
    int n=s->path_n[s->sprites[id].path_id], i=s->sprites[id].path_i;
    switch (s->sprites[id].path_mode) {
    case 1: i=(i+1)%n; break;                                   /* loop: back to the first point */
    case 2:                                                     /* ping-pong */
        if (n<2) return 0;
        if (i+s->sprites[id].path_dir<0 || i+s->sprites[id].path_dir>=n) s->sprites[id].path_dir=(int8_t)-s->sprites[id].path_dir;
        i+=s->sprites[id].path_dir; break;
    default: if (i+1>=n) return 0; ++i; break;                  /* once: stop at the last point */
    }
    s->sprites[id].path_i=(uint8_t)i;
    return 1;
}

/* Move sprite id speed/16 px along its path this tick (corners are taken inside the same tick). */
static void path_tick(scene *s,unsigned id)
{
    int left=s->sprites[id].path_speed, guard=2*AVB_PATH_MAX+2;
    uint8_t p=s->sprites[id].path_id;
    if (!s->path_n[p]) { s->sprites[id].path_on=0; return; }
    while (left>0 && guard-->0) {
        if (s->sprites[id].path_i>=s->path_n[p]) s->sprites[id].path_i=0;
        int tx=s->path_x[p][s->sprites[id].path_i]*16, ty=s->path_y[p][s->sprites[id].path_i]*16;
        double dx=tx-s->sprites[id].x16, dy=ty-s->sprites[id].y16, d=sqrt(dx*dx+dy*dy);
        if (d<=left) {
            s->sprites[id].x16=tx; s->sprites[id].y16=ty; left-=(int)d;
            if (!path_advance(s,id)) { s->sprites[id].path_on=0; break; }
        } else {
            s->sprites[id].x16+=(int)lround(dx*left/d); s->sprites[id].y16+=(int)lround(dy*left/d);
            left=0;
        }
    }
    s->sprites[id].x=s->sprites[id].x16/16; s->sprites[id].y=s->sprites[id].y16/16;
    s->dirty=1;
}

int scene_fade_level(const scene *s)
{
    if (!s->fade_total || !s->fade_left) return s->fade_to;
    unsigned done=s->fade_total-s->fade_left;
    return s->fade_from+(int)((int64_t)(s->fade_to-s->fade_from)*(int)done/(int)s->fade_total);
}

/* TINT then FADE over the finished canvas. */
static void screen_fx(scene *s)
{
    int fade=scene_fade_level(s), tint=s->tint_a;
    if (!fade && !tint) return;
    unsigned fv=s->fade_white?255:0;
    for (int j=0;j<s->h;++j) {
        uint32_t *px=(uint32_t*)((uint8_t*)s->frame->pixels+j*s->frame->pitch);
        for (int i=0;i<s->w;++i) {
            unsigned r=(px[i]>>16)&255, g=(px[i]>>8)&255, b=px[i]&255;
            if (tint) { r+=((int)s->tint_r-(int)r)*tint/255; g+=((int)s->tint_g-(int)g)*tint/255; b+=((int)s->tint_b-(int)b)*tint/255; }
            if (fade) { r+=((int)fv-(int)r)*fade/255; g+=((int)fv-(int)g)*fade/255; b+=((int)fv-(int)b)*fade/255; }
            px[i]=0xff000000u|(r<<16)|(g<<8)|b;
        }
    }
}
static void blit_flipped(SDL_Surface *im,SDL_Rect *src,SDL_Surface *dst,SDL_Rect *dest,int flip)
{
    if (!flip) { SDL_BlitSurface(im,src,dst,dest); return; }
    SDL_Surface *tmp=SDL_CreateRGBSurfaceWithFormat(0,src->w,src->h,32,SDL_PIXELFORMAT_ARGB8888);
    if (!tmp) return;
    SDL_SetSurfaceBlendMode(tmp,SDL_BLENDMODE_NONE);
    SDL_BlitSurface(im,src,tmp,NULL);
    if (SDL_LockSurface(tmp)==0) {
        uint8_t *px=tmp->pixels; int w=src->w,h=src->h,pitch=tmp->pitch;
        if (flip&1) for (int y=0;y<h;++y) {
            uint32_t *row=(uint32_t*)(px+y*pitch);
            for (int x=0;x<w/2;++x) { uint32_t t=row[x]; row[x]=row[w-1-x]; row[w-1-x]=t; }
        }
        if (flip&2) for (int y=0;y<h/2;++y) {
            uint8_t *a=px+y*pitch,*b=px+(h-1-y)*pitch;
            for (int i=0;i<w*4;++i) { uint8_t t=a[i]; a[i]=b[i]; b[i]=t; }
        }
        SDL_UnlockSurface(tmp);
    }
    SDL_SetSurfaceBlendMode(tmp,SDL_BLENDMODE_BLEND);
    SDL_BlitSurface(tmp,NULL,dst,dest);
    SDL_FreeSurface(tmp);
}
/* A scaled / turned sprite (xform.h): nearest pixel, alpha blended like SDL_BLENDMODE_BLEND, inside the clip. */
static void blit_xform(SDL_Surface *im,const SDL_Rect *src,SDL_Surface *dst,int x,int y,int flip,unsigned scale,unsigned angle)
{
    xform t; xform_set(&t,x,y,src->w,src->h,scale,angle);
    SDL_Rect clip; SDL_GetClipRect(dst,&clip);
    int x0=SDL_max(t.x0,clip.x), y0=SDL_max(t.y0,clip.y), x1=SDL_min(t.x1,clip.x+clip.w), y1=SDL_min(t.y1,clip.y+clip.h);
    for (int py=y0;py<y1;++py) {
        uint32_t *row=(uint32_t*)((uint8_t*)dst->pixels+(size_t)py*dst->pitch);
        for (int px=x0;px<x1;++px) {
            int u,v;
            if (!xform_cell(&t,px,py,&u,&v)) continue;
            if (flip&1) u=src->w-1-u;
            if (flip&2) v=src->h-1-v;
            const uint8_t *p=(const uint8_t*)im->pixels+(size_t)(src->y+v)*im->pitch+(size_t)(src->x+u)*4;
            uint8_t r,g,b,a;
            if (im->format->format==SDL_PIXELFORMAT_RGBA32) { r=p[0]; g=p[1]; b=p[2]; a=p[3]; }
            else { uint32_t c; memcpy(&c,p,4); SDL_GetRGBA(c,im->format,&r,&g,&b,&a); }
            if (!a) continue;
            uint32_t d=row[px];
            if (a<255) {
                unsigned dr=(d>>16)&255, dg=(d>>8)&255, db=d&255;
                r=(uint8_t)((r*a+dr*(255-a)+127)/255); g=(uint8_t)((g*a+dg*(255-a)+127)/255); b=(uint8_t)((b*a+db*(255-a)+127)/255);
            }
            row[px]=0xff000000u|(uint32_t)r<<16|(uint32_t)g<<8|b;
        }
    }
}
static void draw_minimap(scene *s);
static void draw_sprite(scene *s,SDL_Surface *im,SDL_Rect *src,SDL_Rect *dst,int id)
{
    if ((s->sprites[id].scale && s->sprites[id].scale!=16) || s->sprites[id].angle)
        blit_xform(im,src,s->frame,dst->x,dst->y,s->sprites[id].flip,s->sprites[id].scale,s->sprites[id].angle);
    else blit_flipped(im,src,s->frame,dst,s->sprites[id].flip);
    if (s->mini.cache && s->map_visible && id==s->mini.anchor) draw_minimap(s);
}
/* The map's window on the canvas: the bank's `view 1` rectangle, or the whole canvas without one. */
static SDL_Rect map_view(const scene *s)
{
    if (s->view.w>0 && s->view.h>0) return s->view;
    return (SDL_Rect){0,0,s->w,s->h};
}
/* CAMERA: keep the followed sprite's centre within dz pixels of the view centre, inside the map. */
static void camera_follow(scene *s)
{
    int id=s->camera-1, cw=0, ch=0;
    SDL_Rect v=map_view(s);
    if (!scene_sprite_cell(s,id,&cw,&ch)) { cw=0; ch=0; }
    int px=s->sprites[id].x+cw/2, py=s->sprites[id].y+ch/2;
    int dz=s->camera_dz, nx=s->scroll_x, ny=s->scroll_y;
    int sx=px-nx, sy=py-ny, cx=v.w/2, cy=v.h/2;
    if (sx<cx-dz) nx=px-(cx-dz); else if (sx>cx+dz) nx=px-(cx+dz);
    if (sy<cy-dz) ny=py-(cy-dz); else if (sy>cy+dz) ny=py-(cy+dz);
    int mx=s->cols*s->tile_w-v.w, my=s->rows*s->tile_h-v.h;
    if (nx>mx) nx=mx;
    if (ny>my) ny=my;
    if (nx<0) nx=0;
    if (ny<0) ny=0;
    if (nx!=s->scroll_x || ny!=s->scroll_y) { s->scroll_x=nx; s->scroll_y=ny; s->dirty=1; }
}
static void scroll_tick(scene *s)
{
    if (s->camera && s->map && s->terrain && s->tile_w>0 && s->tile_h>0) { camera_follow(s); return; }
    if (s->glide_left) {
        unsigned done=s->glide_total-s->glide_left+1;
        if (done>=s->glide_total) { s->scroll_x=s->glide_x1; s->scroll_y=s->glide_y1; s->glide_left=0; }
        else {
            s->scroll_x=s->glide_x0+(int)((int64_t)(s->glide_x1-s->glide_x0)*done/s->glide_total);
            s->scroll_y=s->glide_y0+(int)((int64_t)(s->glide_y1-s->glide_y0)*done/s->glide_total);
            s->glide_left--;
        }
        s->dirty=1;
    }
    if (s->scroll_vx || s->scroll_vy) {
        s->scroll_fx+=s->scroll_vx; s->scroll_fy+=s->scroll_vy;
        int dx=s->scroll_fx/16, dy=s->scroll_fy/16;
        s->scroll_fx-=dx*16; s->scroll_fy-=dy*16;
        if (dx || dy) { s->scroll_x+=dx; s->scroll_y+=dy; s->dirty=1; }
    }
}
void scene_tick(scene *s)
{
    if (s->fade_left) { --s->fade_left; s->dirty=1; }
    for (int id=0;id<256;++id) {
        if (s->sprites[id].path_on) path_tick(s,(unsigned)id);
        if (s->sprites[id].move_left) {
            unsigned done=s->sprites[id].move_total-s->sprites[id].move_left+1;
            if (done>=s->sprites[id].move_total) {
                s->sprites[id].x16=s->sprites[id].tx16;
                s->sprites[id].y16=s->sprites[id].ty16;
                s->sprites[id].move_left=0;
            } else {
                s->sprites[id].x16=s->sprites[id].mx16+(int)(((int64_t)(s->sprites[id].tx16-s->sprites[id].mx16)*done)/s->sprites[id].move_total);
                s->sprites[id].y16=s->sprites[id].my16+(int)(((int64_t)(s->sprites[id].ty16-s->sprites[id].my16)*done)/s->sprites[id].move_total);
                s->sprites[id].move_left--;
            }
            s->sprites[id].x=s->sprites[id].x16/16;
            s->sprites[id].y=s->sprites[id].y16/16;
            s->dirty=1;
        }
        if (s->sprites[id].anim_speed) {
            ++s->sprites[id].anim_timer;
            if (s->sprites[id].anim_timer>=s->sprites[id].anim_speed) {
                s->sprites[id].anim_timer=0;
                int dir=s->sprites[id].anim_dir? (int8_t)s->sprites[id].anim_dir:1;
                int frame=s->sprites[id].frame+dir;
                uint8_t first=s->sprites[id].anim_first,last=s->sprites[id].anim_last,mode=s->sprites[id].anim_mode;
                if (first>last) { uint8_t sw=first; first=last; last=sw; }
                if (mode==2) {
                    if (frame>last) { frame=last>first?last-1:last; s->sprites[id].anim_dir=0xff; }
                    else if (frame<(int)first) { frame=first<last?first+1:first; s->sprites[id].anim_dir=1; }
                } else if (mode==0) {
                    if (frame>last) { frame=last; s->sprites[id].anim_speed=0; }
                    else if (frame<(int)first) { frame=first; s->sprites[id].anim_speed=0; }
                } else {
                    if (frame>last) frame=first;
                    else if (frame<(int)first) frame=last;
                }
                if (s->sprites[id].frame!=(uint8_t)frame) { s->sprites[id].frame=(uint8_t)frame; s->dirty=1; }
            }
        }
    }
    scroll_tick(s);
}

static int terminal_font(scene *s) { return s->font==1 && !s->font_w[1]; }
static int fw(scene *s) { return s->text_scale*(s->font_w[s->font]?s->font_w[s->font]:8); }
static int fh(scene *s) { return s->text_scale*(s->font_h[s->font]?s->font_h[s->font]:terminal_font(s)?12:8); }
static void text_grid(scene *s)
{
    text_window *v=&s->windows[0];
    v->w=s->w/fw(s); v->h=s->h/fh(s);
    if (v->col>=v->w || v->row>=v->h) v->col=v->row=0;
}

static void release_layer(avbv_draw *d) { free(d->rgb); free(d->index); free(d->coverage); memset(d,0,sizeof *d); }
static int make_layer(avbv_draw *d,int w,int h)
{
    d->width=w; d->height=h; d->index=calloc((size_t)w*h,1); d->coverage=calloc((size_t)w*h,1);
    return d->index && d->coverage;
}

void scene_mode(scene *s,int mode)
{
    static const int sizes[AVB_MODE_COUNT][2]={
        {256,192},{320,200},{320,180},{640,360},{0,0},
        {128,96},{128,192},{320,192},{640,192},
        {640,480},{800,600},{1280,720},{1920,1080}
    };
    if ((unsigned)mode>=AVB_MODE_COUNT) return;
    int w=mode==4?s->native_w:sizes[mode][0], h=mode==4?s->native_h:sizes[mode][1];
    SDL_Surface *f=SDL_CreateRGBSurfaceWithFormat(0,w,h,32,SDL_PIXELFORMAT_ARGB8888);
    avbv_draw d={0},t={0};
    if (!f || !make_layer(&d,w,h) || !make_layer(&t,w,h)) {
        SDL_FreeSurface(f); release_layer(&d); release_layer(&t); return;
    }
    release_layer(&s->draw); release_layer(&s->text); SDL_FreeSurface(s->frame);
    s->aspect=mode==0 || (mode>=5 && mode<=8);
    d.palette=s->pal; s->draw=d; s->text=t; s->frame=f; s->mode=mode; s->w=w; s->h=h;
    s->text_scale=1; s->font=0; s->fg=63; s->paper=255; s->bg=0; s->image=255; s->draw.pen=63;
    s->draw_pos.x=s->draw_pos.y=0; s->draw_pos.scale=4; s->draw_pos.angle=0;
    memset(s->sprites,0,sizeof s->sprites);
    memset(s->markers,0,sizeof s->markers);
    s->fade_from=s->fade_to=0; s->fade_total=s->fade_left=0; s->tint_a=0;
    s->map_visible=0; s->scroll_x=s->scroll_y=0;
    s->scroll_fx=s->scroll_fy=s->scroll_vx=s->scroll_vy=0;
    s->glide_left=0; s->camera=0; s->map_pending=0;
    s->layers=255; s->window=0; s->dirty=1;
    memset(s->windows,0,sizeof s->windows);
    text_grid(s);
    memset(s->numbers,0,sizeof s->numbers); memset(s->bars,0,sizeof s->bars);
}
int scene_init(scene *s,int w,int h,int mode,const char *dir)
{
    s->native_w=w; s->native_h=h; s->bank_mode=mode; s->bank_dir=dir;
    builtin(s); scene_palette(s->bank_pal);
    scene *bank=read_bank(dir,mode,0);
    if (bank) install_bank(s,bank); else s->load=2;
    memcpy(s->pal,s->bank_pal,sizeof s->pal); scene_mode(s,s->bank_mode);
    scene_pics_init(s);
    s->mirror_frame=SDL_CreateRGBSurfaceWithFormat(0,1024,768,32,SDL_PIXELFORMAT_ARGB8888);
    return s->frame!=NULL && s->mirror_frame!=NULL;
}
void scene_free(scene *s)
{
    SDL_FreeSurface(s->mirror_frame);
    SDL_FreeSurface(s->mini.cache);
    free(s->map); free(s->initial_map); SDL_FreeSurface(s->overview_tiles); SDL_FreeSurface(s->terrain);
    release_layer(&s->draw); release_layer(&s->text); SDL_FreeSurface(s->frame);
    for (int i=0;i<256;++i) { SDL_FreeSurface(s->sheets[i]); SDL_FreeSurface(s->images[i]); free(s->image_indices[i]); free(s->image_colors[i]); }
    scene_pics_free(s);
}

/* Scale the 32x48 mirror font from its original samples. For small sizes
 * average the source area so thin strokes survive reduction. */
static unsigned glyph_alpha(scene *s,unsigned ch,int x,int y)
{
    int scale=s->text_scale;
    if (!terminal_font(s)) {
        const uint8_t *rows=s->font_w[s->font]?s->bank_glyph[s->font][ch]:s->glyph[ch];
        return (rows[y/scale] & (128>>(x/scale)))?15:0;
    }
    if (ch<32 || ch>126) ch='?';
    int x0=x*4/scale,x1=((x+1)*4+scale-1)/scale;
    int y0=y*4/scale,y1=((y+1)*4+scale-1)/scale;
    unsigned sum=0,count=0;
    for (int j=y0;j<y1;j++) for (int i=x0;i<x1;i++) {
        unsigned k=(ch-32)*1536+j*32+i;
        unsigned packed=terminal_coverage[k/2];
        sum+=(k&1)?packed&15:packed>>4;
        count++;
    }
    return (sum+count/2)/count;
}

static uint32_t text_blend(uint32_t fg,uint32_t bg,unsigned a)
{
    if (a==15) return fg;
    if (!a) return bg;
    unsigned opacity=a*17+(bg>>24)*(15-a)/15;
    uint32_t out=opacity<<24;
    for (int shift=0;shift<24;shift+=8) {
        unsigned f=(fg>>shift)&255,b=(bg>>shift)&255;
        out|=((f*a*17+b*(opacity-a*17)+opacity/2)/opacity)<<shift;
    }
    return out;
}

/* Text coverage holds four bits of ink opacity plus colour source flags.
 * The optional RGB plane packs the paper index above the direct ink. */
enum { DIRECT_INK=16, HAS_PAPER=32 };
static void glyph(scene *s,avbv_draw *d,int x,int y,unsigned ch)
{
    if (ch>=128) ch='?';
    int w=fw(s),h=fh(s);
    if (x>=s->w || y>=s->h || x+w<=0 || y+h<=0) return;
    unsigned flags=(d->direct_pen?DIRECT_INK:0) | (s->paper!=255?HAS_PAPER:0);
    if (flags && !d->rgb) {
        d->rgb=calloc((size_t)s->w*s->h,sizeof *d->rgb);
        if (!d->rgb) return;
    }
    for (int j=0;j<h && j+y<s->h;++j) for (int i=0;i<w && i+x<s->w;++i) {
        if (x+i<0||y+j<0) continue;
        int at=(y+j)*s->w+x+i;
        unsigned a=glyph_alpha(s,ch,i,j);
        d->index[at]=s->fg;
        d->coverage[at]=flags|a;
        if (flags) d->rgb[at]=((uint32_t)s->paper<<24)|(d->direct_pen&0xffffff);
    }
}

static void text_line(scene *s,int x,int y,const uint8_t *p,int n,int left,int right)
{
    int w=fw(s);
    for (int i=0;i<n && x+w<=right;i++,x+=w)
        if (x>=left) glyph(s,&s->text,x,y,p[i]);
}

static void scroll_text(scene *s,text_window *v,int clear)
{
    int x=v->x*fw(s),y=v->y*fh(s),w=v->w*fw(s),h=v->h*fh(s);
    if (x>=s->w||y>=s->h) return;
    if (w>s->w-x) w=s->w-x;
    if (h>s->h-y) h=s->h-y;
    for (int i=0;i<h;++i) {
        int at=(y+i)*s->w+x;
        if (clear || i+fh(s)>=h) memset(s->text.coverage+at,0,w);
        else {
            memcpy(s->text.coverage+at,s->text.coverage+at+fh(s)*s->w,w);
            if (s->text.rgb) memcpy(s->text.rgb+at,s->text.rgb+at+fh(s)*s->w,(size_t)w*sizeof(uint32_t));
            memcpy(s->text.index+at,s->text.index+at+fh(s)*s->w,w);
        }
    }
}
static void print_text(scene *s,const uint8_t *p,int n)
{
    text_window *v=&s->windows[s->window];
    if (!v->w||!v->h) return;
    for (int i=0;i<n;++i) {
        if (p[i]==13 || v->col>=v->w) { ++v->row; v->col=0; }
        if (v->row>=v->h) { scroll_text(s,v,0); v->row=v->h-1; }
        if (p[i]!=13) {
            glyph(s,&s->text,(v->x+v->col)*fw(s),(v->y+v->row)*fh(s),p[i]);
            ++v->col;
        }
    }
}

static void set_tile(scene *s,int x,int y,unsigned tile)
{
    if (!s->terrain || !s->map || x>=s->cols || y>=s->rows) return;
    int cols=s->terrain->w/s->tile_w;
    if (tile>=(unsigned)(cols*(s->terrain->h/s->tile_h))) return;
    uint16_t *cell=&s->map[y*s->cols+x];
    if (*cell==tile) return;
    *cell=tile;
    s->mini.valid=0;
    SDL_Surface *overview=s->images[s->overview_image];
    if (overview && s->overview_tiles) {
        int n=s->overview_scale;
        SDL_Rect src={(int)(tile%cols)*n,(int)(tile/cols)*n,n,n};
        SDL_Rect dst={s->overview_x+x*n,s->overview_y+y*n,n,n};
        SDL_BlitSurface(s->overview_tiles,&src,overview,&dst);
    }
}

void scene_apply(scene *s,const uint8_t *cmd)
{
    unsigned op=cmd[0];
    if (op==0x41 && cmd[1]>=1 && cmd[2]==0x90) {
        if (cmd[1]==3 && cmd[3]==0 && cmd[4]<=1) {
            s->mirror_on=cmd[4];
            if (s->mirror_on) memset(s->mirror_cells,0x60,512);
        } else if (cmd[1]==35 && cmd[3]==1 && cmd[4]<16) {
            memcpy(s->mirror_cells+32*cmd[4],cmd+5,32);
        } else if (cmd[1]>=5 && cmd[1]<=132 && cmd[3]==2) {
            unsigned offset=((unsigned)cmd[4]<<8)|cmd[5], count=cmd[1]-4;
            if(offset+count<=512) memcpy(s->mirror_cells+offset,cmd+6,count);
        } else if (mirror3_batch_valid(cmd+3,cmd[1]-1)) {
            unsigned shift=32*cmd[4];
            if(shift) { memmove(s->mirror_cells,s->mirror_cells+shift,512-shift); memset(s->mirror_cells+512-shift,0x60,shift); }
            for(unsigned i=5;i<cmd[1]+2u;) {
                unsigned offset=((unsigned)cmd[i]<<8)|cmd[i+1], count=cmd[i+2];
                memcpy(s->mirror_cells+offset,cmd+i+3,count); i+=3+count;
            }
        }
        s->dirty=1; return;
    }
    if (op==0x42 || op==0x44 || op==0x48) {
        unsigned id=cmd[1];
        if (op==0x42) sprite_xy(s,id,cmd[2],cmd[3]);
        if (op==0x44) s->sprites[id].frame=cmd[2];
        if (op==0x48) s->sprites[id].visible=cmd[2]!=0;
        s->dirty=1; return;
    }
    if (op!=0x40 && op!=0x41 && op!=0x47 && op!=0x4b) return;
    unsigned sub=cmd[1];
    const uint8_t *a=cmd+2;
    if (op==0x47 || op==0x4b) {
        if (sub>=16) return;
        int *value=op==0x47?&s->numbers[sub].value:&s->bars[sub].value;
        int next=op==0x47?a[0]*256+a[1]:*a;
        if (*value!=next) { *value=next; s->dirty=1; }
        return;
    }
    s->dirty=1;
    if (op==0x41) {
        if (sub && *a==0x91) {
            if (sub==2 && a[1]<=4) {
                int mode=a[1]<2?5:a[1]<4?6:0;
                scene_mode(s,mode);
                if (s->mode==mode) {
                    s->draw.half_x=mode==5 || mode==6;
                    s->draw.half_y=mode==5;
                }
            }
            return;
        }
        if (sub && *a==0x92) {
            if (sub==2 && a[1]<=2) s->aspect=a[1];
            return;
        }
        if (sub && (*a==0x8e || *a==0x8f)) {
            avbv_rgb(&s->draw,a,sub);
            return;
        }
        text_window *v=&s->windows[s->window];
        if (sub && *a>=0x93 && *a<=0x97) {
            if (*a==0x93 && sub==2 && a[1]>=1 && a[1]<=8) {
                s->text_scale=a[1]; text_grid(s);
            } else if (*a==0x94 && sub==4) {
                s->text.direct_pen=0xff000000u|(a[1]<<16)|(a[2]<<8)|a[3];
                s->paper=255;
            } else if (*a==0x95 && sub>=5) {
                int x=signed_word(a+1),y=signed_word(a+3);
                for (unsigned i=5;i<sub && x<s->w;i++,x+=fw(s))
                    glyph(s,&s->text,x,y,a[i]);
            } else if (*a==0x96 && sub>=3) {
                int row=signed_word(a+1),n=(int)sub-3;
                int left=v->x*fw(s),width=s->window?v->w*fw(s):s->w;
                if (row>=0 && row<v->h)
                    text_line(s,left+(width-n*fw(s))/2,(v->y+row)*fh(s),a+3,n,left,left+width);
            } else if (*a==0x97 && sub>=3) {
                int pos=256*a[1]+a[2];
                if (v->w && pos<v->w*v->h) {
                    v->col=pos%v->w; v->row=pos/v->w;
                    print_text(s,a+3,sub-3);
                }
            }
            return;
        }
        /* COCOWAR map extensions use the standard length-framed video stream. */
        /* Set a world sprite and its inset color in one length-framed
           packet. Ordinary moves and animation changes retain that color. */
        if (sub==9 && *a==0xe3) {
            unsigned id=a[1];
            SDL_Rect src;
            if (a[8]>=16 || !scene_sheet_frame(s,a[6],a[7],&src)) return;
            sprite_xy(s,id,signed_word(a+2),signed_word(a+4));
            s->sprites[id].sheet=a[6];
            s->sprites[id].frame=a[7];
            s->sprites[id].mini_color=s->mini.colors[a[8]];
            s->sprites[id].visible=1;
            s->sprites[id].pic=0;
            return;
        }
        if (sub==2 && *a==0xe0) {
            s->mini.valid=0;
            s->terrain_fog=a[1] && s->cols==s->rows && (s->cols==96 || s->cols==128);
            if (a[1]==1) {
                memset(s->sight,0,sizeof s->sight);
                memset(s->explored,0,sizeof s->explored);
            }
        }
        if (sub==11 && *a==0xe1 && s->terrain_fog) {
            unsigned offset=(unsigned)a[1]*256+a[2];
            if (offset+4<=(unsigned)(s->cols*s->rows/8)) {
                s->mini.valid=0;
                memcpy(s->sight+offset,a+3,4);
                memcpy(s->explored+offset,a+7,4);
            }
        }
        if (sub && *a==0xe2) {
            /* 41 06 E2 id sheet frame tileX tileY, or 41 02 E2 id to hide. */
            if (sub==2) s->markers[a[1]].visible=0;
            if (sub==6 && s->overview_scale>0 && a[4]<s->cols && a[5]<s->rows) {
                SDL_Rect src;
                if (scene_sheet_frame(s,a[2],a[3],&src)) {
                    unsigned id=a[1];
                    s->markers[id].sheet=a[2]; s->markers[id].frame=a[3];
                    s->markers[id].x=a[4]; s->markers[id].y=a[5];
                    s->markers[id].visible=1;
                }
            }
            return;
        }
        if (sub>=2 && *a==0x83) {               /* PATHDEF id x1H x1L y1H y1L ... (0 points clears) */
            unsigned id=a[1], n=(sub-2)/4;
            if (n>AVB_PATH_MAX) n=AVB_PATH_MAX;
            for (unsigned k=0;k<n;++k) { s->path_x[id][k]=(int16_t)signed_word(a+2+4*k); s->path_y[id][k]=(int16_t)signed_word(a+4+4*k); }
            s->path_n[id]=(uint8_t)n;
            if (!n) for (int k=0;k<256;++k) if (s->sprites[k].path_id==id) s->sprites[k].path_on=0;
            return;
        }
        if (sub==3 && *a==0x84) { s->sprites[a[1]].scale=a[2]; return; }   /* SPRSCALE n s (CAPS2 4000) */
        if (sub==3 && *a==0x85) { s->sprites[a[1]].angle=a[2]; return; }   /* SPRROT n a (CAPS2 4000) */
        if (sub>=10 && *a==0x86) { /* GET nlen name x1 y1 x2 y2 */
            unsigned nlen=a[1];
            if (sub==nlen+10 && nlen>=1 && nlen<=PIC_NAME_MAX) {
                char nm[PIC_NAME_MAX+1]; memcpy(nm,a+2,nlen); nm[nlen]=0;
                const uint8_t *c=a+2+nlen;
                scene_pic_get(s,nm,signed_word(c),signed_word(c+2),signed_word(c+4),signed_word(c+6));
            } else { s->last_get_status=PIC_BADNAME; s->last_get_w=s->last_get_h=0; }
            return;
        }
        if (sub>=7 && *a==0x87) { /* PUT action nlen name x y [x2 y2]: body nlen+7 or nlen+11 */
            unsigned nlen=a[2];
            if ((sub==nlen+7 || sub==nlen+11) && nlen>=1 && nlen<=PIC_NAME_MAX) {
                char nm[PIC_NAME_MAX+1]; memcpy(nm,a+3,nlen); nm[nlen]=0;
                const uint8_t *c=a+3+nlen;
                int clip=sub==nlen+11;
                scene_pic_put(s,nm,signed_word(c),signed_word(c+2),clip,
                              clip?signed_word(c+4):0,clip?signed_word(c+6):0,a[1]);
            }
            return;
        }
        if (sub>=1 && *a==0x88) { /* DRAW string */
            avbv_draw_string(&s->draw,&s->draw_pos,(const char *)(a+1),sub-1);
            return;
        }
        if (sub>=3 && *a==0x89) { /* SPRPIC n nlen name */
            unsigned nlen=a[2];
            if (sub==nlen+3 && nlen>=1 && nlen<=PIC_NAME_MAX) {
                char nm[PIC_NAME_MAX+1]; memcpy(nm,a+3,nlen); nm[nlen]=0;
                scene_pic_bind(s,a[1],nm);
            }
            return;
        }
        if (sub>=1 && *a==0x8B) { /* SETPICGAME nlen name (0 = shared) */
            unsigned nlen=a[1];
            if (sub==nlen+2 && nlen<=PIC_NAME_MAX) {
                char nm[PIC_NAME_MAX+1]; memcpy(nm,a+2,nlen); nm[nlen]=0;
                scene_pic_set_game(s,nlen?nm:"");
            }
            return;
        }
        if (sub>=2 && *a==0x8C) { /* KILPIC nlen name */
            unsigned nlen=a[1];
            if (sub==nlen+2 && nlen>=1 && nlen<=PIC_NAME_MAX) {
                char nm[PIC_NAME_MAX+1]; memcpy(nm,a+2,nlen); nm[nlen]=0;
                scene_pic_kill(s,nm);
            }
            return;
        }
        if (sub>=1 && *a==0x80) print_text(s,a+1,sub-1);
        if (sub>=3 && *a==0x81) { v->col=a[1]; v->row=a[2]; print_text(s,a+3,sub-3); }
        return;
    }
    if (op!=0x40) return;
    text_window *v=&s->windows[s->window];
    switch(sub) {
    case 0:
        s->mini.valid=0;
        s->terrain_fog=0;
        memset(s->path_n,0,sizeof s->path_n);
        if (s->initial_map) {
            for (int y=0;y<s->rows;++y) for (int x=0;x<s->cols;++x)
                if (s->map[y*s->cols+x]!=s->initial_map[y*s->cols+x])
                    set_tile(s,x,y,s->initial_map[y*s->cols+x]);
        }
        for (int i=0;i<256;++i) if (s->image_indices[i]) {
            SDL_Surface *im=s->images[i];
            for (int j=0;j<im->w*im->h;++j)
                memcpy((uint8_t*)im->pixels+4*j,s->image_colors[i]+4*s->image_indices[i][j],4);
        }
        s->border=0; s->vsync_period=0; memcpy(s->pal,s->bank_pal,sizeof s->pal); scene_mode(s,s->bank_mode); break;
    case 1: scene_mode(s,a[0]); break;
    case 2: s->bg=*a; memset(s->draw.coverage,0,(size_t)s->w*s->h); memset(s->text.coverage,0,(size_t)s->w*s->h);
        s->draw_pos.x=s->draw_pos.y=0; s->draw_pos.scale=4; s->draw_pos.angle=0; break;
    case 3:
        s->pal[*a]=0xff000000u|(a[1]<<16)|(a[2]<<8)|a[3];
        for (int i=0;i<256;++i) if (s->image_indices[i]) {
            SDL_Surface *im=s->images[i];
            for (int j=0;j<im->w*im->h;++j) if (s->image_indices[i][j]==*a)
                memcpy((uint8_t*)im->pixels+4*j,a+1,3);
        }
        break;
    case 4: if (*a<8) { if (a[1]&1) s->layers|=1u<<*a; else s->layers&=~(1u<<*a); } break;
    case 5: { /* FADE kind t: 0 in from black, 1 out to black, 2 in from white, 3 out to white; t ticks */
        if (a[0]>3) break;
        int white=(a[0]&2)!=0, out=a[0]&1, cur=scene_fade_level(s);
        if (white!=s->fade_white) cur=0;                 /* the other colour: start from a clear screen */
        s->fade_from=out?cur:(cur?cur:255);              /* fading in from a clear screen starts fully covered */
        s->fade_to=out?255:0; s->fade_white=white;
        s->fade_total=s->fade_left=a[1];
        break;
    }
    case 0x0B: s->tint_r=a[0]; s->tint_g=a[1]; s->tint_b=a[2]; s->tint_a=a[3]; break; /* TINT, amount 0 = off */
    case 9: s->image=*a; break;
    case 10: s->border=*a; break;
    case 0x10:
        s->sprites[a[0]].sheet=a[1]; s->sprites[a[0]].frame=a[2];
        s->sprites[a[0]].visible=1; s->sprites[a[0]].pic=0; break;
    case 0x11:
        sprite_xy(s,a[0],signed_word(a+1),signed_word(a+3)); break;
    case 0x13: {
        int x=signed_word(a+1),y=signed_word(a+3),ticks=a[5];
        if (ticks<=0) { sprite_xy(s,a[0],x,y); break; }
        s->sprites[a[0]].path_on=0;
        s->sprites[a[0]].mx16=s->sprites[a[0]].x16;
        s->sprites[a[0]].my16=s->sprites[a[0]].y16;
        s->sprites[a[0]].tx16=x*16; s->sprites[a[0]].ty16=y*16;
        s->sprites[a[0]].move_total=(unsigned)ticks;
        s->sprites[a[0]].move_left=(unsigned)ticks;
        break;
    }
    case 0x14: /* SPRPATH n path speed mode */
        if (!s->path_n[a[1]]) break;
        s->sprites[a[0]].path_id=a[1]; s->sprites[a[0]].path_speed=a[2]?a[2]:16;
        s->sprites[a[0]].path_mode=a[3]&3; s->sprites[a[0]].path_i=0; s->sprites[a[0]].path_dir=1;
        s->sprites[a[0]].move_left=0; s->sprites[a[0]].path_on=1;
        break;
    case 0x20: s->sprites[a[0]].path_on=0; s->sprites[a[0]].move_left=0; break; /* SPRSTOP */
    case 0x15: s->sprites[a[0]].flip=a[1]&3; break;
    case 0x19: s->sprites[a[0]].z=a[1]; break;
    case 0x1A:
        s->sprites[a[0]].anim_first=a[1]; s->sprites[a[0]].anim_last=a[2];
        s->sprites[a[0]].anim_speed=a[3]; s->sprites[a[0]].anim_mode=a[4];
        s->sprites[a[0]].anim_timer=0; s->sprites[a[0]].anim_dir=1;
        s->sprites[a[0]].frame=a[1];
        break;
    case 0x1B: s->sprites[a[0]].visible=a[1]!=0; break;
    case 0x1C:
        if (a[0]==255) memset(s->sprites,0,sizeof s->sprites);
        else memset(&s->sprites[a[0]],0,sizeof s->sprites[0]);
        break;
    case 0x24: s->sprites[a[0]].screen_space=a[1]!=0; break;
    case 0x30:
        if (a[0]==1) {
            s->map_visible=a[1]==0 && s->map && s->terrain;
            s->map_pending=a[1]==0 && s->load==1; /* BASIC "BANK 2:MAP 0": the bank is still loading */
        }
        break;
    case 0x31:
        if (a[0]==1) set_tile(s,a[1],a[2],a[3]);
        break;
    case 0x33:
        if (a[0]==1 && !s->camera) { /* CAMERA (never sent by protocol 1 ML so far) owns the scroll */
            s->scroll_x=signed_word(a+1); s->scroll_y=signed_word(a+3);
            s->glide_left=0; s->scroll_fx=s->scroll_fy=0;
        }
        break;
    case 0x34: /* SCROLLV l dx dy: drift 1/16 px per tick, 0,0 stops */
        if (a[0]==1 && !s->camera) { s->scroll_vx=(int8_t)a[1]; s->scroll_vy=(int8_t)a[2]; s->scroll_fx=s->scroll_fy=0; }
        break;
    case 0x38: /* CAMERA n dz: follow sprite n (255 = off) */
        s->camera=a[0]==255?0:a[0]+1; s->camera_dz=a[1];
        s->glide_left=0; s->scroll_vx=s->scroll_vy=s->scroll_fx=s->scroll_fy=0;
        break;
    case 0x39: /* SCROLLTO l x y t: glide over t ticks (0 jumps) */
        if (a[0]==1 && !s->camera) {
            int x=signed_word(a+1),y=signed_word(a+3);
            s->scroll_fx=s->scroll_fy=0;
            if (!a[5]) { s->scroll_x=x; s->scroll_y=y; s->glide_left=0; break; }
            s->glide_x0=s->scroll_x; s->glide_y0=s->scroll_y; s->glide_x1=x; s->glide_y1=y;
            s->glide_total=s->glide_left=a[5];
        }
        break;
    case 0x40: s->font=*a; text_grid(s); break;
    case 0x41: s->text.direct_pen=0; s->fg=a[0]; s->paper=a[1]; break;
    case 0x42: v->col=a[0]; v->row=a[1]; break;
    case 0x43:
        if (*a==255) memset(s->text.coverage,0,(size_t)s->w*s->h);
        else if (*a<8) { text_window *win=&s->windows[*a]; scroll_text(s,win,1); win->col=win->row=0; }
        break;
    case 0x44: if (*a && *a<8) s->windows[*a]=(text_window){a[1],a[2],a[3],a[4],0,0}; break;
    case 0x45: if (*a<16) s->numbers[*a]=(number_slot){1,a[1],a[2],a[3]>8?8:a[3],a[4],0}; break;
    case 0x46: if (*a<16) s->numbers[*a].value=(s->numbers[*a].value+signed_word(a+1))&65535; break;
    case 0x47: if (*a<8) s->window=*a; break;
    case 0x57: if (*a<16) s->bars[*a]=(bar_slot){1,signed_word(a+1),signed_word(a+3),a[5],a[6],a[7],a[8],0}; break;
    case 0x56: {
        int x=signed_word(a),y=signed_word(a+2),w=signed_word(a+4),h=signed_word(a+6);
        if (w<=0 || h<=0) break;
        int x2=avbv_half(x+w-1,s->draw.half_x), y2=avbv_half(y+h-1,s->draw.half_y);
        x=avbv_half(x,s->draw.half_x); y=avbv_half(y,s->draw.half_y);
        w=x2-x+1; h=y2-y+1;
        for (int j=y<0?0:y;j<y+h && j<s->h;++j) for (int i=x<0?0:x;i<x+w && i<s->w;++i) {
            int t=a[10]?i-x:j-y,span=a[10]?w:h;
            int at=j*s->w+i;
            s->draw.index[at]=a[8]+(a[9]-a[8])*t/(span>1?span-1:1);
            s->draw.coverage[at]=255;
        }
        break;
    }
    case 0x72: s->vsync_period=*a; break;
    case 0x5A: /* PAINT x y color border flag (flag 1 = border, 2 = use current pen) */
        if (vproto_body(0x40,sub)==7) {
            uint8_t col=a[4]; if (a[6]==2) col=s->draw.pen;
            uint32_t saved=s->draw.direct_pen;
            if (a[6]!=2) s->draw.direct_pen=0;
            avbv_paint(&s->draw,signed_word(a),signed_word(a+2),col,a[6]==1,a[5]);
            s->draw.direct_pen=saved;
        }
        break;
    case 0x5B: /* PRESET x y: plot background, keep the pen */
        if (vproto_body(0x40,sub)==4) avbv_preset(&s->draw,signed_word(a),signed_word(a+2),(uint8_t)s->bg);
        break;
    case 0x59:
        avbv_draw_command(&s->draw,sub,a,vproto_body(0x40,sub));
        s->draw_pos.x=s->draw_pos.y=0; s->draw_pos.scale=4; s->draw_pos.angle=0;
        break;
    default: avbv_draw_command(&s->draw,sub,a,vproto_body(0x40,sub)); break;
    }
}

/* Shade the terrain before drawing sprites so a remembered building keeps
 * its silhouette. Coalesce neighboring tiles of the same shade per row. */
static int terrain_light(const scene *s,int x,int y)
{
    int byte=y*(s->cols/8)+x/8, mask=0x80>>(x%8);
    if (s->sight[byte]&mask) return 2;
    return (s->explored[byte]&mask)!=0;
}

/* Reuse the live overview (including tile edits). Rebuild once per batch of
 * fog/terrain changes. Camera movement and animation only blit the cache,
 * project published world sprites and stroke the viewport. */
static void draw_minimap(scene *s)
{
    SDL_Surface *cache=s->mini.cache;
    const int w=cache->w,h=cache->h,cols=s->mini.cols,rows=s->mini.rows;
    if (!s->mini.valid) {
        SDL_Surface *im=s->images[s->overview_image];
        int scale=s->overview_scale;
        for (int y=0;y<h;y++) {
            int ty=y*rows/h;
            const uint8_t *row=(uint8_t *)im->pixels+(s->overview_y+ty*scale+scale/2)*im->pitch;
            uint32_t *out=(uint32_t *)((uint8_t *)cache->pixels+y*cache->pitch);
            for (int x=0;x<w;x++) {
                int tx=x*cols/w, light=s->terrain_fog?terrain_light(s,tx,ty):2;
                const uint8_t *p=row+4*(s->overview_x+tx*scale+scale/2);
                unsigned rgb=(p[0]<<16)|(p[1]<<8)|p[2];
                out[x]=0xff000000u|(light==2?rgb:light?(rgb&0xfefefeu)>>1:0);
            }
        }
        s->mini.valid=1;
    }
    SDL_Rect box={s->mini.x,s->mini.y,w,h},dst=box,prev,clip;
    SDL_GetClipRect(s->frame,&prev);
    if (!SDL_IntersectRect(&prev,&box,&clip)) return;
    SDL_BlitSurface(cache,NULL,s->frame,&dst);
    SDL_SetClipRect(s->frame,&clip);
    int width=cols*s->tile_w,height=rows*s->tile_h;
    for (int i=0;i<256;i++) {
        if (!s->sprites[i].visible || s->sprites[i].screen_space || s->sprites[i].pic) continue;
        int sheet=s->sprites[i].sheet, side=s->mini.dots[sheet];
        if (!side) continue;
        int x=s->sprites[i].x+s->cell_w[sheet]/2, y=s->sprites[i].y+s->cell_h[sheet]/2;
        if (x<0 || y<0 || x>=width || y>=height) continue;
        if (s->terrain_fog && !terrain_light(s,x/s->tile_w,y/s->tile_h)) continue;
        SDL_Rect dot={box.x+x*w/width-side/2,box.y+y*h/height-side/2,side,side};
        uint32_t color=s->sprites[i].mini_color;
        SDL_FillRect(s->frame,&dot,color?color:(side>2?0xffe1bd78u:0xffffff48u));
    }
    /* The host publishes known positions independently of its sprite pool.
       Batch same-colour markers, including ones beyond the current sight mask. */
    SDL_Rect dots[256];
    int count=0;
    uint32_t batch=0;
    for (int i=0;i<256;i++) {
        if (!s->markers[i].visible) continue;
        int side=s->mini.marker_dots[s->markers[i].sheet];
        int tx=s->markers[i].x,ty=s->markers[i].y;
        if (!side || tx>=cols || ty>=rows) continue;
        int slot=s->mini.marker_color[s->markers[i].sheet];
        uint32_t color=slot?s->mini.colors[slot-1]:0;
        if (!color) color=0xffffff48u;
        if (count && color!=batch) {
            SDL_FillRects(s->frame,dots,count,batch);
            count=0;
        }
        batch=color;
        /* Keep a full dot on edge tiles even under the camera border. */
        int dx=(2*tx+1)*w/(2*cols)-side/2, dy=(2*ty+1)*h/(2*rows)-side/2;
        dots[count++]=(SDL_Rect){box.x+SDL_clamp(dx,0,SDL_max(0,w-side)),
                                 box.y+SDL_clamp(dy,0,SDL_max(0,h-side)),side,side};
    }
    if (count) SDL_FillRects(s->frame,dots,count,batch);
    int vw=SDL_min(w,SDL_max(2,(s->mini.view_w*w+width/2)/width));
    int vh=SDL_min(h,SDL_max(2,(s->mini.view_h*h+height/2)/height));
    int x=box.x+SDL_clamp(s->scroll_x*w/width,0,w-vw);
    int y=box.y+SDL_clamp(s->scroll_y*h/height,0,h-vh);
    SDL_Rect edges[]={{x,y,vw,1},{x,y+vh-1,vw,1},{x,y,1,vh},{x+vw-1,y,1,vh}};
    SDL_FillRects(s->frame,edges,4,0xffffffffu);
    SDL_SetClipRect(s->frame,&prev);
}

static void shade_terrain(scene *s,int ox,int oy,int w,int h,SDL_Rect clip)
{
    int left=SDL_max(0,(clip.x-ox)/w), top=SDL_max(0,(clip.y-oy)/h);
    int right=SDL_min(s->cols,(clip.x+clip.w-ox+w-1)/w);
    int bottom=SDL_min(s->rows,(clip.y+clip.h-oy+h-1)/h);
    for (int y=top;y<bottom;++y) {
        for (int x=left;x<right;) {
            int start=x++, light=terrain_light(s,start,y);
            while (x<right && terrain_light(s,x,y)==light) ++x;
            if (light==2) continue;
            SDL_Rect run={ox+start*w,oy+y*h,(x-start)*w,h}, r;
            if (!SDL_IntersectRect(&clip,&run,&r)) continue;
            if (!light) { SDL_FillRect(s->frame,&r,0xff000000); continue; }
            for (int j=r.y;j<r.y+r.h;++j) {
                uint32_t *pixels=(uint32_t*)((uint8_t*)s->frame->pixels+j*s->frame->pitch);
                for (int i=r.x;i<r.x+r.w;++i)
                    pixels[i]=0xff000000u|((pixels[i]&0x00fefefeu)>>1);
            }
        }
    }
}

SDL_Surface *scene_frame(scene *s)
{
    if (!s->dirty) return s->mirror_on?s->mirror_frame:s->frame;
    if (s->mirror_on) {
        /* High-resolution terminal plane; only changed cells need raster work. */
        static const uint32_t colors[8]={0xff00ff00,0xffffff00,0xff0000ff,0xffff0000,0xffffffff,0xff00ffff,0xffff00ff,0xffff8000};
        for (unsigned cell=0;cell<512;cell++) {
            uint8_t c=s->mirror_cells[cell];
            if(s->mirror_valid && s->mirror_rendered[cell]==c) continue;
            uint32_t mask=s->welcome_color && (cell/32>=WELCOME_USB_ROW && cell/32<s->welcome_end) ? s->welcome_color : 0x00ff00;
            unsigned ch=c&63; if(ch<32) ch+=64;
            for(unsigned gy=0;gy<48;gy++) {
                uint32_t *out=(uint32_t*)((uint8_t*)s->mirror_frame->pixels+(cell/32*48+gy)*s->mirror_frame->pitch)+cell%32*32;
                for(unsigned gx=0;gx<32;gx++) {
                    if(c&128) {
                        unsigned bit=(1-gy/24)*2+(1-gx/16);
                        out[gx]=(c&(1<<bit))?colors[(c>>4)&7]:0xff000000;
                    } else {
                        unsigned i=(ch-32)*1536+gy*32+gx;
                        unsigned ink=terminal_coverage[i/2];
                        ink=((i&1)?(ink&15):(ink>>4))*17;
                        if(!(c&64)) ink=255-ink;
                        if (s->welcome_color && cell/32==15) ink=ink*2/3;
                        out[gx]=0xff000000u|((ink*0x010101u)&mask);
                    }
                }
            }
            s->mirror_rendered[cell]=c;
        }
        s->mirror_valid=1; s->dirty=0; return s->mirror_frame;
    }
    SDL_Rect view=map_view(s);
    SDL_FillRect(s->frame,NULL,s->transparent_bg?0x00000000u:s->pal[s->bg]);
    if ((s->layers&1) && s->image!=255 && s->images[s->image]) {
        SDL_Surface *im=s->images[s->image];
        int w=s->w,h=(int)((int64_t)w*im->h/im->w);
        if (h>s->h) { h=s->h; w=(int)((int64_t)h*im->w/im->h); }
        SDL_Rect dst={(s->w-w)/2,(s->h-h)/2,w,h};
        SDL_BlitScaled(im,NULL,s->frame,&dst);
    }
    if (s->map_visible) {
        SDL_SetClipRect(s->frame,&view);
        if (s->layers&2) {
            int columns=s->terrain->w/s->tile_w;
            int x0=s->scroll_x/s->tile_w, y0=s->scroll_y/s->tile_h;
            if (x0<0) x0=0;
            if (y0<0) y0=0;
            for (int y=y0; y<s->rows && y*s->tile_h<s->scroll_y+view.h; ++y) {
                for (int x=x0; x<s->cols && x*s->tile_w<s->scroll_x+view.w; ++x) {
                    int tile=s->map[y*s->cols+x];
                    SDL_Rect src={tile%columns*s->tile_w,tile/columns*s->tile_h,s->tile_w,s->tile_h};
                    SDL_Rect dst={view.x+x*s->tile_w-s->scroll_x,view.y+y*s->tile_h-s->scroll_y,0,0};
                    SDL_BlitSurface(s->terrain,&src,s->frame,&dst);
                }
            }
        }
    }
    if (s->terrain_fog) {
        SDL_Rect screen={0,0,s->w,s->h}, clip;
        if (s->map_visible && SDL_IntersectRect(&view,&screen,&clip))
            shade_terrain(s,view.x-s->scroll_x,view.y-s->scroll_y,s->tile_w,s->tile_h,clip);
        else if (!s->map_visible && s->image==s->overview_image && s->overview_scale)
            shade_terrain(s,s->overview_x,s->overview_y,s->overview_scale,s->overview_scale,screen);
    }
    /* Like an overview image, markers sit above shaded ground. The host
       decides which sightings to retain. Sprites (e.g. pointers) stay on top. */
    if ((s->layers&1) && !s->map_visible && s->image==s->overview_image && s->overview_scale>0) {
        for (unsigned i=0;i<256;i++) {
            if (!s->markers[i].visible) continue;
            SDL_Rect src;
            SDL_Surface *im=scene_sheet_frame(s,s->markers[i].sheet,s->markers[i].frame,&src);
            if (!im) continue;
            SDL_Rect dst={s->overview_x+s->markers[i].x*s->overview_scale,
                          s->overview_y+s->markers[i].y*s->overview_scale,0,0};
            SDL_BlitSurface(im,&src,s->frame,&dst);
        }
    }
    uint8_t depth[256];
    int used=0;
    if ((s->layers&16) && s->depth_count==0) {
        for (int j=0;j<256;++j) {
            if (!s->sprites[j].visible) continue;
            int k=used++;
            while (k>0 && s->sprites[depth[k-1]].z>s->sprites[j].z) {
                depth[k]=depth[k-1];
                --k;
            }
            depth[k]=(uint8_t)j;
        }
        for (int k=0;k<used;++k) {
            int id=depth[k];
            SDL_Rect src; SDL_Surface *im=scene_sprite_sheet(s,id,&src);
            if (!im) continue;
            int w=src.w, h=src.h;
            SDL_Rect dst={s->sprites[id].x,s->sprites[id].y,w,h};
            if (s->map_visible && !s->sprites[id].screen_space) {
                dst.x+=view.x-s->scroll_x; dst.y+=view.y-s->scroll_y;
            }
            draw_sprite(s,im,&src,&dst,id);
        }
    } else if (s->layers&16) for (int slot=0;slot<256;++slot) {
        int id=slot;
        if (slot==s->depth_first) {
            for (int j=slot;j<slot+s->depth_count;++j) {
                if (!s->sprites[j].visible) continue;
                int k=used++;
                while (k>0 && s->sprites[depth[k-1]].y>s->sprites[j].y) {
                    depth[k]=depth[k-1];
                    --k;
                }
                depth[k]=j;
            }
        }
        if (slot>=s->depth_first && slot<s->depth_first+s->depth_count) {
            int k=slot-s->depth_first;
            if (k>=used) continue;
            id=depth[k];
        }
        if (!s->sprites[id].visible) continue;
        SDL_Rect src; SDL_Surface *im=scene_sprite_sheet(s,id,&src);
        if (!im) continue;
        int w=src.w, h=src.h;
        SDL_Rect dst={s->sprites[id].x,s->sprites[id].y,w,h};
        if (s->map_visible && !s->sprites[id].screen_space) {
            dst.x+=view.x-s->scroll_x; dst.y+=view.y-s->scroll_y;
        }
        draw_sprite(s,im,&src,&dst,id);
    }
    SDL_SetClipRect(s->frame,NULL);
    for (int j=0;j<s->h;++j) {
        uint32_t *dst=(uint32_t*)((uint8_t*)s->frame->pixels+j*s->frame->pitch);
        for (int i=0;i<s->w;++i) {
            int at=j*s->w+i;
            if ((s->layers&32) && s->draw.coverage[at]) dst[i]=
                s->draw.coverage[at]==AVBV_DIRECT ? s->draw.rgb[at] : s->pal[s->draw.index[at]];
            if ((s->layers&64) && s->text.coverage[at]) {
                unsigned mask=s->text.coverage[at];
                uint32_t fg=(mask&DIRECT_INK)?(s->text.rgb[at]|0xff000000u):s->pal[s->text.index[at]];
                uint32_t bg=(mask&HAS_PAPER)?s->pal[s->text.rgb[at]>>24]:dst[i];
                dst[i]=text_blend(fg,bg,mask&15);
            }
        }
    }
    if (s->layers&128) for (int i=0;i<16;++i) {
        bar_slot *b=&s->bars[i];
        if (b->defined) {
            SDL_Rect r={b->x,b->y,b->w,b->h}; SDL_FillRect(s->frame,&r,s->pal[b->bg]);
            r.w=r.w*b->value/255; SDL_FillRect(s->frame,&r,s->pal[b->fg]);
        }
        number_slot *n=&s->numbers[i];
        if (!n->defined) continue;
        char str[16]; int val=n->value;
        if ((n->flags&2) && val>=32768) val-=65536;
        snprintf(str,sizeof str,n->flags&1?"%0*d":"%*d",n->digits,val);
        for (int k=0;str[k];++k) {
            unsigned c=(unsigned char)str[k];
            int x=(n->x+k)*fw(s), y=n->y*fh(s);
            uint32_t fg=s->text.direct_pen?s->text.direct_pen:s->pal[s->fg];
            for (int yy=0; yy<fh(s) && y+yy<s->h; ++yy) {
                uint32_t *dst=(uint32_t*)((uint8_t*)s->frame->pixels+(y+yy)*s->frame->pitch);
                for (int xx=0; xx<fw(s) && x+xx<s->w; ++xx) {
                    unsigned a=glyph_alpha(s,c,xx,yy);
                    uint32_t bg=s->paper==255?dst[x+xx]:s->pal[s->paper];
                    dst[x+xx]=text_blend(fg,bg,a);
                }
            }
        }
    }
    screen_fx(s);
    s->dirty=0;
    return s->frame;
}
