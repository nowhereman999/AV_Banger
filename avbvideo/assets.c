/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "media_limits.h"
#include "scene.h"
#include <png.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>

void scene_palette(uint32_t *p)
{
    for (int i=0;i<256;++i) {
        int r,g,b;
        if (i<64) {
            r=85*((i>>4&2)+(i>>2&1));
            g=85*((i>>3&2)+(i>>1&1));
            b=85*((i>>2&2)+(i&1));
        } else if (i<244) {
            int j=i-64;
            r=(j/30)*51; g=(j/5%6)*51; b=(j%5)*255/4;
        } else {
            r=g=b=(i-244)*255/11;
        }
        p[i]=0xff000000u | ((unsigned)r<<16) | (g<<8) | b;
    }
}

static SDL_Surface *read_png(const char *path,uint8_t **indices,uint8_t **palette)
{
    png_image im={.version=PNG_IMAGE_VERSION};
    if (!avb_regular_media(path,96u*1024*1024)) return NULL;
    if (!png_image_begin_read_from_file(&im,path)) return NULL;
    SDL_Surface *s=NULL;
    if (im.width<=4096 && im.height<=4096) {
        s=SDL_CreateRGBSurfaceWithFormat(0,im.width,im.height,32,SDL_PIXELFORMAT_RGBA32);
        int ok=0;
        if (s && (im.format & PNG_FORMAT_FLAG_COLORMAP)) {
            *palette=calloc(256,4);
            size_t size=(size_t)im.width*im.height;
            *indices=malloc(size);
            im.format=PNG_FORMAT_RGBA_COLORMAP;
            ok=*indices && *palette && png_image_finish_read(&im,NULL,*indices,0,*palette);
            if (ok) for (size_t i=0;i<size;++i)
                memcpy((uint8_t*)s->pixels+i*4, *palette+(*indices)[i]*4,4);
        } else if (s) {
            im.format=PNG_FORMAT_RGBA;
            ok=png_image_finish_read(&im,NULL,s->pixels,s->pitch,NULL);
        }
        if (!ok) {
            free(*indices); *indices=NULL; free(*palette); *palette=NULL;
            SDL_FreeSurface(s); s=NULL;
        }
    }
    png_image_free(&im);
    return s;
}

int save_png(const char *path,SDL_Surface *s)
{
    if (!s) return 0;
    SDL_Surface *rgba=SDL_ConvertSurfaceFormat(s,SDL_PIXELFORMAT_RGBA32,0);
    if (!rgba) return 0;
    png_image im={.version=PNG_IMAGE_VERSION,.width=s->w,.height=s->h,.format=PNG_FORMAT_RGBA};
    int ok=png_image_write_to_file(&im,path,0,rgba->pixels,rgba->pitch,NULL);
    png_image_free(&im);
    SDL_FreeSurface(rgba);
    return ok;
}

static int read_font(scene *bank,int id,const char *path)
{
    FILE *f=fopen(path,"r");
    if (!f) return 0;
    int w=0,h=0,ox=0,oy=0,code=-1,bw=0,bh=0,bx=0,by=0,row=-1,loaded=0;
    char line[256];
    while (fgets(line,sizeof line,f)) {
        if (sscanf(line,"FONTBOUNDINGBOX %d %d %d %d",&w,&h,&ox,&oy)==4) {
            if (w<1||w>8||h<1||h>32 || ox < -256 || ox>256 || oy < -256 || oy>256) { loaded=0; break; }
        } else if (sscanf(line,"ENCODING %d",&code)==1) row=-1;
        else if (sscanf(line,"BBX %d %d %d %d",&bw,&bh,&bx,&by)==4) {
            row=-1;
            if (bw<0 || bw>8 || bh<0 || bh>32 || bx < -256 || bx>256 || by < -256 || by>256) {
                loaded=0; break;
            }
        }
        else if (!strncmp(line,"BITMAP",6)) row=0;
        else if (row>=0 && row<bh && code>=0 && code<128 && bw<=8 && w>0 && w<=8 && h>0 && h<=32) {
            int y=h+oy-by-bh+row++;
            unsigned bits;
            if (sscanf(line,"%2x",&bits)!=1 || y<0 || y>=h) continue;
            int shift=bx-ox;
            if (shift>=-7 && shift<=7) bank->bank_glyph[id][code][y]=shift<0 ? bits<<(-shift) : bits>>shift;
            loaded=1;
        }
    }
    fclose(f);
    if (loaded) { bank->font_w[id]=w; bank->font_h[id]=h; }
    return loaded;
}

