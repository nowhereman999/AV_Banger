/* song.c - see song.h */
#ifdef __linux__
#define _GNU_SOURCE
#endif
#include "song.h"
#include "midi.h"
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <dirent.h>

int song_type_of_file(const char *path)
{
    FILE *f = fopen(path, "rb"); if (!f) return SONG_GM;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 8 << 20) { fclose(f); return SONG_GM; }
    uint8_t *d = malloc((size_t)n); if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(d); return SONG_GM; }
    fclose(f);
    int gs = 0, xg = 0, bank = 0; long i = 14;
#define VLQ(p, v) do { v = 0; for (;;) { if (p >= e) goto next; uint8_t _b = d[p++]; v = v << 7 | (_b & 127); if (_b < 128) break; } } while (0)
    while (i + 8 <= n) {
        long ln = (long)d[i+4] << 24 | d[i+5] << 16 | d[i+6] << 8 | d[i+7], p = i + 8, e = p + ln, v; uint8_t rs = 0;
        if (e > n) e = n;
        while (p < e) {
            VLQ(p, v); if (p >= e) break;
            uint8_t b = d[p];
            if (b == 0xFF) { p += 2; VLQ(p, v); p += v; continue; }
            if (b == 0xF0 || b == 0xF7) {
                p++; VLQ(p, v);
                if (p + v <= e && v >= 1) {
                    if (d[p] == 0x41) for (long k = p; k + 1 < p + v; k++) if (d[k] == 0x42 && d[k+1] == 0x12) gs = 1;
                    if (d[p] == 0x43 && v > 2 && d[p+2] == 0x4C) xg = 1;
                }
                p += v; continue;
            }
            if (b & 0x80) { rs = b; p++; }
            int nn = (rs >> 4) == 0xC || (rs >> 4) == 0xD ? 1 : 2;
            if (p + nn > e) break;
            if (rs >> 4 == 0xB && d[p] == 0 && d[p+1]) bank = 1;
            if (rs >> 4 == 0xC && (rs & 15) == 9 && d[p]) bank = 1;
            p += nn;
        }
    next:
        i = i + 8 + ln;
    }
#undef VLQ
    free(d);
    return xg ? SONG_XG : (gs || bank) ? SONG_GS : SONG_GM;
}

static char sdir[512];
/* song N = first *.mid in the dir whose name starts with the number N (01-name.mid, 1.mid, 001.mid) */
#ifndef NO_MIDI
static int song_path(unsigned n, char *out, size_t sz)
{
    DIR *dp = opendir(sdir); if (!dp) return -1;
    struct dirent *de; int found = -1;
    while ((de = readdir(dp))) {
        const char *s = de->d_name; size_t L = strlen(s);
        if (!isdigit((unsigned char)s[0]) || L < 5 || strcasecmp(s + L - 4, ".mid")) continue;
        if ((unsigned)strtoul(s, NULL, 10) != n) continue;
        snprintf(out, sz, "%s/%s", sdir, s); found = 0; break;
    }
    closedir(dp);
    return found;
}
#endif
unsigned song_count(void)
{
    DIR *dp = opendir(sdir); if (!dp) return 0;
    struct dirent *de; unsigned c = 0;
    while ((de = readdir(dp))) {
        const char *s = de->d_name; size_t L = strlen(s);
        if (isdigit((unsigned char)s[0]) && L >= 5 && !strcasecmp(s + L - 4, ".mid")) c++;
    }
    closedir(dp); return c;
}

