/* Offline audio regression harness. Links the real song/mixer/protocol/music
 * cores; only platform timing/logging/locking is supplied here. No ALSA/UART. */
#define _POSIX_C_SOURCE 200809L
#include "../src/song.h"
#include "../src/midi.h"
#include "../src/mixer.h"
#include "../src/music.h"
#include "../src/protocol.h"
#include "../src/midi_schedule.h"
#include "../src/vlc_song_engine.h"
#include <dirent.h>
#include <strings.h>
#include <ctype.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

static pthread_mutex_t mx=PTHREAD_MUTEX_INITIALIZER;
static atomic_int decoder_run=1;
static uint32_t rate=44100;
void plat_lock(void){pthread_mutex_lock(&mx);}
void plat_unlock(void){pthread_mutex_unlock(&mx);}
uint32_t plat_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint32_t)(t.tv_sec*1000+t.tv_nsec/1000000);}
void plat_log(const char *f,...){va_list a;va_start(a,f);vfprintf(stderr,f,a);va_end(a);fputc('\n',stderr);}
static void nap(void){struct timespec t={0,2000000};nanosleep(&t,NULL);}
static void check(int ok,const char *s){if(!ok){fprintf(stderr,"FAIL %s\n",s);exit(1);}}
static void *decode(void *unused){(void)unused;while(atomic_load(&decoder_run)){if(!music_service())nap();}return NULL;}
static void await_song(void){uint32_t start=plat_ms();while(song_state()==SONG_LOADING&&plat_ms()-start<10000)nap();check(song_state()==SONG_PLAY,"song load completed");}
static void render32(int32_t *p,uint32_t n){
    uint32_t start=plat_ms();while(!song_buffer_ready(n)&&plat_ms()-start<10000)nap();
    check(song_buffer_ready(n),"song PCM ready for offline read");
    memset(p,0,n*2*sizeof(*p));song_render_add(p,n,1.f);
}
static int nonzero32(const int32_t *p,uint32_t n){for(uint32_t i=0;i<n*2;i++)if(p[i])return 1;return 0;}
static int nonzero16(const int16_t *p,uint32_t n){for(uint32_t i=0;i<n*2;i++)if(p[i])return 1;return 0;}
static uint8_t reply[256];static unsigned reply_n;
static void capture(void *ctx,const uint8_t *b,unsigned n){(void)ctx;memcpy(reply,b,n);reply_n=n;}
static void feed(proto_t *p,const uint8_t *b,unsigned n){for(unsigned i=0;i<n;i++)proto_feed(p,b[i],plat_ms());}
static void command(proto_t *p,unsigned c,const uint8_t *b,unsigned n){uint8_t f[259];unsigned count=proto_build(f,(uint8_t)c,b,(uint8_t)n);reply_n=0;feed(p,f,count);}

