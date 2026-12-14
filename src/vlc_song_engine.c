/* Calibrated Apple-bank rendering. Native DLS; fixed 44.1kHz synth and VLC timing.
 * All data needed by read() is allocated before publication to the audio thread.
 * Songs (scheduled) and live CoCo MIDI (vlc_live_engine_*) share one profile/core.
 */
#include "vlc_song_engine.h"
#include "sfbank.h"
#include <fluidsynth.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define RATE 44100u
#define LOOK 88u
#define LIVE_CHUNK 256u
#define TPN 12u                 /* clean guard: 4x inter-sample peak interpolator taps */
#define TPK (TPN/2)             /* ... its delay (the interpolated points lie between TPK and TPK-1 frames ago) */
#define BOX (LOOK-TPK)          /* ... gain average length, so the window still covers each peak */
typedef struct { uint8_t status,a,b; } note_t;
/* Shared calibrated core: one FluidSynth instance with the VLC profile, the
 * render-boundary note queue and the 88-frame lookahead peak guard. Both the
 * song renderer and the live renderer drive exactly this code, so identical
 * events at identical render boundaries give bit-identical float PCM. */
typedef struct {
    fluid_settings_t *settings;
    fluid_synth_t *synth;
    size_t npending, capacity;
    note_t *pending;
    int failed;
    sfbank_ref_t *bank;   /* shared copy of the bank (sfbank.c); the synth only borrows its sfont */
    float delay[LOOK][2], peaks[LOOK+2], gain;
    uint64_t positions[LOOK+2], time;
    float rel_s, box[LOOK];     /* clean guard: released hold gain and its BOX-frame moving average */
    float hist[TPN*2][2];         /* clean guard: last TPN input frames for the inter-sample peaks */
    double box_sum;
    unsigned box_low;           /* how many box[] entries are below 1 (0: the gain is exactly 1) */
    int vlc_guard;              /* AVB_PEAK_GUARD=vlc: the pre-1.5 VLC-player guard (instant attack, 0.999) */
    float raw_peak, min_gain;   /* stats: loudest synth sample before the guard, deepest guard gain */
    float last_g, max_step;     /* stats: largest gain change from one frame to the next */
    uint64_t guarded;           /* stats: output frames the guard turned down */
    int bypass;                 /* tools only: no guard (delay kept), to measure the bank itself */
    unsigned head,tail;
} vlc_core_t;
struct vlc_song_engine {
    vlc_core_t core;
    const midi_schedule_t *schedule;
    size_t next;
    int64_t remaining; /* source frames * 100, fractional carry between actions */
    uint64_t output_frames, native_units;
    unsigned output_rate;
    /* Only used for non-44.1kHz mixer output. Streaming interpolation. */
    float rs_a[2],rs_b[2],cache[256*2];
    unsigned cache_pos,cache_len;
    uint64_t phase;
    int rs_started,rs_b_valid,rs_done;
};
static void send_event(fluid_synth_t *s,unsigned status,unsigned a,unsigned b) {
    unsigned c=status&15;
    switch(status&0xf0) {
    case 0x80: fluid_synth_noteoff(s,c,a); break;
    case 0x90: if(b)fluid_synth_noteon(s,c,a,b);else fluid_synth_noteoff(s,c,a);break;
    case 0xa0: fluid_synth_key_pressure(s,c,a,b);break;
    case 0xb0: fluid_synth_cc(s,c,a,b);break;
    case 0xc0: fluid_synth_program_change(s,c,a);break;
    case 0xd0: fluid_synth_channel_pressure(s,c,a);break;
    case 0xe0: fluid_synth_pitch_bend(s,c,a|(b<<7));break;
    }
}
static int queue(vlc_core_t *e,unsigned s,unsigned a,unsigned b) {
    if(e->npending==e->capacity){e->failed=1;return -1;}
    e->pending[e->npending++]=(note_t){s,a,b};return 0;
}
/* VLC ordering: controllers/programs apply immediately; note on/off wait for the
 * next render boundary. All-notes/sound-off also re-applies after pending notes. */
