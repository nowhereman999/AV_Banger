/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "display_watch.h"
#include <glob.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
/* glob sorts names: DRM card numbering is not fixed across machines/boots.
 * Do not hash enabled/DPMS: our own modeset changes those properties. */
uint64_t display_signature(void)
{
    glob_t g={0}; uint64_t hash=1469598103934665603ULL;
    char pattern[1024];
    const char *root=getenv("AVB_TEST_DRM_ROOT");
    snprintf(pattern,sizeof pattern,"%s/card*-HDMI-A-*/status",root?root:"/sys/class/drm");
    if (!glob(pattern,0,NULL,&g)) {
        for (size_t i=0;i<g.gl_pathc;i++) {
            char path[1024]; snprintf(path,sizeof path,"%s",g.gl_pathv[i]);
            for (int kind=0;kind<2;kind++) {
                if (kind) strcpy(strrchr(path,'/')+1,"edid");
                FILE *f=fopen(path,"rb"); int c;
                hash=(hash^(unsigned)(kind+1))*1099511628211ULL;
                if(f) { while((c=fgetc(f))!=EOF) hash=(hash^(unsigned)c)*1099511628211ULL; fclose(f); }
            }
        }
    }
    globfree(&g); return hash;
}

/* DRM's modes file is sorted with preferred modes first. SDL2 otherwise keeps
 * the old CRTC mode when that resolution also exists on the replacement TV. */
int display_preferred_size(int *w,int *h)
{
    glob_t g={0}; int ok=0;
    char pattern[1024]; const char *root=getenv("AVB_TEST_DRM_ROOT");
    snprintf(pattern,sizeof pattern,"%s/card*-HDMI-A-*/modes",root?root:"/sys/class/drm");
    if (!glob(pattern,0,NULL,&g)) {
        for(size_t i=0;i<g.gl_pathc && !ok;i++) {
            FILE *f=fopen(g.gl_pathv[i],"r");
            if(f) { ok=fscanf(f,"%dx%d",w,h)==2 && *w>0 && *h>0; fclose(f); }
        }
    }
    globfree(&g); return ok;
}

int display_connected(void)
{
    glob_t g={0}; int connected=0; char pattern[1024];
    const char *root=getenv("AVB_TEST_DRM_ROOT");
    snprintf(pattern,sizeof pattern,"%s/card*-HDMI-A-*/status",root?root:"/sys/class/drm");
    if(!glob(pattern,0,NULL,&g)) for(size_t i=0;i<g.gl_pathc;i++) {
        FILE *f=fopen(g.gl_pathv[i],"r"); char status[32];
        if(f) { if(fgets(status,sizeof status,f) && !strncmp(status,"connected",9)) connected=1; fclose(f); }
    }
    globfree(&g); return connected;
}
void display_name(char name[32])
{
    glob_t g={0}; char pattern[1024];
    const char *root=getenv("AVB_TEST_DRM_ROOT");
    snprintf(pattern,sizeof pattern,"%s/card*-HDMI-A-*/edid",root?root:"/sys/class/drm");
    strcpy(name,"DISPLAY NAME UNAVAILABLE");
    if(!glob(pattern,0,NULL,&g)) for(size_t i=0;i<g.gl_pathc;i++) {
        unsigned char edid[128]; FILE *f=fopen(g.gl_pathv[i],"rb");
        if(!f) continue;
        size_t n=fread(edid,1,sizeof edid,f); fclose(f);
        unsigned sum=0; for(size_t j=0;j<n;j++) sum+=edid[j];
        if(n!=128 || (sum&255) || memcmp(edid,"\0\xff\xff\xff\xff\xff\xff\0",8)) continue;
        for(unsigned j=54;j+18<=128;j+=18) if(!edid[j] && !edid[j+1] && edid[j+3]==0xfc) {
            unsigned k=0;
            for(;k<13 && edid[j+5+k]!=10;k++) {
                unsigned c=edid[j+5+k]; name[k]=c>=32 && c<127?(char)c:'?';
            }
            while(k && name[k-1]==' ') k--;
            name[k]=0; globfree(&g); return;
        }
    }
    globfree(&g);
}