static void behavior_tests(void){
    int32_t a[882];int16_t b[882],reference[882];
    proto_t proto;proto_init(&proto,capture,NULL);
    const uint8_t start[]={0x60,2,1};feed(&proto,start,sizeof start);await_song();
    render32(a,441);check(nonzero32(a,441),"song output audible");
    const uint8_t pause[]={0x62};feed(&proto,pause,1);uint64_t position=song_rendered_frames();
    render32(a,441);check(!nonzero32(a,441),"pause silences output");check(song_rendered_frames()==position,"pause freezes transport");
    command(&proto,MX_SONG_STATUS,NULL,0);check(reply_n==8&&(reply[3]&127)==SONG_PAUSE,"song status frame preserves pause state");
    command(&proto,MX_SONG_RESUME,NULL,0);render32(a,441);check(nonzero32(a,441),"resume restores held notes");
    const uint8_t resume_pause[]={0x63,0x62};feed(&proto,resume_pause,sizeof resume_pause);
    position=song_rendered_frames();render32(a,441);
    check(song_state()==SONG_PAUSE&&!nonzero32(a,441)&&song_rendered_frames()==position,"same-packet resume then pause is last-wins");
    const uint8_t pause_resume[]={0x62,0x63};feed(&proto,pause_resume,sizeof pause_resume);render32(a,441);
    check(song_state()==SONG_PLAY&&nonzero32(a,441),"same-packet pause then resume is last-wins");
    uint8_t volume=0;command(&proto,MX_SONG_VOL,&volume,1);render32(a,441);check(!nonzero32(a,441),"song volume zero silences only song bus");

    /* One looping sample is unaffected by song or MIDI volume controls. */
    int16_t *sfx=malloc(441*2*sizeof(*sfx));check(sfx!=NULL,"sample allocation");
    for(unsigned i=0;i<882;i++)sfx[i]=1000;
    check(mixer_set_sfx(1,sfx,441)==0,"register sample");
    mixer_set_limiter(0);mixer_set_master(255);mixer_set_aux(midi_render_add);
    midi_set_vol(0);mixer_play_sfx(0,1,255,1);mixer_render(reference,441);
    check(nonzero16(reference,441),"sample mixing remains audible with MIDI/song muted");
    const uint8_t settings[]={0x64,255,0x65,150,0x62};feed(&proto,settings,sizeof settings);
    mixer_render(b,441);check(!memcmp(reference,b,sizeof b),"song controls do not change looping sample PCM");
    command(&proto,MX_SONG_STATUS,NULL,0);check(reply_n==8&&reply[5]==255&&reply[6]==150,"short volume/tempo commands retain status fields");
    song_resume();mixer_render(b,441);
    check(song_state()==SONG_PLAY&&!memcmp(reference,b,sizeof b),"MIDI bus mute silences active song but preserves samples");
    song_pause();mixer_render(b,441);
    mixer_stop_all();

    /* Live raw MIDI uses its own synth and remains audible while song paused. */
    midi_set_vol(255);const uint8_t live[]={0x5c,5,0xc0,81,0x90,60,100};feed(&proto,live,sizeof live);
    int live_audio=0;for(unsigned i=0;i<20;i++){mixer_render(b,441);live_audio|=nonzero16(b,441);}
    check(live_audio,"live MIDI plays while song paused");
    const uint8_t panic[]={0x5e};feed(&proto,panic,1);check(song_state()==SONG_PAUSE,"live MIDI panic leaves song transport alone");

    /* Real streamed WAV music also remains independent of song/MIDI volume. */
    midi_set_vol(0);song_set_vol(0);music_play(1,1);int music_audio=0;
    uint32_t deadline=plat_ms()+3000;
    while(plat_ms()<deadline&&!music_audio){mixer_render(b,441);music_audio|=nonzero16(b,441);nap();}
    check(music_state()==MUS_PLAY&&music_audio,"streamed WAV music survives muted MIDI/song buses");
    mixer_set_music_vol(0);mixer_render(b,441);check(!nonzero16(b,441),"music volume is independent");
    music_stop();mixer_set_music_vol(255);

    song_set_vol(255);song_set_tempo(100);song_resume();render32(a,441);song_stop(2);
    for(unsigned i=0;i<10;i++)render32(a,441);
    check(song_state()==SONG_PLAY,"fade remains playing halfway through");
    for(unsigned i=0;i<11;i++)render32(a,441);
    check(song_state()==SONG_STOP,"fade stops at requested output duration");
    render32(a,441);check(!nonzero32(a,441),"stopped song is silent");

    /* Obsolete asynchronous loads must not resurrect playback after stop. */
    for(unsigned i=0;i<30;i++){song_play(i%2+1,0);song_stop(0);}
    for(unsigned i=0;i<100;i++){render32(a,441);nap();}
    check(song_state()==SONG_STOP&&!nonzero32(a,441),"rapid play/stop cancels obsolete loads");
    song_play(99,0);for(unsigned i=0;i<100&&song_state()==SONG_LOADING;i++)nap();
    check(song_state()==SONG_STOP,"missing song settles stopped");
    song_play(1,1);await_song();const uint8_t allstop[]={0x54};feed(&proto,allstop,1);
    render32(a,441);check(song_state()==SONG_STOP&&mixer_active_mask()==0&&music_state()==MUS_STOP,"stop everything preserves all buses");

    /* ---- v0.5 game helpers ---- */
    mixer_stop_all();midi_set_vol(0);song_set_vol(255);
    /* 44 / 45 / protect: auto pool of 2 protected voices is never stolen */
    const uint8_t pool2[]={0x45,2};feed(&proto,pool2,sizeof pool2);
    check(mixer_play_sfx_ex(-1,1,255,0,1)==0&&mixer_play_sfx_ex(-1,1,255,0,1)==1,"auto pool 0..1, protected");
    check(mixer_play_sfx(-1,1,255,0)==-1,"protected voices are not stolen (drop)");
    check(mixer_play_sfx(9,1,255,0)==9,"explicit voice outside the pool still works");
    mixer_stop_voice(1);check(mixer_play_sfx(-1,1,255,0)==1,"freed pool voice reused");
    check(mixer_play_sfx(-1,1,255,0)==1,"unprotected pool voice stolen, protected kept");
    const uint8_t pool0[]={0x45,0};feed(&proto,pool0,sizeof pool0);mixer_stop_all();
    const uint8_t play44[]={0x44,7,1,200,3,0x44,0xFF,1,255,0};feed(&proto,play44,sizeof play44);
    check(mixer_active_mask()==((1u<<7)|1u),"44 v s vol f: voice 7 loop+protect, then auto voice 0");
    command(&proto,MX_QUERY_VERSION,NULL,0);check(reply_n==6&&reply[3]==0&&reply[4]==5,"version 0.5, parser in sync after 44/45");
    const uint8_t frame_pf[]={3,1,255,2};command(&proto,MX_PLAY_SFX,frame_pf,4);check(mixer_active_mask()&(1u<<3),"AA 20 flags b1 accepted");
    mixer_stop_all();

    /* duck: samples untouched, streamed music ramps to the level and back */
    mixer_play_sfx(0,1,255,1);mixer_render(reference,441);
    const uint8_t duck0[]={0x67,0,0};feed(&proto,duck0,sizeof duck0);
    mixer_render(b,441);check(!memcmp(reference,b,sizeof b),"duck does not touch sample voices");
    mixer_stop_all();music_play(1,1);
    deadline=plat_ms()+3000;music_audio=0;
    while(plat_ms()<deadline&&music_state()!=MUS_PLAY)nap();
    for(unsigned i=0;i<20;i++){mixer_render(b,441);nap();}
    check(!nonzero16(b,441),"duck 0 silences music");
    const uint8_t unduck[]={0x67,255,0};feed(&proto,unduck,sizeof unduck);
    deadline=plat_ms()+3000;while(plat_ms()<deadline&&!music_audio){mixer_render(b,441);music_audio|=nonzero16(b,441);nap();}
    check(music_audio,"unduck restores music");
    const uint8_t ramp[]={0x67,0,1};feed(&proto,ramp,sizeof ramp);   /* 0.1 s ramp */
    mixer_render(b,441);check(nonzero16(b,441),"duck ramp: still audible after 10 ms");
    for(unsigned i=0;i<11;i++)mixer_render(b,441);
    check(!nonzero16(b,441)&&mixer_duck_level()==0,"duck ramp reaches 0 after 0.1 s");
    feed(&proto,unduck,sizeof unduck);music_stop();check(mixer_duck_level()==255,"unduck level");

    /* song duck: song bus scaled too */
    midi_set_vol(255);song_play(1,1);await_song();
    int song_audio=0;for(unsigned i=0;i<200&&!song_audio;i++){mixer_render(b,441);song_audio|=nonzero16(b,441);}
    check(song_audio,"song audible through mixer");
    feed(&proto,duck0,sizeof duck0);int ducked=0;for(unsigned i=0;i<20;i++){mixer_render(b,441);ducked|=nonzero16(b,441);}
    check(!ducked,"duck 0 silences the song bus");feed(&proto,unduck,sizeof unduck);

    /* 66 switch: old song keeps playing while it fades, then the new one starts */
    const uint8_t sw[]={0x66,2,0,2};feed(&proto,sw,sizeof sw);   /* fade 0.2 s -> song 2 once */
    for(unsigned i=0;i<5;i++)render32(a,441);
    check(song_state()==SONG_PLAY&&song_num()==1,"switch: old song plays during the fade");
    for(unsigned i=0;i<20;i++)render32(a,441);
    deadline=plat_ms()+10000;while(plat_ms()<deadline&&!(song_state()==SONG_PLAY&&song_num()==2)){render32(a,441);nap();}
    check(song_state()==SONG_PLAY&&song_num()==2&&!song_loop(),"switch: song 2 playing after the fade");
    int sw_audio=0;for(unsigned i=0;i<400&&!sw_audio;i++){render32(a,441);sw_audio|=nonzero32(a,441);}
    check(sw_audio,"switched song audible");
    song_stop(0);render32(a,441);
    const uint8_t sw_idle[]={0x66,1,1,20};feed(&proto,sw_idle,sizeof sw_idle);await_song();
    check(song_num()==1&&song_loop(),"switch with nothing playing starts at once");
    feed(&proto,sw,sizeof sw);render32(a,441);song_stop(0);
    for(unsigned i=0;i<100;i++){render32(a,441);nap();}
    check(song_state()==SONG_STOP,"stop cancels a pending switch");
    song_play(2,1);await_song();
    const uint8_t sw2[]={0x66,1,0,10,0x66,1,1,2};feed(&proto,sw2,sizeof sw2);   /* 1.0 s, then 0.2 s: shorter fade wins */
    unsigned fading=0;deadline=plat_ms()+10000;
    while(plat_ms()<deadline&&!(song_state()==SONG_PLAY&&song_num()==1)){if(song_state()==SONG_PLAY&&song_num()==2)fading++;render32(a,441);nap();}
    check(song_num()==1&&song_loop()&&song_state()==SONG_PLAY&&fading>=18&&fading<=22,"latest switch wins and shortens the fade");
    song_stop(0);render32(a,441);midi_set_vol(255);
    fprintf(stdout,"BEHAVIOR TESTS PASS\n");
}

