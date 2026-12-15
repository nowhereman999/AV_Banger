/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "scene.h"
#include "viewport.h"
#include "welcome_usb.h"
#include "movie.h"
#include "pointer.h"
#include "display_watch.h"
#include "../src/video_link.h"
#include "../src/vproto.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <limits.h>
#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t quit;
static void stop(int sig) { (void)sig; quit=1; }
static uint64_t micros(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
typedef struct {
    scene s;
    avbv_shared *shm;
    uint8_t pending[65536];
    unsigned used, deadline, tick;
    int holding, realtime;
    int welcome, welcome_state, welcome_audio;
    char monitor_name[32], release[33], pi_model[8], ram[6];
    int sharing;
    char welcome_ip[32], welcome_host[32];
    uint64_t welcome_net_at, welcome_usb_at;
    const char *tty_root, *usb_bus;
    welcome_usb usb;
    int refresh_hz;
    SDL_Thread *loader;
    _Atomic int loaded;
    unsigned loading_id, requested_id;
    const char *load_dir;
    int load_mode;
    scene *loaded_bank;
    movie_player *movie;
} renderer;
static void event(renderer *r,uint8_t type,uint8_t a,uint8_t b,uint8_t c)
{
    if (!r->shm) return;
    avbv_shared *s=r->shm;
    unsigned head=s->event_head;
    if (head-s->event_tail>=256) return;
    memcpy(s->events[head%256],(uint8_t[]){type,a,b,c},4);
    atomic_store_explicit(&s->event_head,head+1,memory_order_release);
}
static int wire_size(const uint8_t *p,unsigned n)
{
    if (!n || p[0]<0x40 || p[0]>0x4f) return 0;
    unsigned h=vproto_header(p[0]);
    if (n<1+h) return 0;
    return 1+h+vproto_body(p[0],h?p[1]:0);
}
/* The loader owns its scene until the release/acquire handoff at a tick boundary.
 * Multiple BANK requests while a read is in progress coalesce to the latest id. */
static int read_requested(void *arg)
{
    renderer *r=arg;
    r->loaded_bank=read_bank(r->load_dir,r->load_mode,r->loading_id);
    atomic_store_explicit(&r->loaded,1,memory_order_release);
    return 0;
}

static void bank_result(renderer *r,unsigned id,scene *bank)
{
    if (bank) install_bank(&r->s,bank);
    else { r->s.load=2; r->s.map_pending=0; event(r,8,6,id,0); }
    if (r->realtime)
        fprintf(stderr,"avbvideo: bank %u %s\n",id,r->s.load==0?"ready":"failed to load");
}

static void request_bank(renderer *r,unsigned id)
{
    r->requested_id=id;
    if (r->loader) return;
    r->loading_id=id;
    if (!r->realtime) {
        bank_result(r,id,read_bank(r->s.bank_dir,r->s.bank_mode,id));
        return;
    }
    r->s.load=1;
    r->load_dir=r->s.bank_dir; r->load_mode=r->s.bank_mode;
    atomic_store(&r->loaded,0);
    r->loader=SDL_CreateThread(read_requested,"bank-loader",r);
    if (!r->loader) bank_result(r,id,NULL);
}

static void finish_bank(renderer *r)
{
    if (!r->loader || !atomic_load_explicit(&r->loaded,memory_order_acquire)) return;
    SDL_WaitThread(r->loader,NULL); r->loader=NULL;
    if (r->loading_id==r->requested_id) bank_result(r,r->loading_id,r->loaded_bank);
    else {
        discard_bank(r->loaded_bank);
        request_bank(r,r->requested_id);
    }
}

static void apply(renderer *r,const uint8_t *p)
{
    if (p[0]==0x40 && p[1]==0x78) request_bank(r,p[2]);
    else scene_apply(&r->s,p);
}
static void commit(renderer *r)
{
    for (unsigned i=0;i<r->used;) {
        const uint8_t *p=r->pending+i;
        unsigned n=wire_size(p,r->used-i);
        apply(r,p); i+=n;
    }
    r->holding=0; r->used=0;
}
/* `41 06 A0 seq kind n pH pL`: a sprite question from the daemon (CAPS2 0200). Answered at once, in
 * order with the commands before it; a BEGIN batch still being held is not in the answer yet. */
/* GRAB (kind 5, CAPS2 4000, REV-7): the current frame as GRABnnnn.PNG in the grab folder (made if missing).
 * nnnn = highest there + 1 (0001 first); at most grab_max files. Answer: status number files free;
 * status 0 saved, 3 full (grab_max files, or number 9999 used), 4 can't write. Written as .TMP, then renamed. */
static const char *grab_dir="/sbdata/grab";
static unsigned grab_max=100;
static void grab(renderer *r,int16_t w[4])
{
    unsigned files=0,top=0;
    w[0]=4; w[1]=0; w[2]=0; w[3]=0;
    if (mkdir(grab_dir,0755) && errno!=EEXIST) { fprintf(stderr,"avbvideo: grab: %s: %s\n",grab_dir,strerror(errno)); return; }
    DIR *d=opendir(grab_dir);
    if (!d) return;
    for (struct dirent *e; (e=readdir(d));) {
        unsigned n; char tail[8];
        if (strlen(e->d_name)==12 && sscanf(e->d_name,"GRAB%4u%7s",&n,tail)==2 && !strcmp(tail,".PNG")) { files++; if (n>top) top=n; }
    }
    closedir(d);
    w[2]=(int16_t)files; w[3]=(int16_t)(files<grab_max?grab_max-files:0);
    if (files>=grab_max || top>=9999) { w[0]=3; return; }
    char path[PATH_MAX],tmp[PATH_MAX];
    snprintf(path,sizeof path,"%s/GRAB%04u.PNG",grab_dir,top+1);
    snprintf(tmp,sizeof tmp,"%s/GRAB%04u.TMP",grab_dir,top+1);
    if (!save_png(tmp,scene_frame(&r->s)) || rename(tmp,path)) { unlink(tmp); fprintf(stderr,"avbvideo: grab: can't write %s\n",path); return; }
    w[0]=0; w[1]=(int16_t)(top+1); w[2]=(int16_t)(files+1); w[3]=(int16_t)(grab_max-files-1);
}
static void answer(renderer *r,const uint8_t *p)
{
    int16_t w[4];
    if (p[4]==7) { w[0]=0x4d33; w[1]=w[2]=w[3]=0; }
    else if (p[4]==5) grab(r,w);
    else if (p[4]==6) { /* last GET status */
        w[0]=(int16_t)r->s.last_get_status; w[1]=(int16_t)r->s.last_get_w;
        w[2]=(int16_t)r->s.last_get_h; w[3]=(int16_t)r->s.last_get_free;
    }
    else scene_ask(&r->s,p[4],p[5],(unsigned)p[6]<<8|p[7],w);
    if (!r->shm) {   /* scripted headless run: print it for the tests */
        if (!r->realtime) printf("answer %u tick %u: %d %d %d %d\n",p[3],r->tick,w[0],w[1],w[2],w[3]);
        return;
    }
    for (unsigned i=0;i<4;++i) {
        atomic_store(&r->shm->answer[2*i],(uint8_t)((uint16_t)w[i]>>8));
        atomic_store(&r->shm->answer[2*i+1],(uint8_t)w[i]);
    }
    atomic_store_explicit(&r->shm->answer_seq,p[3],memory_order_release);
}
static void accept_cmd(renderer *r,const uint8_t *p,unsigned n)
{
    if (!n || wire_size(p,n)!=(int)n) return;
    if (p[0]==0x41 && n==8 && p[1]==6 && p[2]==0xA0) { answer(r,p); return; }
    int movie_control = p[0]==0x41 && p[1]>=2 && p[2]==0xA8;
    if (movie_control) {
        movie_cmd(r->movie,p+3,p[1]-1);
        /* Audio STOP also sends movie stop. Only playback takes the screen. */
        if (!r->welcome || p[1]<9 || p[3]!=0) return;
    }
    if (r->welcome) {
        /* lm_event and fast PRINT HELLO clear stale fades and tints even
         * for audio-only sessions. Both are already off on the READY page. */
        if ((n==4 && !memcmp(p,(uint8_t[]){0x40,5,0,0},4)) ||
            (n==6 && !memcmp(p,(uint8_t[]){0x40,11,0,0,0,0},6))) return;
        r->welcome=0;
        r->s.welcome_color=0;
        r->s.mirror_on=0;
        memset(r->s.mirror_cells,0x60,512);
        r->s.mirror_valid=0;
        r->s.dirty=1;
    }
    if (movie_control) return;
    if (p[0]==0x41 && p[1]>=1 && p[2]==0x90) { apply(r,p); return; }
    if (p[0]==0x45 || (p[0]==0x40 && p[1]==0x71)) { commit(r); return; }
    if (p[0]==0x40 && p[1]==0x70) {
        if (!r->holding) r->deadline=r->tick+6;
        r->holding=1; return;
    }
    if (p[0]==0x40 && p[1]==0) { r->used=0; r->holding=0; }
    if (!r->holding) { apply(r,p); return; }
    if (n<=sizeof r->pending-r->used) {
        memcpy(r->pending+r->used,p,n); r->used+=n;
    } else if (r->shm) atomic_fetch_add(&r->shm->drops,1);
}
static void finish_tick(renderer *r)
{
    finish_bank(r);
    if (r->holding && (int)(r->tick-r->deadline)>=0) commit(r);
    if (r->s.vsync_period && r->tick%r->s.vsync_period==0) event(r,12,r->tick,r->tick>>8,0);
}

static avbv_shared *attach(const char *name)
{
    int fd=shm_open(name,O_RDWR,0);
    if (fd<0) return NULL;
    struct stat st;
    /* Darwin reports the page-rounded allocation. Validate the ABI in the header. */
    if (fstat(fd,&st) || st.st_size<(off_t)sizeof(avbv_shared)) { close(fd); return NULL; }
    avbv_shared *s=mmap(NULL,sizeof *s,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); close(fd);
    if (s==MAP_FAILED) return NULL;
    if (memcmp(s->magic,"AVB1",4) || s->version!=1 || s->capacity!=AVBV_CAPACITY) {
        munmap(s,sizeof *s); return NULL;
    }
    s->tail=s->head;
    return s;
}
static void drain(renderer *r)
{
    avbv_shared *s=r->shm;
    unsigned head=atomic_load_explicit(&s->head,memory_order_acquire), pos=s->tail;
    while (head-pos>=6 && head-pos<=AVBV_CAPACITY) {
        unsigned n=s->bytes[(pos+4)%AVBV_CAPACITY] | (unsigned)s->bytes[(pos+5)%AVBV_CAPACITY]<<8;
        if (!n || n>AVBV_MAX_COMMAND || n+6>head-pos) { pos=head; break; }
        pos+=6;
        uint8_t cmd[AVBV_MAX_COMMAND+1]={0};
        for (unsigned i=0;i<n;++i) cmd[i]=s->bytes[pos++%AVBV_CAPACITY];
        accept_cmd(r,cmd,n);
    }
    atomic_store_explicit(&s->tail,pos,memory_order_release);
}
static void publish(renderer *r,unsigned fps)
{
    avbv_shared *s=r->shm; scene *v=&r->s;
    unsigned char data[]={v->bank_ready?2:v->load==1?1:3,v->mode,v->w>>8,v->w,v->h>>8,v->h,
                          r->tick>>8,r->tick,fps,0,0,v->bank,v->load,0};
    atomic_fetch_add(&s->status_seq,1);
    for (unsigned i=0;i<sizeof data;++i) s->status[i]=data[i];
    /* SPRINFO (frame 0F): flags xH xL yH yL frame z; flags b0 visible, b1 moving, b2 animating */
    for (unsigned i=0;i<256;++i) {
        int x=v->sprites[i].x, y=v->sprites[i].y;
        s->sprites[i][0]=(v->sprites[i].visible?1:0)|(v->sprites[i].move_left||v->sprites[i].path_on?2:0)
                        |(v->sprites[i].anim_speed?4:0)|(v->sprites[i].path_on?8:0);
        s->sprites[i][1]=(uint8_t)(x>>8); s->sprites[i][2]=(uint8_t)x;
        s->sprites[i][3]=(uint8_t)(y>>8); s->sprites[i][4]=(uint8_t)y;
        s->sprites[i][5]=v->sprites[i].frame; s->sprites[i][6]=v->sprites[i].z;
    }
    atomic_fetch_add(&s->status_seq,1);
    atomic_store(&s->consumer_ms,(uint32_t)(micros()/1000));
}

/* Tick-prefixed hexadecimal commands; one complete wire command per line. */
static int headless(renderer *r,const char *dir,unsigned ticks,const char *script)
{
    FILE *f=fopen(script,"r");
    if (!f) { perror(script); return 1; }
    if (mkdir(dir,0755) && errno!=EEXIST) { perror(dir); fclose(f); return 1; }
    char line[2048], path[PATH_MAX];
    unsigned scheduled=0,prev=0,n=0;
    uint8_t cmd[AVBV_MAX_COMMAND+1]={0};
    for (r->tick=0;r->tick<=ticks;++r->tick) {
        if (r->tick) scene_tick(&r->s);
        for (;;) {
            if (!n) {
                if (!fgets(line,sizeof line,f)) break;
                char *hash=strchr(line,'#'); if (hash) *hash=0;
                char *tok=strtok(line," \t\r\n"); if (!tok) continue;
                char *end;
                scheduled=strtoul(tok,&end,10);
                if (*end || scheduled<prev) goto invalid;
                prev=scheduled;
                while ((tok=strtok(NULL," \t\r\n"))) {
                    unsigned long b=strtoul(tok,&end,16);
                    if (*end || b>255 || n>=AVBV_MAX_COMMAND) goto invalid;
                    cmd[n++]=b;
                }
                if (!n || wire_size(cmd,n)!=(int)n) goto invalid;
            }
            if (scheduled>r->tick) break;
            accept_cmd(r,cmd,n); n=0;
        }
        finish_tick(r);
        if (snprintf(path,sizeof path,"%s/frame_%04u.png",dir,r->tick)>=(int)sizeof path ||
            !save_png(path,scene_frame(&r->s))) { fclose(f); return 1; }
    }
    fclose(f); return 0;
invalid:
    fprintf(stderr,"invalid video script near tick %u\n",scheduled); fclose(f); return 1;
}

/* Startup text uses exactly the mirror's antialiased terminal plane. */
static void welcome_line(scene *s,unsigned row,const char *text,int centered)
{
    unsigned n=(unsigned)strlen(text), col=centered && n<32?(32-n)/2:0;
    for(unsigned i=0;i<n && col+i<32;i++) s->mirror_cells[row*32+col+i]=(toupper((unsigned char)text[i])&63)|64;
}
static void welcome_model(renderer *r,const char *path)
{
    char raw[128], generation, board, suffix[8]={0};
    r->pi_model[0]=0;
    FILE *f=path?fopen(path,"r"):NULL;
    if (!f) return;
    if (fgets(raw,sizeof raw,f) &&
        sscanf(raw,"Raspberry Pi %c Model %c%7s",&generation,&board,suffix)>=2 &&
        isdigit((unsigned char)generation) && (board=='A' || board=='B')) {
        int plus=!strcmp(suffix,"Plus") || !strcmp(suffix,"+");
        snprintf(r->pi_model,sizeof r->pi_model,"PI %c%c%s",generation,board,plus?"+":"");
    }
    fclose(f);
}

/* Firmware reports the installed capacity even when the GPU reserves RAM.
 * New-style Pi revision words are big endian. Bit 23 selects this layout
 * and bits 22..20 encode the memory size. Leave unknown values blank. */
static void welcome_ram(renderer *r,const char *path)
{
    static const char *const sizes[]={"256MB","512MB","1GB","2GB","4GB","8GB","16GB"};
    unsigned char raw[4];
    r->ram[0]=0;
    FILE *f=path?fopen(path,"rb"):NULL;
    if (!f) return;
    if (fread(raw,1,sizeof raw,f)==sizeof raw && fgetc(f)==EOF && !ferror(f) && (raw[1]&0x80)) {
        unsigned code=(raw[1]>>4)&7;
        if (code<sizeof sizes/sizeof sizes[0])
            snprintf(r->ram,sizeof r->ram,"%s",sizes[code]);
    }
    fclose(f);
}

static void welcome_release(renderer *r,const char *path)
{
    FILE *f=fopen(path?path:"/usr/share/avbanger/RELEASE_VERSION.md","r");
    char label[35];
    strcpy(r->release,"DEV");
    if (!f) return;
    if (fgets(label,sizeof label,f)) {
        size_t len=strcspn(label,"\r\n");
        if (len && len<=32 && strspn(label,"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ._-")==len) {
            memcpy(r->release,label,len);
            r->release[len]=0;
        }
    }
    fclose(f);
}

static void welcome_net_probe(char ip_out[32],char host_out[32])
{
    ip_out[0]=0; host_out[0]=0;
    char hn[64]={0};
    if (gethostname(hn,sizeof hn-1)==0) {
        char *dot=strchr(hn,'.'); if (dot) *dot=0;
        unsigned k=0;
        for (unsigned i=0; hn[i] && k<31; ++i)
            host_out[k++]=(char)toupper((unsigned char)hn[i]);
        host_out[k]=0;
    }
    struct ifaddrs *ifas=NULL;
    if (getifaddrs(&ifas)!=0) return;
    for (struct ifaddrs *a=ifas; a; a=a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family!=AF_INET) continue;
        if (!(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK)) continue;
        struct sockaddr_in *sin=(struct sockaddr_in *)a->ifa_addr;
        char buf[INET_ADDRSTRLEN]={0};
        if (!inet_ntop(AF_INET,&sin->sin_addr,buf,sizeof buf)) continue;
        if (!strncmp(buf,"127.",4) || !strncmp(buf,"169.254.",8)) continue;
        snprintf(ip_out,32,"%s",buf);
        if (!strncmp(a->ifa_name,"wlan",4) || !strncmp(a->ifa_name,"eth",3) || !strncmp(a->ifa_name,"en",2)) break;
    }
    freeifaddrs(ifas);
}