#ifdef NO_MIDI
unsigned song_buffer_underruns(void){return 0;}
int song_buffer_ready(uint32_t n){(void)n;return 1;}
void song_init(const char *d,const char *a,const char *b,int k){(void)a;(void)b;(void)k;snprintf(sdir,sizeof sdir,"%s",d);}
void song_shutdown(void){}
int song_play(unsigned n,int l){(void)n;(void)l;return -1;}
int song_play_at(unsigned n,int l,uint32_t v,int m){(void)n;(void)l;(void)v;(void)m;return -1;}
int song_seek(uint32_t v,int m){(void)v;(void)m;return -1;}
uint32_t song_now_ms(void){return 0;} uint32_t song_total_ms(void){return 0;}
int song_switch(unsigned n,int l,unsigned t){(void)n;(void)l;(void)t;return -1;}
void song_stop(unsigned t){(void)t;} void song_set_bank(const char *p){(void)p;} void song_pause(void){} void song_resume(void){}
void song_set_vol(uint8_t v){(void)v;} uint8_t song_vol(void){return 255;}
void song_set_tempo(uint8_t v){(void)v;} uint8_t song_tempo(void){return 100;}
int song_state(void){return SONG_STOP;} unsigned song_num(void){return 0;}
int song_type(void){return SONG_GM;} int song_loop(void){return 0;}
int song_font_ready(void){return 0;} int song_live_font(void){return -1;}
void song_render_hook(uint32_t n){(void)n;} void song_render_lock(void){} void song_render_unlock(void){}
void song_render_add(int32_t *a,uint32_t n,float g){(void)a;(void)n;(void)g;}
unsigned song_active_voices(void){return 0;} uint16_t song_peak(void){return 0;}
uint64_t song_rendered_frames(void){return 0;} uint64_t song_loop_count(void){return 0;}
#else
#include "vlc_song_engine.h"
#include <fluidsynth.h>
#include <pthread.h>
#include <stdatomic.h>
#include <math.h>
#include <time.h>
#include <limits.h>
#include <unistd.h>
#ifdef __linux__
#include <sched.h>
#endif

#define NO_FADE UINT_MAX
#define PCM_SLOTS 512u /* 1.49 s at 44.1 kHz; bounded, never delays effects */
#define PCM_BLOCK 128u
typedef struct {
    float pcm[PCM_BLOCK*2];
    unsigned n, voices, tempo;
    uint64_t frames, src, loops;
} song_pcm_t;
/* Worker owns engines and active lifetime. render_mx protects PCM queue,
 * publication and audible position; it is never held during synthesis.
 * Audio holds only this short queue lock; no synth, seek, allocation or I/O
 * is performed under it. Priority inheritance prevents producer preemption
 * from turning a queue publication into a dropped audio block. */
typedef struct song_context {
    midi_schedule_t schedule;
    vlc_song_engine_t *engine[2];
    unsigned current;
    int ready[2], looping;
    uint64_t loops;
    song_pcm_t pcm[PCM_SLOTS];
    unsigned read, write, offset, count;
    int eof, primed;
} song_context_t;
static pthread_mutex_t render_mx;
static pthread_once_t render_once=PTHREAD_ONCE_INIT;
static void render_mutex_init(void){
    pthread_mutexattr_t a;pthread_mutexattr_init(&a);
    pthread_mutexattr_setprotocol(&a,PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&render_mx,&a);pthread_mutexattr_destroy(&a);
}
static pthread_mutex_t request_mx=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t request_cv=PTHREAD_COND_INITIALIZER;
static pthread_t worker_id;
static atomic_int worker_started;
static int quitting, pending_number=-1, pending_loop, pending_hold;
/* bank switch (sfbank.c): the next song uses pending_bank_path; the stopped/playing song is dropped */
static int pending_bank; static char pending_bank_path[1024];
/* 1.4: start position of the pending song, and a pending seek of the active one (request_mx) */
static uint32_t pending_start, seek_val; static int pending_start_mode, pending_has_start, seek_mode, seek_wanted;
static atomic_uint_fast64_t reported_src, total_src;
static unsigned generation;
static song_context_t *active;
static char bank_path[1024];
static unsigned mixer_rate=44100, render_cores=1;
static atomic_int state=SONG_STOP, number, type, looping, font_ready;
static atomic_uint volume=255, tempo=100, fade_request=NO_FADE;
static atomic_int transport_request;
static atomic_int switching; /* song_switch pending: a finished fade reports LOADING */ /* 1=pause, 2=resume; latest command wins */
static atomic_uint peak_value, voice_count;
static atomic_uint_fast64_t reported_frames,reported_loops;
static uint64_t fade_total,fade_left;
static atomic_uint pcm_starves;
unsigned song_buffer_underruns(void){return atomic_load(&pcm_starves);}