static int read_palette(uint32_t *p,int start,const char *path)
{
    FILE *f=fopen(path,"rb");
    if (!f) return 0;
    char header[9]={0}; int count=0;
    if (fread(header,1,8,f)==8 && !memcmp(header,"JASC-PAL",8)) {
        int version,n,r,g,b;
        if (fscanf(f,"%d %d",&version,&n)==2 && n>=1 && n<=256) {
            while (count<n && start+count<256 && fscanf(f,"%d %d %d",&r,&g,&b)==3) {
                if ((unsigned)r>255||(unsigned)g>255||(unsigned)b>255) break;
                p[start+count++]=0xff000000u|(r<<16)|(g<<8)|b;
            }
        }
    } else {
        rewind(f);
        uint8_t rgb[3];
        while (start+count<256 && fread(rgb,1,3,f)==3)
            p[start+count++]=0xff000000u|(rgb[0]<<16)|(rgb[1]<<8)|rgb[2];
    }
    fclose(f);
    return count>0;
}

/* First map layer: rectangular CSV with a maximum of 256 cells on either axis. */
static int read_map(scene *bank,const char *path)
{
    FILE *f=fopen(path,"r");
    if (!f) return 0;
    char line[2048];
    uint16_t *tiles=NULL;
    int rows=0,cols=0,ok=1;
    while (ok && fgets(line,sizeof line,f)) {
        char *p=line;
        uint16_t row[256];
        int n=0;
        for (;;) {
            char *end;
            long v=strtol(p,&end,10);
            if (end==p || v<0 || v>65535 || n==256) { ok=0; break; }
            row[n++]=(uint16_t)v;
            while (*end==' ' || *end=='\t') ++end;
            if (*end==',' ) { p=end+1; continue; }
            if (*end && *end!='\n' && *end!='\r') ok=0;
            break;
        }
        if (!ok || (rows && n!=cols) || rows==256) { ok=0; break; }
        cols=n;
        uint16_t *next=realloc(tiles,(size_t)(rows+1)*cols*sizeof(*tiles));
        if (!next) { ok=0; break; }
        tiles=next;
        memcpy(tiles+rows++*cols,row,n*sizeof(*tiles));
    }
    ok=ok && rows && !ferror(f);
    fclose(f);
    if (!ok) { free(tiles); return 0; }
    free(bank->map); bank->map=tiles; bank->cols=cols; bank->rows=rows;
    return 1;
}