static void welcome_update(renderer *r,uint64_t now)
{
    if (!r->welcome) return;
    int state=r->shm?(int)atomic_load(&r->shm->serial_ready):0;
    int audio=r->shm?(int)atomic_load(&r->shm->hdmi_channels):0;
    int changed=0;
    if (r->tty_root && (state!=r->welcome_state || now>=r->welcome_usb_at)) {
        r->welcome_usb_at=now+1000000ULL;
        welcome_usb usb=usb_probe(r->tty_root,r->usb_bus);
        changed=usb.ports!=r->usb.ports || usb.unavailable!=r->usb.unavailable ||
                strcmp(usb.line[0],r->usb.line[0]) || strcmp(usb.line[1],r->usb.line[1]);
        r->usb=usb;
    }
    if (!r->welcome_net_at || now>=r->welcome_net_at) {
        r->welcome_net_at=now+2000000ULL;
        char ip[32], host[32];
        int sharing=access("/run/avb-smb-active",F_OK)==0;
        if(sharing!=r->sharing) { changed=1; r->sharing=sharing; }
        welcome_net_probe(ip,host);
        if (strcmp(ip,r->welcome_ip) || strcmp(host,r->welcome_host)) {
            snprintf(r->welcome_ip,sizeof r->welcome_ip,"%s",ip);
            snprintf(r->welcome_host,sizeof r->welcome_host,"%s",host);
            changed=1;
        }
    }
    if(!changed && state==r->welcome_state && audio==r->welcome_audio && r->s.mirror_on) return;
    r->welcome_state=state; r->welcome_audio=audio;
    memset(r->s.mirror_cells,0x60,512);
    welcome_line(&r->s,0,"AV_BANGER",1);
    char line[64];
    const char *name=r->monitor_name;
    if (!*name || !strcmp(name,"DISPLAY NAME UNAVAILABLE")) name="UNAVAILABLE";
    snprintf(line,sizeof line,"DISPLAY NAME: %s",name);
    welcome_line(&r->s,2,line,0);
    if(r->refresh_hz) snprintf(line,sizeof line,"  RESOLUTION: %dX%d @ %dHZ",r->s.native_w,r->s.native_h,r->refresh_hz);
    else snprintf(line,sizeof line,"  RESOLUTION: %dX%d",r->s.native_w,r->s.native_h);
    welcome_line(&r->s,3,line,0);
    if(audio) snprintf(line,sizeof line,"AUDIO DEVICE: HDMI %d CHANNELS",audio);
    else snprintf(line,sizeof line,"AUDIO DEVICE: HDMI INACTIVE");
    welcome_line(&r->s,4,line,0);
    if(!r->sharing) {
        welcome_line(&r->s,6,"FILE SHARING: OFF",0);
        snprintf(line,sizeof line,"IP: %s",r->welcome_ip[0]?r->welcome_ip:"NETWORK OFFLINE");
        welcome_line(&r->s,7,line,0);
    } else if(r->welcome_ip[0]) {
        if(r->welcome_host[0] && strlen(r->welcome_host)<=20) {
            snprintf(line,sizeof line,"SMB://%.20s.LOCAL",r->welcome_host);
            welcome_line(&r->s,6,line,0);
        } else welcome_line(&r->s,6,"SMB: HOSTNAME UNAVAILABLE",0);
        snprintf(line,sizeof line,"SMB://%s/AVBANGER",r->welcome_ip);
        welcome_line(&r->s,7,line,0);
    } else welcome_line(&r->s,6,"SMB: NETWORK OFFLINE",0);

    int ready=state==2 && (!r->tty_root || r->usb.ports);
    int missing=r->tty_root && !r->usb.ports && !r->usb.unavailable;
    r->s.welcome_color=ready?0x00ff00:missing?0xff0000:0xffff00;
    unsigned row=WELCOME_USB_ROW;
    welcome_line(&r->s,row++,ready?"USB SERIAL PORT: READY":"USB SERIAL PORT: NOT READY",0);
    welcome_line(&r->s,row++,r->tty_root?r->usb.line[0]:"USB SERIAL DEVICE UNKNOWN",0);
    if (r->usb.line[1][0]) welcome_line(&r->s,row++,r->usb.line[1],0);
    r->s.welcome_end=row;
    if (state==3) welcome_line(&r->s,row++,"GPIO SERIAL AVAILABLE",0);
    /* In the busiest layout use the spacer above the instructions. */
    if (row>12) row=12;
    welcome_line(&r->s,row+1,"RUN YOUR COCO MIRROR PROGRAM",1);
    welcome_line(&r->s,row+2,"OR SEND PRINT #-2 COMMANDS",1);
    snprintf(line,sizeof line,"%32s",r->release);
    size_t model_len=strlen(r->pi_model);
    size_t available=32-strlen(r->release);
    if (model_len && model_len<available) {
        memcpy(line,r->pi_model,model_len);
        size_t ram_len=strlen(r->ram);
        if (ram_len && model_len+1+ram_len<available)
            memcpy(line+model_len+1,r->ram,ram_len);
    }
    welcome_line(&r->s,15,line,0);
    r->s.mirror_on=1; r->s.mirror_valid=0; r->s.dirty=1;
}