static void context_delete(song_context_t *c){
    if(!c)return;
    vlc_song_engine_delete(c->engine[0]);vlc_song_engine_delete(c->engine[1]);
    midi_schedule_free(&c->schedule);free(c);
}
static song_context_t *context_new(const char *path,int loop,char *err,size_t cap){
    song_context_t *c=calloc(1,sizeof *c);if(!c){snprintf(err,cap,"allocation failed");return NULL;}
    if(midi_schedule_load(path,&c->schedule,err,cap)){context_delete(c);return NULL;}
    if(!c->schedule.total_frames){snprintf(err,cap,"MIDI has no renderable duration");context_delete(c);return NULL;}
    c->looping=!!loop;
    c->engine[0]=vlc_song_engine_new_parallel(&c->schedule,bank_path,mixer_rate,render_cores,err,cap);
    if(!c->engine[0]){context_delete(c);return NULL;}c->ready[0]=1;
    if(loop){c->engine[1]=vlc_song_engine_new_parallel(&c->schedule,bank_path,mixer_rate,render_cores,err,cap);
        if(!c->engine[1]){context_delete(c);return NULL;}c->ready[1]=1;}
    return c;
}
static void wake_worker(void){pthread_cond_signal(&request_cv);}
#define SRC_RATE 44100u                       /* schedule frames (song time) */
static const char *pos_text(uint64_t f){static char b[32];uint64_t ms=f*1000/SRC_RATE;
    snprintf(b,sizeof b,"%u:%02u.%03u",(unsigned)(ms/60000),(unsigned)(ms/1000%60),(unsigned)(ms%1000));return b;}
/* position request -> schedule frame: 0 ok, 1 = at/past the end of a song that does not loop */
static int resolve_pos(const midi_schedule_t *s,int loop,uint32_t val,int mode,uint64_t *f){
    uint64_t tot=s->total_frames;
    if(mode==1)*f=tot*(val>10000?10000:val)/10000;else *f=(uint64_t)val*SRC_RATE/1000;
    if(tot&&*f>=tot){if(!loop)return 1;*f%=tot;}
    return 0;
}
/* Worker-only seek: silence/reprime the queue, then chase outside its lock. */
static void seek_active(uint32_t val,int mode,unsigned g){
    song_context_t *c=active;          /* only the worker replaces / deletes active */
    int st=atomic_load(&state);
    if(!c||(st!=SONG_PLAY&&st!=SONG_PAUSE)){plat_log("song seek ignored: no song playing");return;}
    uint64_t f;int rr=resolve_pos(&c->schedule,c->looping,val,mode,&f);
    if(rr>0){plat_log("song %d: seek to the end: song stops",atomic_load(&number));
        pthread_mutex_lock(&request_mx);if(g==generation)atomic_store(&fade_request,0);pthread_mutex_unlock(&request_mx);return;}
    vlc_song_chase_t *ch=vlc_song_chase_new(&c->schedule,f);
    if(!ch){plat_log("song seek: out of memory");return;}
    pthread_mutex_lock(&render_mx);
    c->read=c->write=c->offset=c->count=0;c->eof=c->primed=0;
    pthread_mutex_unlock(&render_mx);
    vlc_song_engine_t *e=c->engine[c->current];vlc_song_engine_seek(e,ch);
    atomic_store(&reported_frames,vlc_song_engine_frames(e));atomic_store(&reported_src,f);
    plat_log("song %d: seek to %s (%u chase events, %u notes restarted)",atomic_load(&number),pos_text(f),vlc_song_chase_events(ch),vlc_song_chase_notes(ch));
    vlc_song_chase_free(ch);
}
static void deadline(struct timespec *t){clock_gettime(CLOCK_REALTIME,t);t->tv_nsec+=20000000;
    if(t->tv_nsec>=1000000000){t->tv_nsec-=1000000000;t->tv_sec++;}}
/* Worker-only synthesis. No render_mx held during FluidSynth/peak-guard work.
 * active lifetime belongs to this worker; consumer cannot delete/swap it. */