/* ---- Live/song bit-identity regression ----
 * For every BASE/songs/NN-*.mid: feed the song schedule's channel events into the
 * LIVE path at exactly the render-boundary frame offsets the song path uses, and
 * compare PCM. (A) engine level: vlc_live_engine vs vlc_song_engine float PCM,
 * memcmp. (B) daemon level: raw MIDI bytes through midi_in_byte -> lock-free queue
 * -> midi_render_add (live bus) vs song_play + song_render_add (song bus), int32
 * accumulator, memcmp. Between files (B) sends GM System On, which must swap in a
 * pristine live engine. */
#define PBLK 512u
static float *grow(float *p,size_t *cap,size_t need){if(need>*cap){*cap=need*2;p=realloc(p,*cap*sizeof *p);check(p!=NULL,"parity allocation");}return p;}
static int32_t *grow32(int32_t *p,size_t *cap,size_t need){if(need>*cap){*cap=need*2;p=realloc(p,*cap*sizeof *p);check(p!=NULL,"parity allocation");}return p;}
static size_t first_diff_f(const float *a,const float *b,size_t n){for(size_t i=0;i<n;i++)if(memcmp(&a[i],&b[i],sizeof *a))return i;return n;}
static size_t first_diff_i(const int32_t *a,const int32_t *b,size_t n){for(size_t i=0;i<n;i++)if(a[i]!=b[i])return i;return n;}
static int engine_parity(const char *bank,const char *path){
    char err[256];midi_schedule_t sc;
    if(midi_schedule_load(path,&sc,err,sizeof err)){fprintf(stderr,"%s: %s\n",path,err);return 0;}
    vlc_song_engine_t *se=vlc_song_engine_new(&sc,bank,44100,err,sizeof err);check(se!=NULL,"song engine");
    vlc_live_engine_t *le=vlc_live_engine_new(bank,44100,4096,err,sizeof err);check(le!=NULL,"live engine");
    size_t cs=0,cl=0,ns=0,nl=0;float *S=NULL,*L=NULL;
    for(;;){S=grow(S,&cs,(ns+PBLK)*2);size_t got=vlc_song_engine_read(se,S+ns*2,PBLK,100);ns+=got;if(got<PBLK||vlc_song_engine_ended(se))break;}
    uint64_t owed=0;
    for(size_t i=0;i<=sc.count;i++){
        const midi_action_t *a=i<sc.count?&sc.actions[i]:NULL;
        if((!a||a->status)&&owed){
            while(owed){size_t k=owed>PBLK?PBLK:(size_t)owed;L=grow(L,&cl,(nl+k)*2);
                size_t got=vlc_live_engine_read(le,L+nl*2,k);check(got==k,"live engine read");nl+=got;owed-=got;}
        }
        if(!a)break;
        if(a->status)check(vlc_live_engine_event(le,a->status,a->data1,a->data2)==0,"live event");
        owed+=a->frames;
    }
    size_t n=ns<nl?ns:nl,d=first_diff_f(S,L,n*2);
    float pk=0;for(size_t i=0;i<ns*2;i++)if(fabsf(S[i])>pk)pk=fabsf(S[i]);
    int ok=ns==nl&&d==n*2&&ns==sc.total_frames;
    printf("engine parity %s: song %zu frames, live %zu frames, %u channel events, peak %.4f: %s",
           path,ns,nl,sc.channel_events,pk,ok?"BIT-IDENTICAL float PCM\n":"DIFFERENT");
    if(!ok)printf(" (first differing sample %zu)\n",d);
    vlc_song_engine_delete(se);vlc_live_engine_delete(le);midi_schedule_free(&sc);free(S);free(L);
    return ok&&pk>0;
}
static midi_in_t pin;
static void live_bytes(const uint8_t *b,unsigned n){for(unsigned i=0;i<n;i++)midi_in_byte(&pin,b[i]);}
static int daemon_parity(const char *path,unsigned number,int first){
    char err[256];midi_schedule_t sc;
    if(midi_schedule_load(path,&sc,err,sizeof err)){fprintf(stderr,"%s: %s\n",path,err);return 0;}
    midi_set_vol(255);song_set_vol(255);song_set_tempo(100);
    uint32_t swaps=midi_engine_swaps();
    if(!first){ /* GM System On must give a pristine engine, identical to a song start */
        uint32_t end=plat_ms()+10000;while(!midi_spare_ready()&&plat_ms()<end)nap();check(midi_spare_ready(),"pristine spare engine prepared");
        const uint8_t gm_on[]={0xF0,0x7E,0x7F,0x09,0x01,0xF7};live_bytes(gm_on,sizeof gm_on);
    }
    size_t cl=0,cs=0,nl=0,ns=0;int32_t *L=NULL,*S=NULL;uint64_t owed=0;
    for(size_t i=0;i<=sc.count;i++){
        const midi_action_t *a=i<sc.count?&sc.actions[i]:NULL;
        if((!a||a->status)&&owed){
            while(owed){uint32_t k=owed>441?441:(uint32_t)owed;L=grow32(L,&cl,(nl+k)*2);
                memset(L+nl*2,0,k*2*sizeof *L);midi_render_add(L+nl*2,k);nl+=k;owed-=k;}
        }
        if(!a)break;
        if(a->status){uint8_t m[3]={a->status,a->data1,a->data2};unsigned t=a->status&0xf0;live_bytes(m,t==0xc0||t==0xd0?2:3);}
        owed+=a->frames;
    }
    if(!first)check(midi_engine_swaps()==swaps+1,"GM System On swapped in a pristine live engine");
    midi_panic();{int32_t z[882];midi_render_add(z,441);} /* live bus silent before the song renders */
    song_play(number,0);await_song();
    while(song_state()==SONG_PLAY){S=grow32(S,&cs,(ns+441)*2);uint64_t before=song_rendered_frames();
        render32(S+ns*2,441);uint64_t got=song_rendered_frames()-before;ns+=got;if(!got)break;}
    size_t n=ns<nl?ns:nl,d=first_diff_i(S,L,n*2);int ok=ns==nl&&d==n*2;
    printf("daemon parity %s (song %u%s): song bus %zu frames, live bus %zu frames: %s",path,number,
           first?"":", after GM-reset engine swap",ns,nl,ok?"BIT-IDENTICAL int32 PCM\n":"DIFFERENT");
    if(!ok)printf(" (first differing sample %zu)\n",d);
    free(L);free(S);midi_schedule_free(&sc);return ok;
}
static int parity_tests(const char *bank,const char *songs){
    char paths[64][1024];unsigned numbers[64],count=0;
    for(unsigned want=1;want<=255&&count<64;want++){
        DIR *dp=opendir(songs);check(dp!=NULL,"songs dir");struct dirent *de;
        while((de=readdir(dp))){const char *s=de->d_name;size_t L=strlen(s);
            if(!isdigit((unsigned char)s[0])||L<5||strcasecmp(s+L-4,".mid"))continue;
            if((unsigned)strtoul(s,NULL,10)!=want)continue;
            snprintf(paths[count],sizeof paths[count],"%s/%s",songs,s);numbers[count++]=want;break;}
        closedir(dp);
    }
    check(count>0,"songs to compare");int ok=1;
    for(unsigned i=0;i<count;i++)ok&=engine_parity(bank,paths[i]);
    midi_in_reset(&pin);
    for(unsigned i=0;i<count;i++)ok&=daemon_parity(paths[i],numbers[i],i==0);
    printf("GM-reset engine swaps: %u\n",midi_engine_swaps());
    check(midi_engine_swaps()==count-1,"each GM reset swapped in a pristine engine");
    printf(ok?"LIVE/SONG PARITY PASS\n":"LIVE/SONG PARITY FAIL\n");return ok;
}