/* The HDMI renderer and the headless live-bus probe share attachment, timekeeping,
 * command dispatch, bank handoff and reporting. The scripted golden uses fixed ticks. */
static void advance(renderer *r,const char *name,uint64_t start,uint64_t now,
                    uint64_t *attempt,unsigned fps)
{
    if (!r->shm && now>=*attempt) {
        *attempt=now+250000; r->shm=attach(name);
        if (r->shm) { r->holding=0; r->used=0; movie_set_shm(r->movie,r->shm); scene_apply(&r->s,(uint8_t[]){0x40,0}); }
    }
    if (r->shm) {
        uint32_t stamp=atomic_load(&r->shm->producer_ms);
        uint32_t ms=(uint32_t)(now/1000);
        if (stamp && ms-stamp>2000 && stamp-ms>50) {
            movie_set_shm(r->movie,NULL);
            munmap(r->shm,sizeof *r->shm); r->shm=NULL;
        }
    }
    unsigned due=(unsigned)((now-start)*60/1000000);
    while (r->tick<due) {
        ++r->tick;
        scene_tick(&r->s);
        if (r->shm) drain(r);
        finish_tick(r);
    }
    welcome_update(r,now);
    if (r->shm) publish(r,fps);
}

static int capture_bus(renderer *r,const char *name,const char *dir,unsigned ticks)
{
    if (mkdir(dir,0755) && errno!=EEXIST) { perror(dir); return 1; }
    char path[PATH_MAX];
    if (snprintf(path,sizeof path,"%s/last.png",dir)>=(int)sizeof path) return 1;
    uint64_t start=micros(),attempt=0;
    while (!quit && r->tick<ticks) {
        advance(r,name,start,micros(),&attempt,0);
        SDL_Delay(2);
    }
    return !save_png(path,scene_frame(&r->s));
}