static int fill_pcm(void){
    song_context_t *c=active;
    if(!c || atomic_load(&state)!=SONG_PLAY)return 0;
    pthread_mutex_lock(&render_mx);
    int room=c->count<PCM_SLOTS && !c->eof;
    pthread_mutex_unlock(&render_mx);
    if(!room)return 0;
    vlc_song_engine_t *e=c->engine[c->current];
    if(vlc_song_engine_ended(e)){
        if(!c->looping){pthread_mutex_lock(&render_mx);c->eof=1;c->primed=1;pthread_mutex_unlock(&render_mx);return 0;}
        unsigned next=1-c->current;
        if(!c->ready[next])return 0;
        c->ready[c->current]=0;c->current=next;c->loops++;e=c->engine[next];
    }
    song_pcm_t b; b.tempo=atomic_load(&tempo);
    b.n=(unsigned)vlc_song_engine_read(e,b.pcm,PCM_BLOCK,b.tempo);
    b.frames=vlc_song_engine_frames(e);b.src=vlc_song_engine_source_frame(e);
    b.voices=vlc_song_engine_voices(e);b.loops=c->loops;
    pthread_mutex_lock(&render_mx);
    if(b.n){c->pcm[c->write]=b;c->write=(c->write+1)%PCM_SLOTS;c->count++;}
    if(vlc_song_engine_failed(e)||(!b.n&&!c->looping))c->eof=1;
    /* Start once 1/4 second is ready; spare capacity absorbs busy passages. */
    if(c->count>=mixer_rate/4/PCM_BLOCK || c->eof)c->primed=1;
    pthread_mutex_unlock(&render_mx);
    return b.n!=0;
}
static void song_worker_cpu(void){
    render_cores=1;
#ifdef __linux__
    pthread_setname_np(pthread_self(),"avb-midi-song");
    cpu_set_t allowed,selected;CPU_ZERO(&allowed);CPU_ZERO(&selected);
    if(!pthread_getaffinity_np(pthread_self(),sizeof allowed,&allowed)){
        int count=CPU_COUNT(&allowed),wanted=count>=4?2:1;
        const char *n=getenv("AVB_MIDI_CORES");if(n)wanted=atoi(n);
        if(wanted<1)wanted=1;
        if(wanted>2)wanted=2;
        if(wanted>count)wanted=count;
        const char *v=getenv("AVB_MIDI_CPU");
        if(v&&atoi(v)>=0){int cpu=atoi(v);wanted=1;
            if(cpu<CPU_SETSIZE&&CPU_ISSET(cpu,&allowed))CPU_SET(cpu,&selected);
        }else if(!v){
            for(int i=CPU_SETSIZE-1;i>=0&&CPU_COUNT(&selected)<wanted;i--)
                if(CPU_ISSET(i,&allowed))CPU_SET(i,&selected);
        }
        if(CPU_COUNT(&selected))pthread_setaffinity_np(pthread_self(),sizeof selected,&selected);
        render_cores=(unsigned)wanted;
        /* FluidSynth's helper inherits this worker's last-two-CPU mask. Its
         * priority is normal; only the independent PCM consumer is realtime. */
        plat_log("songs: buffered PCM worker, %u synthesis core(s)",render_cores);
    }
#endif
}
static void *worker(void *unused){
    (void)unused;
    song_worker_cpu();
    int produced=0;
    for(;;){
        int n=-1,loop=0;unsigned g=0;
        pthread_mutex_lock(&request_mx);
        if(!produced&&!quitting&&pending_number<0&&!pending_bank&&!seek_wanted){struct timespec t;deadline(&t);pthread_cond_timedwait(&request_cv,&request_mx,&t);}
        if(quitting){pthread_mutex_unlock(&request_mx);break;}
        if(pending_bank){                  /* bank switch: drop the song's engines (they hold the old bank) */
            snprintf(bank_path,sizeof bank_path,"%s",pending_bank_path);pending_bank=0;
            pthread_mutex_lock(&render_mx);song_context_t *old=active;active=NULL;
            atomic_store(&state,SONG_STOP);atomic_store(&voice_count,0);atomic_store(&font_ready,0);
            fade_total=fade_left=0;atomic_store(&fade_request,NO_FADE);pthread_mutex_unlock(&render_mx);
            pthread_mutex_unlock(&request_mx);
            context_delete(old);
            plat_log("songs: bank %s (the song stopped)",bank_path);
            continue;
        }
        int hold=0,has_start=0,smode=0,sk=0,skmode=0;uint32_t sval=0,skval=0;
        if(pending_number>=0){n=pending_number;loop=pending_loop;hold=pending_hold;pending_number=-1;pending_hold=0;g=generation;
            has_start=pending_has_start;sval=pending_start;smode=pending_start_mode;pending_has_start=0;}
        else if(seek_wanted){sk=1;skval=seek_val;skmode=seek_mode;seek_wanted=0;g=generation;}
        pthread_mutex_unlock(&request_mx);
        if(sk){seek_active(skval,skmode,g);continue;}
        if(n>=0){
            char path[1024],error[256];song_context_t *fresh=NULL;
            int kind=SONG_GM;
            if(song_path((unsigned)n,path,sizeof path))snprintf(error,sizeof error,"song not found");
            else {kind=song_type_of_file(path);fresh=context_new(path,loop,error,sizeof error);}
            char from[128]="";
            if(fresh&&has_start){                /* 1.4 start position: chase the fresh engine before it is published */
                uint64_t f;int rr=resolve_pos(&fresh->schedule,loop,sval,smode,&f);
                if(rr>0){plat_log("song %d: start position is past the end: not started",n);context_delete(fresh);fresh=NULL;snprintf(error,sizeof error,"not started");}
                else if(f){vlc_song_chase_t *ch=vlc_song_chase_new(&fresh->schedule,f);
                    if(ch){vlc_song_engine_seek(fresh->engine[fresh->current],ch);
                        snprintf(from,sizeof from," from %s (%u chase events, %u notes restarted)",pos_text(f),vlc_song_chase_events(ch),vlc_song_chase_notes(ch));
                        vlc_song_chase_free(ch);}}
            }
            pthread_mutex_lock(&request_mx);
            /* song_switch: keep the old song fading until it stops, then swap */
            while(hold&&!quitting&&g==generation&&pending_number<0&&atomic_load(&state)==SONG_PLAY){
                pthread_mutex_unlock(&request_mx);
                if(!fill_pcm())usleep(1000);
                pthread_mutex_lock(&request_mx);}
            int cancelled=quitting||g!=generation||pending_number>=0;
            if(!cancelled){
                pthread_mutex_lock(&render_mx);
                song_context_t *old=active;active=fresh;fresh=NULL;
                fade_total=fade_left=0;atomic_store(&fade_request,NO_FADE);
                atomic_store(&voice_count,0);atomic_store(&reported_loops,0);
                atomic_store(&reported_frames,active?vlc_song_engine_frames(active->engine[active->current]):0);
                atomic_store(&reported_src,active?vlc_song_engine_source_frame(active->engine[active->current]):0);
                atomic_store(&total_src,active?active->schedule.total_frames:0);
                atomic_store(&type,kind);atomic_store(&looping,loop);atomic_store(&number,n);atomic_store(&switching,0);
                atomic_store(&font_ready,active!=NULL);atomic_store(&state,active?SONG_PLAY:SONG_STOP);
                pthread_mutex_unlock(&render_mx);
                pthread_mutex_unlock(&request_mx);
                context_delete(old);
                if(active)plat_log("song %d: VLC schedule, native DLS, %llu frames%s%s",n,
                    (unsigned long long)active->schedule.total_frames,loop?", loop":"",from);
                else plat_log("song %d: %s",n,error);
            }else pthread_mutex_unlock(&request_mx);
            context_delete(fresh);
            continue;
        }
        produced=fill_pcm();
        /* Rebuild an exhausted loop renderer off the audio thread. The fresh
         * instance has pristine controllers, internal sample buffers and FX. */
        pthread_mutex_lock(&render_mx);
        song_context_t *c=active;int slot=-1;vlc_song_engine_t *old=NULL;
        if(c&&c->looping&&atomic_load(&state)==SONG_PLAY){
            unsigned spare=1-c->current;
            if(!c->ready[spare]){slot=(int)spare;old=c->engine[spare];c->engine[spare]=NULL;}
        }
        pthread_mutex_unlock(&render_mx);
        if(slot>=0){
            vlc_song_engine_delete(old);char error[256];
            vlc_song_engine_t *fresh=vlc_song_engine_new_parallel(&c->schedule,bank_path,mixer_rate,render_cores,error,sizeof error);
            pthread_mutex_lock(&render_mx);
            c->engine[slot]=fresh;c->ready[slot]=fresh!=NULL;
            if(!fresh){int expected=SONG_PLAY;atomic_compare_exchange_strong(&state,&expected,SONG_STOP);atomic_store(&voice_count,0);}
            pthread_mutex_unlock(&render_mx);
            if(!fresh)plat_log("song loop: %s",error);
        }
    }
    return NULL;
}

