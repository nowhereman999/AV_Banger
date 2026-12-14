/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <SDL.h>

typedef struct { char line[2][33]; unsigned ports; int unavailable; } welcome_usb;

/* Optional native hwdb API. No subprocess, network or build dependency.
 * Keep the mapping only during a welcome-screen scan. */
typedef struct sd_hwdb sd_hwdb;
typedef struct {
    void *lib;
    sd_hwdb *db;
    int (*get)(sd_hwdb *,const char *,const char *,const char **);
    sd_hwdb *(*unref)(sd_hwdb *);
} usb_database;

static usb_database usb_db_open(void)
{
    usb_database d={0};
#ifdef __linux__
    d.lib=SDL_LoadObject("libsystemd.so.0");
    if (d.lib) {
        int (*open_db)(sd_hwdb **)=SDL_LoadFunction(d.lib,"sd_hwdb_new");
        d.get=SDL_LoadFunction(d.lib,"sd_hwdb_get");
        d.unref=SDL_LoadFunction(d.lib,"sd_hwdb_unref");
        if (open_db && d.get && d.unref && open_db(&d.db)<0) d.db=NULL;
    }
#endif
    return d;
}

static const char *usb_short_name(unsigned id)
{
    switch (id) {
    case 0x067b2303: return "PROLIFIC PL2303";
    case 0x97107715: return "MOSCHIP MCS7715";
    case 0x97107720: return "MOSCHIP MCS7720";
    case 0x04036001: return "FTDI FT232";
    case 0x10c4ea60: return "SILABS CP210X";
    case 0x1a867523: return "WCH CH340";
    default: return NULL;
    }
}

/* The terminal has 32 columns and a 64-glyph alphabet. Preserve the ID. */
static void usb_text(char *out,size_t size,const char *text)
{
    size_t n=0;
    for (;text && *text && n+1<size;text++) {
        int c=toupper((unsigned char)*text);
        if (c<33 || c>95) c=' ';
        if (c!=' ' || (n && out[n-1]!=' ')) out[n++]=(char)c;
    }
    if (n && out[n-1]==' ') n--;
    out[n]=0;
}

static int usb_label(char out[33],usb_database *d,const char *file,int unbound)
{
    FILE *f=fopen(file,"r");
    if (!f) return 0;
    unsigned v=0,p=0,rev=0;
    char line[256];
    while (fgets(line,sizeof line,f))
        if (sscanf(line,"PRODUCT=%4x/%4x/%4x",&v,&p,&rev)==3) break;
    fclose(f);
    if (!v) return 0;
    const char *short_name=usb_short_name((v<<16)|p);
    const char *model=NULL,*vendor=NULL;
    char key[32],name[128];
    snprintf(key,sizeof key,"usb:v%04Xp%04Xd%04X",v,p,rev);
    if (d->db) {
        d->get(d->db,key,"ID_MODEL_FROM_DATABASE",&model);
        d->get(d->db,key,"ID_VENDOR_FROM_DATABASE",&vendor);
    }
    usb_text(name,sizeof name,model);
    /* Never mistake a random unbound USB peripheral for a serial adapter. */
    if (unbound && !short_name && !strstr(name,"SERIAL PORT") &&
        !strstr(name,"SERIAL ADAPTER") && !strstr(name,"SERIAL CONVERTER") &&
        !strstr(name,"USB-UART") && !strstr(name,"UART BRIDGE") &&
        !strstr(name,"PL2303")) return 0;
    if (!name[0]) usb_text(name,sizeof name,vendor);
    if (strlen(name)>21) {
        size_t cut=21;
        while (cut>0 && name[cut]!=' ') cut--;
        if (cut>=6) name[cut]=0;
    }
    snprintf(out,33,"%.21s  %04X:%04X",short_name?short_name:name[0]?name:"USB SERIAL",v,p);
    return 1;
}

/* A recognised USB interface can exist before its driver creates a tty. */
static int usb_without_port(char out[33],usb_database *db,const char *bus)
{
    DIR *dir=bus?opendir(bus):NULL;
    if (!dir) return 0;
    struct dirent *e;
    int found=0;
    while ((e=readdir(dir))) {
        char path[PATH_MAX];
        if (!strchr(e->d_name,':')) continue;
        if (snprintf(path,sizeof path,"%s/%s/driver",bus,e->d_name)>=(int)sizeof path ||
            access(path,F_OK)==0) continue;
        snprintf(path,sizeof path,"%s/%s/uevent",bus,e->d_name);
        if (usb_label(out,db,path,1)) { found=1; break; }
    }
    closedir(dir);
    return found;
}

static welcome_usb usb_probe(const char *root,const char *bus)
{
    welcome_usb result={0};
    DIR *d=opendir(root);
    if (!d) {
        strcpy(result.line[0],"USB SERIAL STATUS UNAVAILABLE");
        result.unavailable=1;
        return result;
    }
    usb_database db=usb_db_open();
    struct dirent *e;
    while ((e=readdir(d))) {
        const char *t=e->d_name;
        if (strncmp(t,"ttyUSB",6) && strncmp(t,"ttyACM",6)) continue;
        if (!t[6] || t[6+strspn(t+6,"0123456789")]) continue;
        unsigned n=result.ports++;
        if (n>=2) continue;
        char path[PATH_MAX];
        if (snprintf(path,sizeof path,"%s/%s/device/../uevent",root,t)>=(int)sizeof path ||
            !usb_label(result.line[n],&db,path,0))
            snprintf(result.line[n],33,"USB SERIAL %.20s",t);
    }
    closedir(d);
    if (!result.ports) {
        result.unavailable=usb_without_port(result.line[0],&db,bus);
        if (result.unavailable) strcpy(result.line[1],"NO SERIAL PORT - CHECK DRIVER");
        else strcpy(result.line[0],"NO USB SERIAL ADAPTER DETECTED");
    } else if (result.ports>2) {
        snprintf(result.line[0],33,"%u USB SERIAL PORTS",result.ports);
        result.line[1][0]=0;
    }
    if (db.db) db.unref(db.db);
    if (db.lib) SDL_UnloadObject(db.lib);
    return result;
}