static int core_event(vlc_core_t *e,unsigned status,unsigned a,unsigned b) {
    unsigned type=status&0xf0;
    if(type==0x80||type==0x90) return queue(e,status,a,b);
    send_event(e->synth,status,a,b);
    if(e->npending&&type==0xb0&&(a==120||a==123)) return queue(e,status,a,b);
    return 0;
}
static void core_flush(vlc_core_t *e) {
    for(size_t i=0;i<e->npending;i++){note_t *q=&e->pending[i];send_event(e->synth,q->status,q->a,q->b);}
    e->npending=0;
}
/* Peak guard, 88 frames (2 ms) look-ahead; the output is the input 88 frames later times a gain.
 * Clean guard (default since 1.5): a true-peak detector (each frame and three points between it and
 * the next, 4x oversampled with a 12-tap windowed sinc, so the peaks a DAC or an MP3 encoder would
 * rebuild count too), the gain that holds that peak at GUARD_CEIL (-2 dBTP: below the mixer's
 * -1.9 dBFS soft knee, so a song alone never reaches the mixer limiter), the minimum of that over
 * the window, a release (GUARD_REL_S) and a moving average over BOX frames: the gain glides down
 * over the 2 ms before a peak instead of stepping, and no output frame (nor the wave between frames)
 * exceeds the ceiling. Where nothing exceeds it the gain is exactly 1 and the PCM is the delayed
 * synth output, bit for bit.
 * AVB_PEAK_GUARD=vlc (tools: bankrender --vlc-guard) keeps the old VLC-player guard: sample peaks,
 * ceiling 0.999, the gain dropped in one step 2 ms early, 5 ms release. */