void song_init(const char *dir,const char *gm,const char *gs,int keep_both){
    (void)keep_both;
    pthread_once(&render_once,render_mutex_init);
    if(worker_started)song_shutdown();
    snprintf(sdir,sizeof sdir,"%s",dir?dir:"");
    snprintf(bank_path,sizeof bank_path,"%s",gs&&gs[0]?gs:gm?gm:"");
    unsigned rate=midi_output_rate();if(!rate){plat_log("songs: MIDI disabled");return;}
    mixer_rate=rate;
    atomic_store(&pcm_starves,0);
    quitting=0;pending_number=-1;generation++;active=NULL;
    atomic_store(&state,SONG_STOP);atomic_store(&font_ready,0);atomic_store(&voice_count,0);
    atomic_store(&number,0);atomic_store(&type,SONG_GM);atomic_store(&looping,0);atomic_store(&peak_value,0);
    atomic_store(&reported_frames,0);atomic_store(&reported_loops,0);atomic_store(&volume,255);atomic_store(&tempo,100);
    atomic_store(&transport_request,0);atomic_store(&fade_request,NO_FADE);
    if(pthread_create(&worker_id,NULL,worker,NULL)){plat_log("songs: worker creation failed");return;}
    worker_started=1;
    plat_log("songs: VLC-compatible engine, %u Hz mixer, bank %s (%u files)",mixer_rate,bank_path,song_count());
}
void song_shutdown(void){
    if(!worker_started)return;
    pthread_mutex_lock(&request_mx);quitting=1;generation++;pending_number=-1;pthread_cond_signal(&request_cv);pthread_mutex_unlock(&request_mx);
    pthread_join(worker_id,NULL);worker_started=0;
    pthread_mutex_lock(&render_mx);song_context_t *old=active;active=NULL;atomic_store(&state,SONG_STOP);
    atomic_store(&voice_count,0);atomic_store(&font_ready,0);pthread_mutex_unlock(&render_mx);context_delete(old);
}
void song_set_bank(const char *path){
    if(!worker_started||!path)return;
    pthread_mutex_lock(&request_mx);
    snprintf(pending_bank_path,sizeof pending_bank_path,"%s",path);pending_bank=1;
    generation++;pending_number=-1;pending_hold=0;seek_wanted=0;atomic_store(&switching,0);
    pthread_cond_signal(&request_cv);pthread_mutex_unlock(&request_mx);
}
int song_play(unsigned n,int loop){return song_play_at(n,loop,0,-1);}
int song_play_at(unsigned n,int loop,uint32_t val,int mode){
    if(!worker_started||!n||n>255)return -1;
    pthread_mutex_lock(&request_mx);
    if(quitting){pthread_mutex_unlock(&request_mx);return -1;}
    pending_has_start=mode>=0&&(val||mode==1);pending_start=val;pending_start_mode=mode<0?0:mode;seek_wanted=0;
    atomic_store(&total_src,0);atomic_store(&reported_src,0);
    generation++;pending_number=(int)n;pending_loop=!!loop;pending_hold=0;atomic_store(&switching,0);
    atomic_store(&number,(int)n);atomic_store(&looping,!!loop);atomic_store(&state,SONG_LOADING);atomic_store(&font_ready,0);
    atomic_store(&transport_request,0);atomic_store(&fade_request,NO_FADE);
    pthread_cond_signal(&request_cv);pthread_mutex_unlock(&request_mx);return 0;
}
int song_switch(unsigned n,int loop,unsigned tenths){
    if(!worker_started||!n||n>255)return -1;
    pthread_mutex_lock(&request_mx);
    if(quitting){pthread_mutex_unlock(&request_mx);return -1;}
    if(!tenths||atomic_load(&state)!=SONG_PLAY){pthread_mutex_unlock(&request_mx);return song_play(n,loop);}
    pending_has_start=0;seek_wanted=0;
    generation++;pending_number=(int)n;pending_loop=!!loop;pending_hold=1;atomic_store(&switching,1);
    atomic_store(&transport_request,0);atomic_store(&fade_request,tenths);
    pthread_cond_signal(&request_cv);pthread_mutex_unlock(&request_mx);return 0;
}
void song_stop(unsigned tenths){
    pthread_mutex_lock(&request_mx);generation++;pending_number=-1;pending_hold=0;atomic_store(&switching,0);
    if(atomic_load(&state)==SONG_LOADING){atomic_store(&state,SONG_STOP);atomic_store(&voice_count,0);}
    atomic_store(&fade_request,tenths);pthread_cond_signal(&request_cv);pthread_mutex_unlock(&request_mx);
}
int song_seek(uint32_t val,int mode){
    if(!worker_started)return -1;
    pthread_mutex_lock(&request_mx);
    int st=atomic_load(&state),r=0;
    if(pending_number>=0&&!pending_hold){pending_has_start=1;pending_start=val;pending_start_mode=mode;}   /* still loading: start there */
    else if(st==SONG_PLAY||st==SONG_PAUSE||st==SONG_LOADING){seek_wanted=1;seek_val=val;seek_mode=mode;pthread_cond_signal(&request_cv);}
    else r=-1;
    pthread_mutex_unlock(&request_mx);
    return r;
}
uint32_t song_now_ms(void){int s=atomic_load(&state);if(s!=SONG_PLAY&&s!=SONG_PAUSE)return 0;
    uint64_t f=atomic_load(&reported_src),t=atomic_load(&total_src);if(t&&f>t)f=t;return (uint32_t)(f*1000/SRC_RATE);}
