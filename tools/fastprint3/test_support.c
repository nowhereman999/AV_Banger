/* GPL-2.0-or-later. Recording engine doubles; unexpected calls abort. */
#include "proto1.h"
#include "midi.h"
#include "mixer.h"
#include "video_link.h"
#include <string.h>
static proto1_t p;
static unsigned rn, plays, video_n, master, busy;
static uint8_t rb[260], video[260];
static void capture(void *ctx,const uint8_t*b,unsigned n) {(void)ctx;rn=n;memcpy(rb,b,n);}
void test_init(void){proto1_init(&p,capture,0);plays=video_n=master=busy=0;}
unsigned test_feed(const uint8_t*b,unsigned n,unsigned now,uint8_t*out){rn=0;for(unsigned i=0;i<n;i++)proto1_feed(&p,b[i],now);memcpy(out,rb,rn);return rn;}
unsigned test_plays(void){return plays;}
unsigned test_master(void){return master;}
unsigned test_video(uint8_t*out){memcpy(out,video,video_n);return video_n;}
void test_busy(unsigned b){busy=b;}
static unsigned play_calls;
unsigned test_play_calls(void){return play_calls;}
int midi_enabled(void){return 1;}
int midi_play(const uint8_t *data,unsigned n){
    play_calls++;
    return n==4 && !memcmp(data,"XQ$;",4) ? 2 : 0;
}
static unsigned midi_bytes;
void midi_in_byte(midi_in_t*m,uint8_t b){(void)m;(void)b;midi_bytes++;}
unsigned test_midi_bytes(void){return midi_bytes;}
void midi_in_reset(midi_in_t*m){memset(m,0,sizeof *m);}
void mixer_set_master(uint8_t v){master=v;}
int mixer_play_sfx(int v,unsigned s,uint8_t vol,int loop){(void)v;(void)s;(void)vol;(void)loop;plays++;return 0;}
unsigned mixer_sfx_busy(int s,unsigned*l){(void)s;if(l)*l=0;return busy;}
void avbv_send(uint32_t now,uint8_t op,const uint8_t*d,unsigned n){(void)now;video[0]=op;memcpy(video+1,d,n);video_n=n+1;}
void pair_on_reset(void){}

static int mirror_ready, mirror_room=1;
int avbv_alive(uint32_t now){(void)now;return mirror_ready;}
void test_mirror_ready(int ready,int room){mirror_ready=ready;mirror_room=room;}
int avbv_try_send(uint32_t now,uint8_t op,const uint8_t*d,unsigned n){if(!mirror_room)return 0;avbv_send(now,op,d,n);return 1;}
int avbv_ask(uint32_t now,uint8_t kind,uint8_t sprite,uint16_t param,uint8_t out[8],unsigned timeout){
 (void)now;(void)sprite;(void)param;(void)timeout;memset(out,0,8);
 if(kind==7 && mirror_ready){out[0]=0x4d;out[1]=0x33;return 1;}return 0;
}
unsigned avbv_query(uint32_t now,uint8_t query,uint8_t sprite,uint8_t*out){
 (void)now;(void)sprite;memset(out,0,query==13?2:14);if(query==13){out[1]=mirror_ready?3:1;return 2;}out[0]=mirror_ready?2:0;return 14;
}
void avbv_movie_set_vol(uint8_t v){(void)v;}
void avbv_movie_stat(uint8_t out[8]){memset(out,0,8);}

static unsigned tone_calls;
unsigned test_tone_calls(void){return tone_calls;}
int mixer_sound(const uint8_t *data,unsigned n){
    tone_calls++;
    return n==5 && data[0]==99 ? 4 : 0;
}