#define GUARD_CEIL  0.7943282f   /* -2 dBTP */
#define GUARD_REL_S 0.050f
static float tp_coef[3][TPN];
static void tp_coef_init(void) {
    for(int ph=0;ph<3;ph++)for(unsigned k=0;k<TPN;k++){
        double t=(double)k-(TPK-1)-(ph+1)/4.0,x=M_PI*t;   /* between taps TPK-1 and TPK */
        double w=.5+.5*cos(M_PI*t/(TPN/2.0+.5));
        tp_coef[ph][k]=(float)((fabs(t)<1e-9?1:sin(x)/x)*w);
    }
}
static void limit(vlc_core_t *e,float *b,size_t n) {
    const unsigned cap=LOOK+2;
    const int vlc=e->vlc_guard;
    const float ceil_=vlc?.999f:GUARD_CEIL;
    const float release=expf(-1.f/((vlc?.005f:GUARD_REL_S)*RATE));
    for(size_t i=0;i<n;i++,e->time++) {
        float x=b[2*i],y=b[2*i+1],p=fmaxf(fabsf(x),fabsf(y));
        if(p>e->raw_peak)e->raw_peak=p;
        if(!vlc) {
            /* the frame TPK-1 ago and the three points after it */
            unsigned h=(unsigned)(e->time%TPN);
            /* Mirrored ring keeps all 12 taps contiguous: same arithmetic, no per-tap modulo. */
            e->hist[h][0]=e->hist[h+TPN][0]=x;e->hist[h][1]=e->hist[h+TPN][1]=y;
            float q=fmaxf(fabsf(e->hist[h+TPN-(TPK-1)][0]),fabsf(e->hist[h+TPN-(TPK-1)][1]));
            for(int ph=0;ph<3;ph++){
                float a=0,c=0;
                for(unsigned k=0;k<TPN;k++){const float *f=e->hist[h+TPN-k];a+=tp_coef[ph][k]*f[0];c+=tp_coef[ph][k]*f[1];}
                q=fmaxf(q,fmaxf(fabsf(a),fabsf(c)));
            }
            p=fmaxf(p,q);
        }
        while(e->head!=e->tail&&e->positions[e->head]+LOOK<e->time)e->head=(e->head+1)%cap;
        while(e->head!=e->tail){unsigned prev=(e->tail+cap-1)%cap;if(e->peaks[prev]>p)break;e->tail=prev;}
        e->peaks[e->tail]=p;e->positions[e->tail]=e->time;e->tail=(e->tail+1)%cap;
        float peak=e->peaks[e->head],target=peak>ceil_?ceil_/peak:1.f;
        unsigned j=(unsigned)(e->time%LOOK);
        float g;
        if(vlc) {
            e->gain=target<e->gain?target:target+(e->gain-target)*release;
            g=e->gain;
        } else {
            /* hold -> release -> BOX-frame average; exactly 1 when the average holds only 1s */
            float s=e->rel_s;
            s=target<s?target:target+(s-target)*release;
            if(s>.999999f)s=1.f;
            e->rel_s=s;
            unsigned k=(unsigned)(e->time%BOX);
            float old=e->box[k];
            if(old<1.f)e->box_low--;
            if(s<1.f)e->box_low++;
            e->box[k]=s;e->box_sum+=(double)s-(double)old;
            if(!e->box_low){e->box_sum=BOX;g=1.f;}
            else{g=(float)(e->box_sum/BOX);if(g>1.f)g=1.f;}
            e->gain=g;
        }
        if(e->bypass)g=1.f;
        {float d=fabsf(g-e->last_g);if(d>e->max_step)e->max_step=d;e->last_g=g;}
        if(g<.999f){e->guarded++;if(g<e->min_gain)e->min_gain=g;}
        b[2*i]=e->delay[j][0]*g;b[2*i+1]=e->delay[j][1]*g;
        e->delay[j][0]=x;e->delay[j][1]=y;
    }
}
static size_t native_read(vlc_song_engine_t *e,float *b,size_t want,unsigned tempo) {
    vlc_core_t *c=&e->core;size_t done=0;
    while(done<want&&!c->failed) {
        while(e->remaining<=0&&e->next<e->schedule->count) {
            const midi_action_t *a=&e->schedule->actions[e->next++];
            if(a->status&&core_event(c,a->status,a->data1,a->data2))break;
            e->remaining+=(int64_t)a->frames*100;
        }
        if(e->remaining<=0||c->failed)break;
        core_flush(c);
        uint64_t available=((uint64_t)e->remaining+tempo-1)/tempo;
        size_t n=want-done;if(n>available)n=(size_t)available;
        if(fluid_synth_write_float(c->synth,(int)n,b+2*done,0,2,b+2*done,1,2)!=FLUID_OK){c->failed=1;break;}
        e->remaining-=(int64_t)n*tempo;e->native_units+=(uint64_t)n*tempo;done+=n;
    }
    limit(c,b,done);return done;
}
static int source_frame(vlc_song_engine_t *e,float out[2],unsigned tempo) {
    if(e->cache_pos==e->cache_len){e->cache_len=(unsigned)native_read(e,e->cache,256,tempo);e->cache_pos=0;}
    if(!e->cache_len)return 0;
    out[0]=e->cache[2*e->cache_pos];out[1]=e->cache[2*e->cache_pos+1];e->cache_pos++;return 1;
}
static size_t song_read_unlocked(vlc_song_engine_t *e,float *b,size_t n,unsigned tempo) {
    if(!e||e->core.failed)return 0;
    if(tempo<10)tempo=10;
    if(tempo>255)tempo=255;
    size_t done=0;
    if(e->output_rate==RATE)done=native_read(e,b,n,tempo);
    else {
        if(!e->rs_started){e->rs_started=1;if(!source_frame(e,e->rs_a,tempo))e->rs_done=1;
            e->rs_b_valid=source_frame(e,e->rs_b,tempo);if(!e->rs_b_valid)memset(e->rs_b,0,sizeof e->rs_b);}
        while(done<n&&!e->rs_done) {
            float f=(float)e->phase/(float)e->output_rate;
            b[2*done]=e->rs_a[0]+(e->rs_b[0]-e->rs_a[0])*f;
            b[2*done+1]=e->rs_a[1]+(e->rs_b[1]-e->rs_a[1])*f;done++;
            e->phase+=RATE;
            while(e->phase>=e->output_rate) {
                e->phase-=e->output_rate;
                if(!e->rs_b_valid){e->rs_done=1;break;}
                memcpy(e->rs_a,e->rs_b,sizeof e->rs_a);
                e->rs_b_valid=source_frame(e,e->rs_b,tempo);
                if(!e->rs_b_valid)memset(e->rs_b,0,sizeof e->rs_b);
            }
        }
    }
    e->output_frames+=done;return done;
}
/* Engines that share a bank start/stop voices on shared samples: one at a time (sfbank.h). */
size_t vlc_song_engine_read(vlc_song_engine_t *e,float *b,size_t n,unsigned tempo) {
    sfbank_lock(e->core.bank);size_t r=song_read_unlocked(e,b,n,tempo);sfbank_unlock(e->core.bank);return r;
}
unsigned vlc_song_engine_voices(vlc_song_engine_t *e){return e?(unsigned)fluid_synth_get_active_voice_count(e->core.synth):0;}
uint64_t vlc_song_engine_frames(vlc_song_engine_t *e){return e?e->output_frames:0;}
int vlc_song_engine_failed(vlc_song_engine_t *e){return e?e->core.failed:1;}
void vlc_song_engine_guard_bypass(vlc_song_engine_t *e,int on){if(e)e->core.bypass=!!on;}
float vlc_song_engine_guard_step(vlc_song_engine_t *e){return e?e->core.max_step:0;}
void vlc_song_engine_guard_stats(vlc_song_engine_t *e,float *raw_peak,float *min_gain,uint64_t *guarded){
    if(raw_peak)*raw_peak=e?e->core.raw_peak:0;
    if(min_gain)*min_gain=e?e->core.min_gain:1;
    if(guarded)*guarded=e?e->core.guarded:0;
}
int vlc_song_engine_ended(vlc_song_engine_t *e){
    if(!e)return 1;
    return e->output_rate==RATE?e->native_units>=e->schedule->total_frames*100:e->rs_done;
}
/* ---- 1.4 seek ---- */
struct vlc_song_chase {
    size_t next; int64_t remaining; uint64_t frame;
    unsigned n, notes;
    uint8_t ev[];                            /* status a b, n of them */
};
#define CHASE_MAX (16u * (2u + 1u + 128u + 4u * 6u + 2u + 2u + 2u + 128u * 4u + 5u))
vlc_song_chase_t *vlc_song_chase_new(const midi_schedule_t *s, uint64_t frame) {
    vlc_song_chase_t *c = calloc(1, sizeof *c + 3u * CHASE_MAX); if (!c) return NULL;
    /* per-channel state up to the frame */
    static const uint8_t RPNS[6][2] = { {0,0}, {0,1}, {0,2}, {0,5}, {0,3}, {0,4} };
    struct ch { int16_t prog, pmsb, plsb, cc[128], pb_l, pb_m, cp, rpn[6][2]; uint8_t note[128]; int16_t np[128][3]; } *st = calloc(16, sizeof *st);
    if (!st) { free(c); return NULL; }
    for (int k = 0; k < 16; k++) {
        st[k].prog = st[k].pmsb = st[k].plsb = st[k].pb_l = st[k].pb_m = st[k].cp = -1;
        for (int j = 0; j < 128; j++) st[k].cc[j] = -1;
        for (int j = 0; j < 6; j++) st[k].rpn[j][0] = st[k].rpn[j][1] = -1;
    }
    size_t i = 0, last = (size_t)-1;
    for (; i < s->count && s->actions[i].frame_offset <= frame; i++) {
        const midi_action_t *a = &s->actions[i]; last = i;
        if (!a->status) continue;
        struct ch *h = &st[a->status & 15]; unsigned t = a->status & 0xF0, d1 = a->data1 & 127, d2 = a->data2 & 127;
        switch (t) {
        case 0x80: h->note[d1] = 0; break;
        case 0x90: h->note[d1] = (uint8_t)d2;      /* the program it started with (a later change does not affect it) */
            h->np[d1][0] = h->prog; h->np[d1][1] = h->pmsb; h->np[d1][2] = h->plsb; break;
        case 0xB0:
            if (d1 == 6 || d1 == 38) {          /* data entry: to the selected RPN (NRPN data is not chased) */
                if (h->cc[101] >= 0 || h->cc[100] >= 0)
                    for (int j = 0; j < 6; j++) if (h->cc[101] == RPNS[j][0] && h->cc[100] == RPNS[j][1]) h->rpn[j][d1 == 38] = (int16_t)d2;
                break;
            }
            if (d1 == 120 || d1 == 123) { memset(h->note, 0, sizeof h->note); break; }   /* sound / notes off */
            if (d1 == 121) {                     /* reset all controllers (RP-015): mod, expression, pedals, bend, RPN */
                h->cc[1] = h->cc[11] = h->cc[64] = h->cc[65] = h->cc[66] = h->cc[67] = -1;
                h->cc[98] = h->cc[99] = h->cc[100] = h->cc[101] = -1; h->pb_l = h->pb_m = h->cp = -1; break; }
            if (d1 >= 120) break;
            if (d1 == 99 || d1 == 98) { h->cc[101] = h->cc[100] = -1; }                  /* NRPN selected */
            if (d1 == 101 || d1 == 100) { h->cc[99] = h->cc[98] = -1; }
            h->cc[d1] = (int16_t)d2; break;
        case 0xC0: h->prog = (int16_t)d1; h->pmsb = h->cc[0]; h->plsb = h->cc[32]; break;
        case 0xD0: h->cp = (int16_t)d1; break;
        case 0xE0: h->pb_l = (int16_t)d1; h->pb_m = (int16_t)d2; break;
        }
    }
    c->frame = frame;
    if (last == (size_t)-1) { c->next = 0; c->remaining = 0; }
    else { c->next = last + 1; c->remaining = (int64_t)(s->actions[last].frame_offset + s->actions[last].frames - frame) * 100; }
    if (c->remaining < 0) c->remaining = 0;
#define EV(S, A, B) do { if (c->n < CHASE_MAX) { c->ev[3 * c->n] = (uint8_t)(S); c->ev[3 * c->n + 1] = (uint8_t)(A); c->ev[3 * c->n + 2] = (uint8_t)(B); c->n++; } } while (0)
    for (unsigned k = 0; k < 16; k++) {
        struct ch *h = &st[k]; unsigned cc = 0xB0 | k;
        if (h->prog >= 0) {
            if (h->pmsb >= 0) EV(cc, 0, h->pmsb);
            if (h->plsb >= 0) EV(cc, 32, h->plsb);
            EV(0xC0 | k, h->prog, 0);
        }
        for (unsigned j = 1; j < 120; j++) {
            if (j == 32 || j == 6 || j == 38 || (j >= 96 && j <= 101) || h->cc[j] < 0) continue;
            EV(cc, j, h->cc[j]);
        }
        for (int j = 0; j < 6; j++) if (h->rpn[j][0] >= 0 || h->rpn[j][1] >= 0) {
            EV(cc, 101, RPNS[j][0]); EV(cc, 100, RPNS[j][1]);
            if (h->rpn[j][0] >= 0) EV(cc, 6, h->rpn[j][0]);
            if (h->rpn[j][1] >= 0) EV(cc, 38, h->rpn[j][1]);
        }
        if (h->cc[99] >= 0 || h->cc[98] >= 0) { if (h->cc[99] >= 0) EV(cc, 99, h->cc[99]); if (h->cc[98] >= 0) EV(cc, 98, h->cc[98]); }
        else { EV(cc, 101, h->cc[101] >= 0 ? h->cc[101] : 127); EV(cc, 100, h->cc[100] >= 0 ? h->cc[100] : 127); }
        if (h->cc[0] >= 0 && h->cc[0] != h->pmsb) EV(cc, 0, h->cc[0]);
        if (h->cc[32] >= 0 && h->cc[32] != h->plsb) EV(cc, 32, h->cc[32]);
        if (h->pb_l >= 0) EV(0xE0 | k, h->pb_l, h->pb_m);
        if (h->cp >= 0) EV(0xD0 | k, h->cp, 0);
    }
    /* held notes, each with the program it started with: a note held across a program change keeps its
     * first sound, as in the song; the channel's current program is restored after it (FluidSynth picks
     * the preset at note-on, so the order matters: engine_seek sends these directly, not queued) */
#define D0(x) ((x) < 0 ? 0 : (x))
    for (unsigned k = 0; k < 16; k++) if (k != 9) {
        struct ch *h = &st[k]; int changed = 0;
        for (unsigned j = 0; j < 128; j++) if (h->note[j]) {
            int16_t *p = h->np[j];
            int differs = D0(p[0]) != D0(h->prog) || D0(p[1]) != D0(h->pmsb) || D0(p[2]) != D0(h->plsb);
            int cur = changed && !differs;
            if (differs || cur) {
                const int16_t *q = differs ? p : (const int16_t[3]){ h->prog, h->pmsb, h->plsb };
                EV(0xB0 | k, 0, D0(q[1])); EV(0xB0 | k, 32, D0(q[2])); EV(0xC0 | k, D0(q[0]), 0);
                changed = differs;
            }
            EV(0x90 | k, j, h->note[j]); c->notes++;
        }
        if (changed) {
            EV(0xB0 | k, 0, D0(h->pmsb)); EV(0xB0 | k, 32, D0(h->plsb)); EV(0xC0 | k, D0(h->prog), 0);
            if (h->cc[0] >= 0 && h->cc[0] != D0(h->pmsb)) EV(0xB0 | k, 0, h->cc[0]);
            if (h->cc[32] >= 0 && h->cc[32] != D0(h->plsb)) EV(0xB0 | k, 32, h->cc[32]);
        }
    }
#undef D0
#undef EV
    free(st);
    return c;
}
void vlc_song_chase_free(vlc_song_chase_t *c) { free(c); }
unsigned vlc_song_chase_events(const vlc_song_chase_t *c) { return c ? c->n : 0; }
unsigned vlc_song_chase_notes(const vlc_song_chase_t *c) { return c ? c->notes : 0; }
const uint8_t *vlc_song_chase_list(const vlc_song_chase_t *c, unsigned *n) { *n = c ? c->n : 0; return c ? c->ev : NULL; }
static void song_seek_unlocked(vlc_song_engine_t *e, const vlc_song_chase_t *c) {
    if (!e || !c || e->core.failed) return;
    vlc_core_t *k = &e->core;
    k->npending = 0;
    /* system reset = fresh channel state; then all sounds off, AFTER it: in FluidSynth 2.6.2 a reset's own
     * sounds-off is undone by its channel reset (the voices keep sounding), an explicit one after it is not */
    fluid_synth_system_reset(k->synth); fluid_synth_all_sounds_off(k->synth, -1); fluid_synth_cc(k->synth, 0, 0, 0);
    for (unsigned i = 0; i < c->n; i++) send_event(k->synth, c->ev[3 * i], c->ev[3 * i + 1], c->ev[3 * i + 2]);   /* in order */
    e->next = c->next; e->remaining = c->remaining; e->native_units = c->frame * 100;
    e->output_frames = c->frame * e->output_rate / RATE;
    e->cache_pos = e->cache_len = 0; e->phase = 0; e->rs_started = e->rs_b_valid = e->rs_done = 0;
}
void vlc_song_engine_seek(vlc_song_engine_t *e, const vlc_song_chase_t *c) {
    sfbank_lock(e->core.bank);song_seek_unlocked(e,c);sfbank_unlock(e->core.bank);
}
uint64_t vlc_song_engine_source_frame(vlc_song_engine_t *e) { return e ? e->native_units / 100 : 0; }