uint32_t song_total_ms(void){int s=atomic_load(&state);if(s!=SONG_PLAY&&s!=SONG_PAUSE)return 0;return (uint32_t)(atomic_load(&total_src)*1000/SRC_RATE);}
void song_pause(void){atomic_store(&transport_request,1);}
void song_resume(void){atomic_store(&transport_request,2);}
void song_set_vol(uint8_t v){atomic_store(&volume,v);}uint8_t song_vol(void){return (uint8_t)atomic_load(&volume);}
void song_set_tempo(uint8_t p){if(!p)p=100;if(p<10)p=10;atomic_store(&tempo,p);}
uint8_t song_tempo(void){return (uint8_t)atomic_load(&tempo);}
int song_state(void){return atomic_load(&state);}unsigned song_num(void){return (unsigned)atomic_load(&number);}
int song_type(void){return atomic_load(&type);}int song_loop(void){return atomic_load(&looping);}
int song_font_ready(void){return atomic_load(&font_ready);}int song_live_font(void){return -1;}
unsigned song_active_voices(void){int s=atomic_load(&state);return s==SONG_PLAY||s==SONG_PAUSE?atomic_load(&voice_count):0;}
uint16_t song_peak(void){return (uint16_t)atomic_exchange(&peak_value,0);}
uint64_t song_rendered_frames(void){return atomic_load(&reported_frames);}
uint64_t song_loop_count(void){return atomic_load(&reported_loops);}
/* Kept for source compatibility; live MIDI no longer shares the song synth. */
void song_render_hook(uint32_t n){(void)n;}void song_render_lock(void){}void song_render_unlock(void){}