static int live(renderer *r,const char *name)
{
    SDL_Window *w=NULL;
    SDL_Renderer *gpu=NULL;
    SDL_Texture *texture=NULL;
    int tw=0,th=0,terminal=-1, announce=0, opened=0, was_movie=0;
    const char *driver=getenv("SDL_VIDEODRIVER");
    int hotplug=((driver && !strcmp(driver,"kmsdrm")) || getenv("AVB_TEST_DRM_ROOT")) && !getenv("COCOWAR_WINDOWED");
    display_watch watch={0};
    uint64_t poll_at=0,retry_at=0;
    int setup=0;
    const char *setup_path=getenv("AVB_TEST_DRM_ROOT")?getenv("AVB_TEST_SETUP_PATH"):NULL;
    if(!setup_path) setup_path="/run/avb-local-setup";
#ifdef __linux__
    SDL_SetHint(SDL_HINT_RENDER_DRIVER,"opengles2");
#endif
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY,"0");
    uint64_t start=micros(), sample=start, attempt=0;
    unsigned frames=0,fps=0;
    const char *fd_env=getenv("COCOWAR_POINTER_FD");
    int pointer_fd=fd_env ? atoi(fd_env) : -1;
    while (!quit) {
        uint64_t now=micros();
        advance(r,name,start,now,&attempt,fps);
        if (hotplug && now>=poll_at) {
            poll_at=now+250000;
            int previous=setup;
            setup=access(setup_path,F_OK)==0;
            if ((!previous && setup) || (!setup && display_changed(&watch,display_signature(),now))) {
                fprintf(stderr,"avbvideo: %s\n",setup?"yielding display for setup":"HDMI connection changed; refreshing display");
                movie_reset_texture(r->movie);
                SDL_DestroyTexture(texture); texture=NULL;
                SDL_DestroyRenderer(gpu); gpu=NULL;
                SDL_DestroyWindow(w); w=NULL;
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
                retry_at=now;
            }
        }
        /* Keep draining the shared scene while the authenticated console owns KMS. */
        if (setup) { SDL_Delay(10); continue; }
        if (!gpu) {
            if (now<retry_at) { SDL_Delay(2); continue; }
            if (hotplug && (!display_connected() || display_signature()!=watch.accepted)) {
                retry_at=now+250000; SDL_Delay(2); continue;
            }
            retry_at=now+1000000;
            if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
                w=SDL_CreateWindow("AV_Banger",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                    960,600,getenv("COCOWAR_WINDOWED")?SDL_WINDOW_RESIZABLE:SDL_WINDOW_FULLSCREEN_DESKTOP);
                if(w) {
                    if(hotplug && !getenv("AVB_TEST_DRM_ROOT")) {
                        int pw,ph; SDL_DisplayMode wanted={0},chosen;
                        if(display_preferred_size(&pw,&ph)) {
                            wanted.w=pw; wanted.h=ph;
                            int display=SDL_GetWindowDisplayIndex(w);
                            if(SDL_GetClosestDisplayMode(display,&wanted,&chosen)) {
                                if(SDL_SetWindowDisplayMode(w,&chosen) || SDL_SetWindowFullscreen(w,SDL_WINDOW_FULLSCREEN))
                                    fprintf(stderr,"avbvideo: preferred mode: %s\n",SDL_GetError());
                            }
                        }
                    }
                    SDL_ShowCursor(SDL_DISABLE);
                    gpu=SDL_CreateRenderer(w,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
                    if(!gpu) gpu=SDL_CreateRenderer(w,-1,SDL_RENDERER_SOFTWARE);
                }
            }
            if(!gpu) {
                fprintf(stderr,"avbvideo: waiting for display: %s\n",SDL_GetError());
                SDL_DestroyWindow(w); w=NULL; SDL_QuitSubSystem(SDL_INIT_VIDEO);
                if(!hotplug) goto error;
                SDL_Delay(2); continue;
            }
            SDL_GetRendererOutputSize(gpu,&r->s.native_w,&r->s.native_h);
            fprintf(stderr,"avbvideo: display ready: %s %dx%d\n",SDL_GetCurrentVideoDriver(),r->s.native_w,r->s.native_h);
            display_name(r->monitor_name);
            SDL_DisplayMode active;
            r->refresh_hz=SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(w),&active)==0?active.refresh_rate:0;
            r->welcome_state=-1;
            if(!opened && r->s.mode==4) scene_mode(&r->s,4);
            opened=1;
            /* Retain the current canvas and mirror; future MODE 4 uses new native dimensions. */
            r->s.dirty=1; announce=1;
        }
        int ww,wh,width,height;
        SDL_GetWindowSize(w,&ww,&wh);
        SDL_GetRendererOutputSize(gpu,&width,&height);
        int tw_now=r->s.mirror_on?1024:r->s.w,th_now=r->s.mirror_on?768:r->s.h;
        SDL_Rect dst=avb_viewport(width,height,tw_now,th_now,r->s.aspect,r->s.mirror_on);
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            av_pointer_event(pointer_fd,&e,ww,wh,width,height,dst,tw_now,th_now);
            if (e.type==SDL_QUIT) quit=1;
            if (e.type==SDL_RENDER_TARGETS_RESET || e.type==SDL_RENDER_DEVICE_RESET) {
                movie_reset_texture(r->movie);
                SDL_DestroyTexture(texture); texture=NULL; r->s.dirty=1;
            }
        }
        if (movie_active(r->movie) && movie_draw(r->movie,gpu,width,height)) {
            was_movie=1;
            if (movie_overlay_on(r->movie) && !r->s.mirror_on) {
                if (!r->s.transparent_bg) { r->s.transparent_bg=1; r->s.dirty=1; }
                if (tw!=tw_now || th!=th_now || terminal!=r->s.mirror_on || !texture) {
                    SDL_DestroyTexture(texture); tw=tw_now; th=th_now; terminal=r->s.mirror_on;
                    texture=SDL_CreateTexture(gpu,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,tw,th);
                    if (!texture) goto display_error;
                    SDL_SetTextureScaleMode(texture,SDL_ScaleModeNearest);
                    r->s.dirty=1;
                }
                SDL_SetTextureBlendMode(texture,SDL_BLENDMODE_BLEND);
                if (r->s.dirty) {
                    SDL_Surface *f=scene_frame(&r->s);
                    if (SDL_UpdateTexture(texture,NULL,f->pixels,f->pitch)) goto display_error;
                }
                SDL_RenderCopy(gpu,texture,NULL,&dst);
            }
            SDL_RenderPresent(gpu);
            if (announce && r->shm) { atomic_fetch_add(&r->shm->display_epoch,1); announce=0; }
            ++frames;
            if (getenv("AVB_TEST_DRM_ROOT")) SDL_Delay(2);
            if (now-sample>=1000000) { fps=(unsigned)(frames*1000000ULL/(now-sample)); frames=0; sample=now; }
            continue;
        }
        if (was_movie) { was_movie=0; r->s.transparent_bg=0; r->s.dirty=1; }
        if (r->s.transparent_bg) { r->s.transparent_bg=0; r->s.dirty=1; }
        if (texture) SDL_SetTextureBlendMode(texture,SDL_BLENDMODE_NONE);
        if (tw!=tw_now || th!=th_now || terminal!=r->s.mirror_on || !texture) {
            SDL_DestroyTexture(texture); tw=tw_now; th=th_now; terminal=r->s.mirror_on;
            texture=SDL_CreateTexture(gpu,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,tw,th);
            if (!texture) goto display_error;
            SDL_SetTextureScaleMode(texture,r->s.mirror_on?SDL_ScaleModeLinear:SDL_ScaleModeNearest);
            r->s.dirty=1;
        }
        if (r->s.dirty) {
            SDL_Surface *f=scene_frame(&r->s);
            if (SDL_UpdateTexture(texture,NULL,f->pixels,f->pitch)) goto display_error;
        }
        unsigned border=r->s.pal[r->s.border];
        SDL_SetRenderDrawColor(gpu,border>>16,border>>8,border,255);
        SDL_RenderClear(gpu); SDL_RenderCopy(gpu,texture,NULL,&dst); SDL_RenderPresent(gpu);
        if (announce && r->shm) {
            atomic_fetch_add(&r->shm->display_epoch,1); announce=0;
        }
        ++frames;
        if (getenv("AVB_TEST_DRM_ROOT")) SDL_Delay(2);
        if (now-sample>=1000000) { fps=(unsigned)(frames*1000000ULL/(now-sample)); frames=0; sample=now; }
        continue;