int main(int argc,char **argv){
    if(argc<4){fprintf(stderr,"usage: test_integration behavior|render|loop|liveparity BANK BASE [RAWOUT TEMPO PAUSE_AT CHANGE_AT]\n");return 2;}
    if(getenv("TEST_RATE"))rate=(uint32_t)strtoul(getenv("TEST_RATE"),NULL,10);
    char songs[1024],music[1024];snprintf(songs,sizeof songs,"%s/songs",argv[3]);snprintf(music,sizeof music,"%s/music",argv[3]);
    mixer_init(rate);mixer_set_master(255);mixer_set_limiter(0);music_init(rate,music);
    check(midi_init(argv[2],rate,128)==0,"live synth initialization");
    uint32_t end=plat_ms()+10000;while(!midi_ready()&&plat_ms()<end)nap();check(midi_ready(),"live bank ready");
    song_init(songs,argv[2],argv[2],1);
    pthread_t decoder;check(!pthread_create(&decoder,NULL,decode,NULL),"decoder thread");
    if(!strcmp(argv[1],"behavior")){behavior_tests();}
    else if(!strcmp(argv[1],"liveparity")){
        check(rate==44100,"parity requires 44100 Hz");int ok=parity_tests(argv[2],songs);
        atomic_store(&decoder_run,0);pthread_join(decoder,NULL);song_shutdown();midi_shutdown();return ok?0:1;}
    else {
        check(argc>=6,"render arguments");
        unsigned tempo=(unsigned)atoi(argv[5]);uint64_t pause_at=argc>6?strtoull(argv[6],NULL,10):0;
        uint64_t change_at=argc>7?strtoull(argv[7],NULL,10):0;
        int loop=!strcmp(argv[1],"loop");song_set_tempo((uint8_t)tempo);song_play(1,loop);await_song();
        FILE *f=fopen(argv[4],"wb");check(f!=NULL,"raw output open");
        int32_t samples[882];uint64_t done=0;int paused=0,changed=0;
        uint64_t maximum=loop?(uint64_t)rate*4:(uint64_t)rate*10;
        while(done<maximum && song_state()==SONG_PLAY){
            if(pause_at&&!paused&&done==pause_at){
                song_pause();uint64_t before=song_rendered_frames();
                for(unsigned i=0;i<10;i++){render32(samples,441);check(!nonzero32(samples,441),"paused render silence");}
                check(song_rendered_frames()==before,"paused render does not advance");song_resume();paused=1;
            }
            if(change_at&&!changed&&done==change_at){song_set_tempo(200);changed=1;}
            uint32_t n=441;
            if(maximum-done<n)n=(uint32_t)(maximum-done);
            if(pause_at&&!paused&&pause_at-done<n)n=(uint32_t)(pause_at-done);
            if(change_at&&!changed&&change_at-done<n)n=(uint32_t)(change_at-done);
            uint64_t before=song_rendered_frames();render32(samples,n);uint64_t after=song_rendered_frames();
            uint32_t actual=loop?n:(uint32_t)(after-before);
            check(actual<=n,"render counter respects requested block");
            check(fwrite(samples,sizeof(int32_t)*2,actual,f)==actual,"raw output write");done+=actual;
            if(!actual&&song_state()==SONG_PLAY){nap();}
            /* Give asynchronous bank preparation the same budget as playback. */
            if(loop){struct timespec delay={0,(long)((uint64_t)n*1000000000/rate)};nanosleep(&delay,NULL);}
        }
        check(done<maximum||loop,"render reached EOF before safety limit");
        fclose(f);fprintf(stdout,"{\"frames\":%llu,\"loops\":%llu,\"rate\":%u}\n",(unsigned long long)done,(unsigned long long)song_loop_count(),rate);
    }
    atomic_store(&decoder_run,0);pthread_join(decoder,NULL);song_shutdown();midi_shutdown();
    return 0;
}