/* Offline render tools may wait for PCM; the real-time mixer never waits for it. */
int song_buffer_ready(uint32_t n){
    if(!worker_started)return 1;
    pthread_mutex_lock(&render_mx);
    song_context_t *c=active;
    int ready=atomic_load(&state)!=SONG_PLAY || !c || c->eof ||
        (c->primed && (uint64_t)c->count*PCM_BLOCK-c->offset>=n);
    pthread_mutex_unlock(&render_mx);return ready;
}

static void finish_playback(void){int expected=SONG_PLAY;atomic_compare_exchange_strong(&state,&expected,atomic_load(&switching)?SONG_LOADING:SONG_STOP);atomic_store(&voice_count,0);fade_total=fade_left=0;}
void song_render_add(int32_t *acc,uint32_t frames,float bus_gain){
    if(!worker_started)return;
    /* Producer holds this PI lock only to publish/copy queue metadata. */
    pthread_mutex_lock(&render_mx);
    song_context_t *c=active;int st=atomic_load(&state);
    unsigned request=atomic_exchange(&fade_request,NO_FADE);
    if(request!=NO_FADE&&(st==SONG_PLAY||st==SONG_PAUSE)){
        if(!request||st==SONG_PAUSE){int expected=st;atomic_compare_exchange_strong(&state,&expected,SONG_STOP);atomic_store(&voice_count,0);fade_total=fade_left=0;st=SONG_STOP;}
        else {uint64_t nf=(uint64_t)request*mixer_rate/10;
            if(!fade_total)fade_total=fade_left=nf;
            else if(nf<fade_left){fade_total=nf*fade_total/fade_left;fade_left=nf;} /* shorter fade continues from the current gain */
        }
    }
    int transport=atomic_exchange(&transport_request,0);
    if(transport==1&&st==SONG_PLAY){int expected=SONG_PLAY;if(atomic_compare_exchange_strong(&state,&expected,SONG_PAUSE))st=SONG_PAUSE;}
    if(transport==2&&st==SONG_PAUSE){int expected=SONG_PAUSE;if(atomic_compare_exchange_strong(&state,&expected,SONG_PLAY))st=SONG_PLAY;}
    if(!c||st!=SONG_PLAY){pthread_mutex_unlock(&render_mx);return;}
    float base_gain=bus_gain*(float)atomic_load(&volume)/255.f*32767.f;
    size_t done=0;float peak=0;
    if(!c->primed){pthread_mutex_unlock(&render_mx);wake_worker();return;}
    while(done<frames&&atomic_load(&state)==SONG_PLAY){
        if(!c->count){
            if(c->eof)finish_playback();
            else {atomic_fetch_add(&pcm_starves,1);c->primed=0;}
            break;
        }
        song_pcm_t *b=&c->pcm[c->read];
        unsigned want=b->n-c->offset;if(want>frames-done)want=(unsigned)(frames-done);
        if(fade_total&&want>fade_left)want=(unsigned)fade_left;
        if(!want){finish_playback();break;}
        for(unsigned i=0;i<want;i++){
            float g=base_gain;if(fade_total){g*=(float)fade_left/(float)fade_total;fade_left--;}
            unsigned at=2*(c->offset+i);
            float l=b->pcm[at]*g,r=b->pcm[at+1]*g;
            acc[2*(done+i)]+=(int32_t)lrintf(l);acc[2*(done+i)+1]+=(int32_t)lrintf(r);
            float p=fmaxf(fabsf(l),fabsf(r));if(p>peak)peak=p;
        }
        c->offset+=want;done+=want;
        uint64_t remaining=b->n-c->offset;
        atomic_store(&reported_frames,b->frames-remaining);
        atomic_store(&reported_src,b->src-remaining*SRC_RATE*b->tempo/(mixer_rate*100ULL));
        atomic_store(&reported_loops,b->loops);atomic_store(&voice_count,b->voices);
        if(c->offset==b->n){c->offset=0;c->read=(c->read+1)%PCM_SLOTS;c->count--;}
        if(fade_total&&!fade_left){finish_playback();break;}
    }
    wake_worker();
    unsigned pk=peak>65535?65535:(unsigned)peak,old=atomic_load(&peak_value);
    while(pk>old&&!atomic_compare_exchange_weak(&peak_value,&old,pk)){}
    pthread_mutex_unlock(&render_mx);
}
#endif
