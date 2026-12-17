/* GPL-2.0-or-later. Deterministic scheduling and BASIC translation.
 * Build with PLAY_AUDIO for a real local FluidSynth render as well. */
#include "play.h"
#include "avbmode.h"
#include "midi.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

void pair_on_reset(void) {}

static int send_line(const char *s)
{
    uint8_t b[256];
    unsigned n, flags;
    int count=avbtext_parse(s,b,sizeof b,&n,&flags);
    if (flags & AVBT_BAD) { assert(!n); return 2; }
    assert(count==1 && n>=5 && b[0]==0x7e && b[2]==0x36 && b[1]==n-4);
    unsigned sum=0;
    for (unsigned j=1;j<n;j++) sum+=b[j];
    assert(!(sum&255));
#ifdef PLAY_AUDIO
    return midi_play(b+3,b[1]);
#else
    return play_submit(b+3,b[1]);
#endif
}
#define OK(s) assert(send_line(s)==0)
#ifdef PLAY_AUDIO
#include "mixer.h"
#include "music.h"
/* Leave the unrelated streaming input silent while checking the real mixer. */
uint32_t music_read_mc(int16_t *out,uint32_t n,unsigned *nc,uint8_t pos[MUS_MAXCH])
{
    (void)out; (void)n; (void)pos; *nc=2; return 0;
}
static double levels[8];
static void measure(unsigned output,const int16_t *buf,uint32_t n,unsigned nc)
{
    assert(output==8 && nc==8);
    for (unsigned j=0;j<n*nc;j++) levels[j%nc]+=(double)buf[j]*buf[j];
}
static void room(const char *cmd,unsigned target,unsigned quiet)
{
    unsigned n,flags; uint8_t b[256];
    assert(avbtext_parse(cmd,b,sizeof b,&n,&flags)==1 && !flags);
    assert(n==4 && b[0]==0x25 && b[1]==BUSR_MIDI);
    mixer_place_bus(b[1],b[2],b[3]);
    memset(levels,0,sizeof levels);
    int16_t stereo[882];
    for (int i=0;i<50;i++) mixer_render(stereo,441);
    assert(levels[target]+levels[target+1]>1e8);
    assert(levels[quiet]+levels[quiet+1]==0);
}
static double energy[2];
static void render(FILE *f, unsigned frames)
{
    int32_t buf[882]; int16_t pcm[882];
    energy[0]=energy[1]=0;
    while (frames) {
        unsigned n=frames>441?441:frames;
        memset(buf,0,sizeof buf);
        midi_live_render_add(buf,n);
        for (unsigned j=0;j<n*2;j++) {
            energy[j%2]+=(double)buf[j]*buf[j];
            pcm[j]=buf[j]>32767?32767:buf[j]<-32768?-32768:buf[j];
        }
        assert(fwrite(pcm,4,n,f)==n);
        frames-=n;
    }
}
int main(int argc,char **argv)
{
    assert(argc==3);
    midi_set_profile(getenv("LEGACY")!=NULL);
    assert(!midi_init(argv[1],44100,128));
    for (int i=0;i<500 && !midi_ready();i++) usleep(10000);
    assert(midi_ready());
    FILE *f=fopen(argv[2],"wb"); assert(f);
    OK("PLAY HOLD");
    OK("PLAY 1,0,T4O2L4CDEFGABO3C");
    OK("PLAY 2,32,T4O1L2CGEC");
    render(f,4410); assert(!energy[0] && !energy[1]);
    OK("PLAY GO");
    render(f,44100*3); assert(energy[0]>1e8 && energy[1]>1e8);
    OK("PLAY PAN 1,0"); OK("PLAY LOOP 1,40,T4O2L4CEG");
    render(f,44100); assert(energy[0]>2*energy[1]);
    OK("PLAY PAN 1,255");
    render(f,44100); assert(energy[1]>2*energy[0]);
    OK("STOP PLAY 1");
    render(f,44100*3);
    render(f,44100); assert(energy[0]+energy[1]<1e7);
    OK("PLAY LOOP 1,0,C");
    render(f,22050); assert(energy[0]+energy[1]>1e8);
    midi_panic();
    render(f,44100*3); render(f,44100);
    assert(energy[0]+energy[1]<1e7);
    mixer_init(44100);
    mixer_set_output(8,8,NULL);
    mixer_route_bus(BUSR_MIDI,8);
    mixer_set_sink(measure);
    assert(!mixer_add_aux_bus(midi_live_render_add,1,BUSR_MIDI));
    OK("PLAY LOOP 1,40,T4L4CG");
    room("BUSROOM 3,180",6,0);
    mixer_default_output(8);
    const uint8_t tone[]={89,15,120,128,1};
    assert(!mixer_sound(tone,sizeof tone));
    memset(levels,0,sizeof levels);
    int16_t block[882];
    for (int i=0;i<25;i++) mixer_render(block,441);
    assert(levels[0]+levels[1]>1e8 && levels[6]+levels[7]>1e8);
    const uint8_t stop[]={0};
    assert(!mixer_sound(stop,sizeof stop));
    room("BUSROOM 3,180",6,0);
    puts("PASS SOUND on front pair with simultaneous PLAY in rear, independent stop");
    room("BUSFRONT 3",0,6);
    puts("PASS virtual 7.1 output: bus 3 rear pair and back to front");
    OK("STOP PLAY");
    render(f,441);
    assert(!midi_ring_drops());
    fclose(f);
    midi_shutdown();
    puts("PASS real sound bank: hold, duet, violin loop, live stereo pan and release");
}
#else
static unsigned key[16],pg[16],pan[16],vol[16],starts;
static void event(unsigned status,unsigned a,unsigned b)
{
    unsigned ch=status&15;
    assert(ch!=9 && a<128 && b<128);
    switch (status&240) {
    case 0x90: assert(!key[ch] && b); key[ch]=a; starts++; break;
    case 0x80: assert(key[ch]==a); key[ch]=0; break;
    case 0xc0: pg[ch]=a; break;
    case 0xb0: if (a==10) pan[ch]=b; else if (a==7) vol[ch]=b; break;
    default: assert(0);
    }
}
static void step(unsigned ticks,unsigned k)
{
    assert(play_step(10000000,44100,event)==735*ticks);
    assert(key[7]==k);
}
int main(void)
{
    play_reset();
    OK("play c d e f g a b o3c");
    unsigned scale[]={60,62,64,65,67,69,71,72};
    for (int i=0;i<8;i++) step(32,scale[i]);
    OK("PLAY O2;L4.;A#;P8;B-;L8;N1;12;F+;C#;L4..;C");
    step(48,70);step(16,0);step(48,70);step(16,60);step(16,71);
    step(16,66);step(16,61);step(64,60);
    OK("PLAY T>;L>;O+;V0;C;V+;C;T-;L<;O-;N3");
    step(8,0);step(8,72);step(22,62);
    OK("PLAY DEF A$,CDE"); OK("PLAY DEF B$,XA$;F");
    OK("PLAY XB$;G"); step(22,60);step(22,62);step(22,64);step(22,65);step(22,67);
    OK("PLAY LET NN,4");
    OK("PLAY T=NN;L=NN;O=NN;N=NN;P=NN;=NN;");
    step(16,87); step(16,0); step(16,87);
    OK("PLAY T3O2L4");
    OK("PLAY DEF R$,XR$;");
    const char *bad[]={"PLAY","PLAY N=ZZ;","PLAY LET N,256","PLAY O=NN","PLAY N0","PLAY N13","PLAY L0","PLAY T256","PLAY V32","PLAY O6","PLAY L4P4.",
        "PLAY 9,1,C","PLAY 1,128,C","PLAY B#","PLAY C-","PLAY O1O-C","PLAY STOP 9","PLAY VOL 1,256",
        "PLAY PAN 0,0","PLAY XQ$;","PLAY XR$;","PLAY XA$","PLAY LOOP V5","PLAY C:STOP","PLAY O5CZ"};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;i++) assert(send_line(bad[i])==2);
    OK("PLAY C");step(22,60);
    OK("STOP PLAY"); OK("PLAY HOLD"); OK("PLAY PAN 1,0"); OK("PLAY VOL 2,100");
    OK("PLAY LOOP 1,127,L8CE"); OK("PLAY 2,32,O1L2C");
    play_step(441,44100,event);assert(!key[7] && !key[8]);
    OK("PLAY GO");step(16,60);assert(key[8]==48 && pg[7]==127 && pg[8]==32 && pan[7]==0 && vol[8]==50);
    step(16,64);step(16,60);
    OK("PLAY STOP 1");step(16,0);assert(key[8]==48);
    OK("PLAY STOP"); OK("PLAY T255L255C");
    step(1,60);
    OK("PLAY HOLD");
    for (int i=0;i<256;i++) OK("PLAY C");
    assert(send_line("PLAY O5D")==4);
    OK("PLAY GO");step(1,60);OK("PLAY E");
    for (int i=0;i<255;i++) step(1,60);
    step(1,64);
    OK("PLAY STOP");
    for (int i=1;i<=8;i++) { char s[50]; snprintf(s,sizeof s,"PLAY LOOP %d,%d,T255L255C",i,i); OK(s); }
    unsigned count=starts;
    unsigned total=0;
    for (int i=0;i<60;i++) total+=play_step(100000,48001,event);
    assert(total==48001);
    assert(starts-count==480);
    play_reset(); play_step(100,44100,event);
    for (unsigned i=0;i<16;i++) assert(!key[i]);
    puts("PASS PLAY parser, pitch, timing, phrases, atomic errors, 8 voices, pan, volume, loop, stop and queue bounds");
}
#endif