scene *read_bank(const char *dir,int mode,unsigned id)
{
    char base[PATH_MAX],path[PATH_MAX],line[512],kind[32],name[256];
    if (snprintf(base,sizeof base,"%s/%03u",dir,id)>=(int)sizeof base ||
        snprintf(path,sizeof path,"%s/bank.txt",base)>=(int)sizeof path) return 0;
    FILE *f=fopen(path,"r");
    if (!f) return 0;
    scene *bank=calloc(1,sizeof *bank);
    if (!bank) { fclose(f); return 0; }
    bank->bank_mode=mode; bank->bank=id;
    scene_palette(bank->bank_pal);
    int ok=1;
    while (fgets(line,sizeof line,f)) {
        char *comment=strchr(line,'#');
        if (comment) *comment=0;
        int i=-1;
        int fields=sscanf(line,"%31s %d %255s",kind,&i,name);
        if (fields<2 || (unsigned)i>255) continue;
        if (!strcmp(kind,"mode") && i<AVB_MODE_COUNT) bank->bank_mode=i;
        if (!strcmp(kind,"depth")) {
            int count;
            if (sscanf(line,"%*s %*d %d",&count)!=1 || count<1 || count>256-i) { ok=0; break; }
            bank->depth_first=i; bank->depth_count=count;
            continue;
        }
        if (!strcmp(kind,"minimap")) {
            int w,h;
            if (bank->mini.cache || sscanf(line,"%*s %*d %d %d %d %d %d %d %d %d",
                    &bank->mini.x,&bank->mini.y,&w,&h,&bank->mini.cols,&bank->mini.rows,
                    &bank->mini.view_w,&bank->mini.view_h)!=8 ||
                    bank->mini.x<0 || bank->mini.y<0 || bank->mini.x>4096 || bank->mini.y>4096 ||
                    w<1 || h<1 || w>512 || h>512 || bank->mini.cols<1 || bank->mini.rows<1 ||
                    bank->mini.view_w<1 || bank->mini.view_h<1 ||
                    bank->mini.view_w>4096 || bank->mini.view_h>4096) { ok=0; break; }
            bank->mini.anchor=i;
            bank->mini.cache=SDL_CreateRGBSurfaceWithFormat(0,w,h,32,SDL_PIXELFORMAT_ARGB8888);
            if (!bank->mini.cache) { ok=0; break; }
            SDL_SetSurfaceBlendMode(bank->mini.cache,SDL_BLENDMODE_NONE);
            continue;
        }
        if (!strcmp(kind,"minicolor")) {
            unsigned r,g,b;
            if (i>=16 || sscanf(line,"%*s %*d %u %u %u",&r,&g,&b)!=3 ||
                r>255 || g>255 || b>255) { ok=0; break; }
            bank->mini.colors[i]=0xff000000u|(r<<16)|(g<<8)|b;
            continue;
        }
        if (!strcmp(kind,"minidot") || !strcmp(kind,"minimarker")) {
            int side, color=-1;
            if (sscanf(line,"%*s %*d %d %d",&side,&color)<1 ||
                side<0 || side>16 || color< -1 || color>=16) { ok=0; break; }
            if (!strcmp(kind,"minimarker")) {
                bank->mini.marker_dots[i]=side;
                bank->mini.marker_color[i]=color+1;
            } else bank->mini.dots[i]=side;
            continue;
        }
        if (fields<3) continue;
        if (name[0]=='/' || strstr(name,"..") || snprintf(path,sizeof path,"%s/%s",base,name)>=(int)sizeof path) { ok=0; break; }
        if (!strcmp(kind,"tiles") && i==0) {
            uint8_t *indices=NULL,*palette=NULL;
            int w,h;
            SDL_FreeSurface(bank->terrain);
            bank->terrain=read_png(path,&indices,&palette);
            free(indices); free(palette);
            ok=bank->terrain && sscanf(line,"%*s %*d %*s %dx%d",&w,&h)==2 && w>0 && h>0 &&
                !(bank->terrain->w%w) && !(bank->terrain->h%h);
            if (ok) { bank->tile_w=w; bank->tile_h=h; }
        } else if (!strcmp(kind,"overview")) {
            int x,y,scale;
            uint8_t *indices=NULL,*palette=NULL;
            SDL_FreeSurface(bank->overview_tiles);
            bank->overview_tiles=read_png(path,&indices,&palette);
            free(indices); free(palette);
            ok=bank->overview_tiles && sscanf(line,"%*s %*d %*s %d %d %d",&x,&y,&scale)==3 &&
                x>=0 && y>=0 && scale>0 && !(bank->overview_tiles->w%scale) && !(bank->overview_tiles->h%scale);
            if (ok) {
                bank->overview_image=i; bank->overview_x=x; bank->overview_y=y; bank->overview_scale=scale;
            }
        } else if (!strcmp(kind,"map") && i==0) {
            ok=read_map(bank,path);
        } else if (!strcmp(kind,"view") && i==1) {
            SDL_Rect *r=&bank->view;
            ok=sscanf(line,"%*s %*d %d %d %d %d",&r->x,&r->y,&r->w,&r->h)==4 && r->w>0 && r->h>0;
        } else if (!strcmp(kind,"image")) {
            SDL_FreeSurface(bank->images[i]);
            free(bank->image_indices[i]); bank->image_indices[i]=NULL;
            free(bank->image_colors[i]); bank->image_colors[i]=NULL;
            bank->images[i]=read_png(path,&bank->image_indices[i],&bank->image_colors[i]); ok=bank->images[i]!=NULL;
        } else if (!strcmp(kind,"sheet")) {
            int w,h;
            if (sscanf(line,"%*s %*d %*s %dx%d",&w,&h)!=2 || w<=0 || h<=0) { ok=0; break; }
            uint8_t *indices=NULL,*palette=NULL;
            SDL_FreeSurface(bank->sheets[i]);
            SDL_Surface *sheet=bank->sheets[i]=read_png(path,&indices,&palette);
            free(indices); free(palette);
            ok=sheet && !(sheet->w%w) && !(sheet->h%h);
            if (ok) { bank->cell_w[i]=w; bank->cell_h[i]=h; SDL_SetSurfaceBlendMode(sheet,SDL_BLENDMODE_BLEND); }
        } else if (!strcmp(kind,"palette") && strcmp(name,"coco3")) ok=read_palette(bank->bank_pal,i,path);
        else if (!strcmp(kind,"font") && strcmp(name,"builtin")) ok=read_font(bank,i,path);
        if (!ok) { fprintf(stderr,"bank %u: cannot load %s\n",id,path); break; }
    }
    fclose(f);
    if (ok && bank->mini.cache) {
        SDL_Surface *im=bank->images[bank->overview_image];
        ok=im && bank->overview_tiles && bank->map && bank->terrain &&
            bank->mini.cols<=bank->cols && bank->mini.rows<=bank->rows &&
            bank->overview_x<=im->w && bank->overview_y<=im->h &&
            bank->mini.cols<=(im->w-bank->overview_x)/bank->overview_scale &&
            bank->mini.rows<=(im->h-bank->overview_y)/bank->overview_scale;
    }
    if (ok && bank->map) {
        size_t bytes=(size_t)bank->cols*bank->rows*sizeof(*bank->map);
        bank->initial_map=malloc(bytes);
        if (bank->initial_map) memcpy(bank->initial_map,bank->map,bytes);
        else ok=0;
    }
    if (!ok) { discard_bank(bank); return NULL; }
    return bank;
}