static void core_free(vlc_core_t *c) {
    if(c->synth){
        /* Deleting the synth stops its voices (sample use counts go down): serialised with every
         * other engine that shares these samples. The shared sfont is taken out first, so
         * delete_fluid_synth does not free it. */
        sfbank_lock(c->bank);
        if(c->bank)fluid_synth_remove_sfont(c->synth,(fluid_sfont_t *)sfbank_sfont(c->bank));
        delete_fluid_synth(c->synth);
        sfbank_unlock(c->bank);
    }
    if(c->settings)delete_fluid_settings(c->settings);
    sfbank_release(c->bank);
    free(c->pending);memset(c,0,sizeof *c);
}
/* The calibrated profile's FluidSynth settings (also used by sfbank.c for the holder that loads a
 * bank, so the loaders see the same sample rate, bank-select style and sample-loading mode). */
int vlc_profile_settings(void *settings,double gain) {
    fluid_settings_t *s=settings;
#define NUM(k,v) if(fluid_settings_setnum(s,k,v)!=FLUID_OK)return -1;
#define INT(k,v) if(fluid_settings_setint(s,k,v)!=FLUID_OK)return -1;
#define STR(k,v) if(fluid_settings_setstr(s,k,v)!=FLUID_OK)return -1;
    NUM("synth.sample-rate",44100);NUM("synth.gain",gain);
    INT("synth.polyphony",256);INT("synth.cpu-cores",1);INT("synth.threadsafe-api",0);
    INT("synth.dynamic-sample-loading",0);INT("synth.min-note-length",0);
    STR("synth.midi-bank-select","gs");STR("synth.reverb.engine","lex");
    NUM("synth.reverb.room-size",.5);NUM("synth.reverb.damp",.2);
    NUM("synth.reverb.width",1.3);NUM("synth.reverb.level",.7);NUM("synth.chorus.level",.6);
    if(fluid_settings_get_type(s,"synth.limiter.active")!=FLUID_NO_TYPE){INT("synth.limiter.active",0);}
#undef NUM
#undef INT
#undef STR
    return 0;
}
/* The single calibrated profile. Worker-only: allocates and loads the bank. */
static const char *core_init(vlc_core_t *c,const char *bank,size_t capacity,int live,unsigned cores) {
    const char *why="allocation failed";char err[160];
    memset(c,0,sizeof *c);c->gain=1;c->min_gain=1;c->rel_s=1;c->last_g=1;c->box_sum=BOX;
    for(unsigned i=0;i<BOX;i++)c->box[i]=1.f;
    {static pthread_once_t once=PTHREAD_ONCE_INIT;pthread_once(&once,tp_coef_init);}
    {const char *g=getenv("AVB_PEAK_GUARD");c->vlc_guard=g&&!strcmp(g,"vlc");}
    c->capacity=capacity;c->pending=calloc(c->capacity,sizeof *c->pending);if(!c->pending)return why;
    /* the bank is loaded once and shared (sfbank.c); its banks.txt gain is this engine's synth.gain */
    c->bank=live?sfbank_acquire_live(bank,err,sizeof err):sfbank_acquire(bank,err,sizeof err);if(!c->bank)return "cannot load song bank";
    c->settings=new_fluid_settings();if(!c->settings)return why;
    if(vlc_profile_settings(c->settings,sfbank_gain(c->bank)))return "settings";
    if(cores>1){fluid_settings_setint(c->settings,"synth.cpu-cores",(int)cores);
        fluid_settings_setint(c->settings,"audio.realtime-prio",0);}
    c->synth=new_fluid_synth(c->settings);if(!c->synth)return why;
    sfbank_lock(c->bank);
    int id=fluid_synth_add_sfont(c->synth,(fluid_sfont_t *)sfbank_sfont(c->bank));   /* also resets the presets */
    sfbank_unlock(c->bank);
    if(id==FLUID_FAILED){sfbank_release(c->bank);c->bank=NULL;return "cannot load song bank";}
    fluid_synth_set_interp_method(c->synth,-1,FLUID_INTERP_LINEAR);
    fluid_synth_cc(c->synth,0,0,0);return NULL;
}
void vlc_song_engine_delete(vlc_song_engine_t *e) {
    if(!e)return;
    core_free(&e->core);free(e);
}
vlc_song_engine_t *vlc_song_engine_new_parallel(const midi_schedule_t *schedule,const char *bank,
                                     unsigned output_rate,unsigned cores,char *err,size_t cap) {
    const char *why="allocation failed";vlc_song_engine_t *e=calloc(1,sizeof *e);if(!e)goto fail;
    e->schedule=schedule;e->output_rate=output_rate;
    if(!output_rate||output_rate>192000){why="unsupported mixer rate";goto fail;}
    /* Upper bound on pending messages: all channel events, allocated in worker. */
    if((why=core_init(&e->core,bank,schedule->channel_events+1,0,cores)))goto fail;
    return e;
fail:
    if(cap)snprintf(err,cap,"%s",why);
    vlc_song_engine_delete(e);return NULL;
}

