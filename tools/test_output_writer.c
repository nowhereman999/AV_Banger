/* GPL-2.0-or-later. Silent deterministic ALSA regression; no device is opened.
 * gcc -std=gnu11 -O2 -ffunction-sections -fdata-sections tools/test_output_writer.c \
 *     -Wl,--gc-sections -lasound -lpthread -o /tmp/test-output-writer
 * Run with: partial, interrupted, recover, burst, pacing (default: partial).
 * Includes the real writer/ring; section GC removes unused device discovery.
 */
#include <alsa/asoundlib.h>
static snd_pcm_sframes_t mock_write(snd_pcm_t *, const void *, snd_pcm_uframes_t);
static snd_pcm_sframes_t mock_avail(snd_pcm_t *);
static int mock_wait(snd_pcm_t *, int);
static int mock_prepare(snd_pcm_t *);
#define snd_pcm_writei mock_write
#define snd_pcm_avail_update mock_avail
#define snd_pcm_wait mock_wait
#define snd_pcm_prepare mock_prepare
#include "../src/outputs_linux.c"
static unsigned calls, accepted, waits, prepares;
static int write_error = -EAGAIN;
static int16_t captured[256];
static int mock_prepare(snd_pcm_t *p) { (void)p; ++prepares; return 0; }
static int mock_wait(snd_pcm_t *p,int ms) {
 (void)p;(void)ms;
 if (++waits > 20 || accepted >= 24) atomic_store(&S[8].stop,1);
 return 1;
}
static snd_pcm_sframes_t mock_avail(snd_pcm_t *p) {(void)p;return 32;}
static snd_pcm_sframes_t mock_write(snd_pcm_t *p,const void *data,snd_pcm_uframes_t n) {
 (void)p; ++calls;
 if (calls==2) return write_error;
 if (calls==3) return 0;
 if (calls==1 && n>3)n=3;
 if (n>24-accepted)n=24-accepted;
 memcpy(captured+2*accepted,data,n*2*sizeof(int16_t)); accepted+=n;
 if(accepted>=24)atomic_store(&S[8].stop,1);
 return n;
}
static int check_samples(const int16_t *data,unsigned start,unsigned frames) {
 for(unsigned i=0;i<frames;i++)
  if(data[2*i]!=(int16_t)(start+i) || data[2*i+1]!=-(int16_t)(start+i)) {
   fprintf(stderr,"frame loss: got (%d,%d) expected (+/-)%u\n",data[2*i],data[2*i+1],start+i);return 1;
  }
 return 0;
}
int main(int argc,char **argv) {
 const char *mode=argc>1?argv[1]:"partial";
 o_period=8; slot_t *s=&S[8];s->nch=2;s->primed=1;s->pcm_frames=32;
 atomic_store(&s->head,32);
 for(unsigned i=0;i<64;i++){s->ring[2*i]=(int16_t)(i+1);s->ring[2*i+1]=-(int16_t)(i+1);}
 if(!strcmp(mode,"burst")) {
  int16_t out[16];atomic_store(&s->head,56);pull(s,out,8);
  if(check_samples(out,1,8))return 1;
 } else if(!strcmp(mode,"pacing")) {
  /* Four-period producer batches and consumer batches at opposite phases.
   * The FIFO-sized ring target must ride through batching without silence
   * or skipping frames once primed; disable clock drift for this queue test. */
  atomic_store(&s->head,0);s->primed=0;atomic_store(&s->active,1);
  unsigned next=1,expected=1;int started=0;
  for(unsigned tick=0;tick<120;tick++) {
   if(tick%4==0) for(unsigned block=0;block<4;block++) {
    int16_t in[16];for(unsigned i=0;i<8;i++){in[2*i]=next;in[2*i+1]=-(int)next;next++;}
    s->hold=2;sink(8,in,8,2);
   }
   if(tick%4==2) for(unsigned block=0;block<4;block++) {
    int16_t out[16];pull(s,out,8);
    if(s->primed)started=1;
    if(started){if(check_samples(out,expected,8))return 1;expected+=8;}
   }
  }
  if(!started || atomic_load(&s->under)){fprintf(stderr,"burst pacing underrun\n");return 1;}
 } else {
  if(!strcmp(mode,"interrupted"))write_error=-EINTR;
  else if(!strcmp(mode,"recover"))write_error=-EPIPE;
  else if(strcmp(mode,"partial"))return 2;
  writer(s);
  if(accepted!=24 || check_samples(captured,1,24))return 1;
  if(write_error==-EPIPE && prepares!=1)return 1;
 }
 printf("PASS %s\n",mode);return 0;
}
