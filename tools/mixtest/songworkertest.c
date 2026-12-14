#ifdef __linux__
#define _GNU_SOURCE
#include <sched.h>
#include <pthread.h>
#endif
/* Paced song-worker transport regression, no device or MIDI daemon required. */
#include "song.h"
#include "sfbank.h"
#include "vlc_song_engine.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
unsigned midi_output_rate(void){return 44100;}
int midi_bank_park(unsigned ms){(void)ms;return 0;}
void midi_bank_resume(const char *p){(void)p;}
uint32_t plat_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000+t.tv_nsec/1000000;}
void plat_log(const char *f,...){va_list a;va_start(a,f);vfprintf(stderr,f,a);fputc('\n',stderr);va_end(a);}
static vlc_live_engine_t *live;
static unsigned fails,nonzero;static double worst;
#define CHECK(x) do{printf("%s %s\n",(x)?"PASS":"FAIL",#x);if(!(x))fails++;}while(0)
static double seconds(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static void tick(unsigned n){double deadline=seconds();for(unsigned k=0;k<n;k++){
 int32_t b[882]={0};struct timespec a,z;clock_gettime(CLOCK_MONOTONIC,&a);
 float live_pcm[882];vlc_live_engine_read(live,live_pcm,441);
 song_render_add(b,441,1);clock_gettime(CLOCK_MONOTONIC,&z);
 double ms=(z.tv_sec-a.tv_sec)*1000.+(z.tv_nsec-a.tv_nsec)/1e6;if(ms>worst)worst=ms;
 for(unsigned i=0;i<882;i++)if(b[i]){nonzero++;break;}
 deadline+=.01;double delay=deadline-seconds();if(delay>0)usleep((unsigned)(delay*1e6));
}}
int main(int argc,char **argv){if(argc!=3&&argc!=4)return 2;
 char err[256];live=vlc_live_engine_new(argv[2],44100,1024,err,sizeof err);CHECK(live!=NULL);if(!live)return 1;
 sfbank_ref_t *songbank=sfbank_acquire(argv[2],err,sizeof err);CHECK(songbank!=NULL);
 sfbank_lock(songbank);float tmp[256];CHECK(vlc_live_engine_read(live,tmp,128)==128);sfbank_unlock(songbank);
 CHECK(sfbank_loaded()==2);sfbank_release(songbank);
 song_init(argv[1],argv[2],argv[2],0);
#ifdef __linux__
 /* Match daemon affinity: create the worker with all allowed cores first,
  * then place this simulated audio consumer on the first allowed core. */
 cpu_set_t allowed,one;CPU_ZERO(&allowed);
 if(!pthread_getaffinity_np(pthread_self(),sizeof allowed,&allowed)){
  for(int i=0;i<CPU_SETSIZE;i++)if(CPU_ISSET(i,&allowed)){
   CPU_ZERO(&one);CPU_SET(i,&one);pthread_setaffinity_np(pthread_self(),sizeof one,&one);break;
  }
 }
#endif
 if(argc==4){CHECK(song_play(1,1)==0);tick((unsigned)atoi(argv[3])*100);
  printf("long run: worst consumer %.3f ms, underflows %u, loops %llu\n",worst,song_buffer_underruns(),(unsigned long long)song_loop_count());
  CHECK(nonzero>0);CHECK(song_buffer_underruns()==0);song_shutdown();vlc_live_engine_delete(live);return fails?1:0;}
 CHECK(song_play(1,1)==0);tick(150);CHECK(nonzero>0);CHECK(song_now_ms()>500);
 song_pause();tick(2);CHECK(song_state()==SONG_PAUSE);unsigned pos=song_now_ms();tick(20);CHECK(song_now_ms()==pos);
 song_resume();tick(20);CHECK(song_state()==SONG_PLAY);CHECK(song_now_ms()>pos);
 CHECK(song_seek(500,0)==0);tick(50);CHECK(song_now_ms()>=500 && song_now_ms()<1400);
 song_set_vol(0);unsigned before=nonzero;tick(4);CHECK(nonzero==before);song_set_vol(255);
 song_set_tempo(200);tick(150);CHECK(song_loop_count()>0);
 song_stop(0);tick(2);CHECK(song_state()==SONG_STOP);before=nonzero;tick(10);CHECK(nonzero==before);
 CHECK(song_play(1,1)==0);tick(80);song_stop(2);tick(30);CHECK(song_state()==SONG_STOP);
 CHECK(song_play(1,1)==0);tick(80);CHECK(song_switch(1,1,2)==0);tick(100);CHECK(song_state()==SONG_PLAY);
 song_set_bank(argv[2]);tick(10);CHECK(song_state()==SONG_STOP);
 printf("worst consumer %.3f ms, PCM underflows %u\n",worst,song_buffer_underruns());CHECK(worst<10.0);CHECK(song_buffer_underruns()==0);
 song_shutdown();vlc_live_engine_delete(live);CHECK(sfbank_loaded()==0);return fails?1:0;
}