vlc_song_engine_t *vlc_song_engine_new(const midi_schedule_t *s,const char *b,
                                     unsigned rate,char *err,size_t cap){
    return vlc_song_engine_new_parallel(s,b,rate,1,err,cap);
}

/* ---- Live renderer: same core, events supplied by the audio thread ---- */
struct vlc_live_engine {
    vlc_core_t core;
    unsigned output_rate;
    uint64_t output_frames;
    float rs_a[2],rs_b[2],cache[LIVE_CHUNK*2];
    unsigned cache_pos,cache_len;
    uint64_t phase;
    int rs_started;
};
vlc_live_engine_t *vlc_live_engine_new(const char *bank,unsigned output_rate,size_t max_events,
                                     char *err,size_t cap) {
    const char *why="allocation failed";vlc_live_engine_t *e=calloc(1,sizeof *e);if(!e)goto fail;
    e->output_rate=output_rate;
    if(!output_rate||output_rate>192000){why="unsupported mixer rate";goto fail;}
    if((why=core_init(&e->core,bank,max_events+1,1,1)))goto fail;
    return e;
fail:
    if(cap)snprintf(err,cap,"%s",why);
    vlc_live_engine_delete(e);return NULL;
}
void vlc_live_engine_delete(vlc_live_engine_t *e){if(!e)return;core_free(&e->core);free(e);}
int vlc_live_engine_event(vlc_live_engine_t *e,uint8_t status,uint8_t a,uint8_t b) {
    if(!e||status<0x80||status>=0xf0)return -1;
    sfbank_lock(e->core.bank);
    if(e->core.npending==e->core.capacity)core_flush(&e->core); /* unreachable when sized by caller */
    int r=core_event(&e->core,status,a,b);
    sfbank_unlock(e->core.bank);return r;
}
void vlc_live_engine_panic(vlc_live_engine_t *e) {
    if(!e)return;
    e->core.npending=0;
    sfbank_lock(e->core.bank);
    for(int c=0;c<16;c++){fluid_synth_all_sounds_off(e->core.synth,c);fluid_synth_cc(e->core.synth,c,121,0);}
    sfbank_unlock(e->core.bank);
}
void vlc_live_engine_reset(vlc_live_engine_t *e) {
    if(!e)return;
    e->core.npending=0;
    sfbank_lock(e->core.bank);fluid_synth_system_reset(e->core.synth);fluid_synth_cc(e->core.synth,0,0,0);sfbank_unlock(e->core.bank);
}
static size_t live_native(vlc_live_engine_t *e,float *b,size_t n) {
    vlc_core_t *c=&e->core;
    if(c->failed||!n)return 0;
    core_flush(c);
    if(fluid_synth_write_float(c->synth,(int)n,b,0,2,b,1,2)!=FLUID_OK){c->failed=1;return 0;}
    limit(c,b,n);return n;
}
static size_t live_read_unlocked(vlc_live_engine_t *e,float *b,size_t n) {
    if(!e||e->core.failed)return 0;
    size_t done=0;
    if(e->output_rate==RATE)done=live_native(e,b,n);
    else {
        /* Events posted before this call take effect at the next 44.1-kHz chunk. */
        if(!e->rs_started){e->rs_started=1;if(live_native(e,e->cache,LIVE_CHUNK)!=LIVE_CHUNK)return 0;
            e->cache_len=LIVE_CHUNK;e->rs_a[0]=e->cache[0];e->rs_a[1]=e->cache[1];
            e->rs_b[0]=e->cache[2];e->rs_b[1]=e->cache[3];e->cache_pos=2;}
        while(done<n) {
            float f=(float)e->phase/(float)e->output_rate;
            b[2*done]=e->rs_a[0]+(e->rs_b[0]-e->rs_a[0])*f;
            b[2*done+1]=e->rs_a[1]+(e->rs_b[1]-e->rs_a[1])*f;done++;
            e->phase+=RATE;
            while(e->phase>=e->output_rate) {
                e->phase-=e->output_rate;
                if(e->cache_pos==e->cache_len){
                    if(live_native(e,e->cache,LIVE_CHUNK)!=LIVE_CHUNK)return done;
                    e->cache_pos=0;e->cache_len=LIVE_CHUNK;}
                memcpy(e->rs_a,e->rs_b,sizeof e->rs_a);
                e->rs_b[0]=e->cache[2*e->cache_pos];e->rs_b[1]=e->cache[2*e->cache_pos+1];e->cache_pos++;
            }
        }
    }
    e->output_frames+=done;return done;
}
size_t vlc_live_engine_read(vlc_live_engine_t *e,float *b,size_t n) {
    sfbank_lock(e->core.bank);size_t r=live_read_unlocked(e,b,n);sfbank_unlock(e->core.bank);return r;
}
unsigned vlc_live_engine_voices(vlc_live_engine_t *e){return e?(unsigned)fluid_synth_get_active_voice_count(e->core.synth):0;}
uint64_t vlc_live_engine_frames(vlc_live_engine_t *e){return e?e->output_frames:0;}
int vlc_live_engine_failed(vlc_live_engine_t *e){return e?e->core.failed:1;}