display_error:
        if(!hotplug) goto error;
        fprintf(stderr,"avbvideo: display unavailable: %s\n",SDL_GetError());
        movie_reset_texture(r->movie);
        SDL_DestroyTexture(texture); texture=NULL;
        SDL_DestroyRenderer(gpu); gpu=NULL;
        SDL_DestroyWindow(w); w=NULL;
        SDL_QuitSubSystem(SDL_INIT_VIDEO); retry_at=now+1000000;
    }
    SDL_DestroyTexture(texture); SDL_DestroyRenderer(gpu); SDL_DestroyWindow(w); SDL_Quit();
    return 0;
error:
    fprintf(stderr,"avbvideo: %s\n",SDL_GetError()); SDL_Quit(); return 1;
}
int main(int argc,char **argv)
{
    const char *dir=NULL,*script=NULL,*bank="/sbdata/video",*name="/avbvideo";
    int mode=2; unsigned ticks=0;
    for (int i=1;i<argc;++i) {
        const char *arg=argv[i];
        if (++i==argc) goto usage;
        if (!strcmp(arg,"--bank")) bank=argv[i];
        else if (!strcmp(arg,"--shm")) name=argv[i];
        else if (!strcmp(arg,"--headless")) dir=argv[i];
        else if (!strcmp(arg,"--script")) script=argv[i];
        else if (!strcmp(arg,"--grab")) grab_dir=argv[i];
        else if (!strcmp(arg,"--pic")) pic_set_dirs(argv[i], NULL);
        else if (!strcmp(arg,"--ticks") || !strcmp(arg,"--canvas")) {
            char *end; long n=strtol(argv[i],&end,10);
            if (*end || n<0 || n>(!strcmp(arg,"--ticks")?1000000:AVB_MODE_COUNT-1)) goto usage;
            if (!strcmp(arg,"--ticks")) ticks=n; else mode=n;
        } else goto usage;
    }
    if ((script && !dir) || (dir && !script && !ticks)) goto usage;
    { const char *e=getenv("AVB_GRAB_DIR"); if (e && *e && !strcmp(grab_dir,"/sbdata/grab")) grab_dir=e;   /* --grab wins */
      e=getenv("AVB_GRAB_MAX"); if (e && atoi(e)>0) grab_max=atoi(e)>9999?9999:(unsigned)atoi(e); }
    signal(SIGTERM,stop); signal(SIGINT,stop);
    renderer *r=calloc(1,sizeof *r);
    if (!r || !scene_init(&r->s,1280,720,mode,bank)) return 1;
    r->movie=movie_create("/sbdata/movies");
    r->realtime=!script;
    if (dir) {
        r->tty_root=getenv("AVB_TEST_TTY_ROOT");
        r->usb_bus=getenv("AVB_TEST_USB_BUS");
    }
#ifdef __linux__
    if (!r->tty_root && !getenv("COCOWAR_WINDOWED")) {
        r->tty_root="/sys/class/tty";
        r->usb_bus="/sys/bus/usb/devices";
    }
#endif
    if (!script) {
        welcome_release(r,dir?getenv("AVB_TEST_RELEASE_FILE"):NULL);
        welcome_model(r,dir?getenv("AVB_TEST_MODEL_FILE"):"/proc/device-tree/model");
        welcome_ram(r,dir?getenv("AVB_TEST_REVISION_FILE"):"/proc/device-tree/system/linux,revision");
    }
    r->welcome=!script; r->welcome_state=-1;
    int rc=script ? headless(r,dir,ticks,script) : dir ? capture_bus(r,name,dir,ticks) : live(r,name);
    movie_destroy(r->movie); r->movie=NULL;
    if (r->shm) { r->shm->consumer_ms=0; munmap(r->shm,sizeof *r->shm); }
    if (r->loader) { SDL_WaitThread(r->loader,NULL); discard_bank(r->loaded_bank); }
    scene_free(&r->s); free(r);
    return rc;
usage:
    fprintf(stderr,"avbvideo [--bank DIR] [--canvas 0..12] [--shm /NAME] [--grab DIR] [--pic DIR] [--headless DIR [--script FILE] --ticks N]\n"); return 2;
}