void discard_bank(scene *bank)
{
    if (!bank) return;
    scene_free(bank);
    free(bank);
}

void install_bank(scene *s,scene *bank)
{
    for (int i=0;i<256;++i) {
        SDL_FreeSurface(s->sheets[i]); s->sheets[i]=bank->sheets[i]; bank->sheets[i]=NULL;
        s->cell_w[i]=bank->cell_w[i]; s->cell_h[i]=bank->cell_h[i];
        SDL_FreeSurface(s->images[i]); s->images[i]=bank->images[i]; bank->images[i]=NULL;
        free(s->image_indices[i]); s->image_indices[i]=bank->image_indices[i]; bank->image_indices[i]=NULL;
        free(s->image_colors[i]); s->image_colors[i]=bank->image_colors[i]; bank->image_colors[i]=NULL;
    }
    free(s->map); s->map=bank->map; bank->map=NULL;
    SDL_FreeSurface(s->terrain); s->terrain=bank->terrain; bank->terrain=NULL;
    free(s->initial_map); s->initial_map=bank->initial_map; bank->initial_map=NULL;
    SDL_FreeSurface(s->overview_tiles); s->overview_tiles=bank->overview_tiles; bank->overview_tiles=NULL;
    memset(s->markers,0,sizeof s->markers);
    for (int i=0;i<256;i++) s->sprites[i].mini_color=0;
    SDL_FreeSurface(s->mini.cache);
    s->mini=bank->mini;
    bank->mini.cache=NULL;
    s->overview_image=bank->overview_image; s->overview_scale=bank->overview_scale;
    s->overview_x=bank->overview_x; s->overview_y=bank->overview_y;
    s->depth_first=bank->depth_first; s->depth_count=bank->depth_count;
    s->view=bank->view; s->tile_w=bank->tile_w; s->tile_h=bank->tile_h;
    s->cols=bank->cols; s->rows=bank->rows;
    s->map_visible=s->map_pending && s->map && s->terrain; s->map_pending=0;
    s->bank=bank->bank; s->bank_mode=bank->bank_mode; s->bank_ready=1;
    memcpy(s->bank_pal,bank->bank_pal,sizeof s->bank_pal);
    memcpy(s->pal,s->bank_pal,sizeof s->pal);
    memcpy(s->bank_glyph,bank->bank_glyph,sizeof s->bank_glyph);
    memcpy(s->font_w,bank->font_w,sizeof s->font_w);
    memcpy(s->font_h,bank->font_h,sizeof s->font_h);
    s->load=0; s->dirty=1;
    discard_bank(bank);
}
