#include "mixer.h"
#include "music.h"
#include "plat.h"
#include "events.h"
#include "chmap.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

typedef struct { const int16_t *data; uint32_t frames; } sfx_t;
typedef struct {
    const int16_t *data; uint32_t frames, pos;
    uint16_t gain;      /* 0..256 */
    uint8_t  active, loop, protect, notify, sfxno;
    uint32_t started;   /* age counter for voice stealing */
    uint16_t outmask;   /* v1.3: bit o = mixed into output o (default output 0) */
    uint8_t  auto_out; /* follows hardware default until explicitly addressed */
    uint8_t  mode, ppos; /* v1.3: VM_PAN pan / VM_SPK speaker / VM_ROOM angle (default pan 80) */
} voice_t;

static sfx_t    sfx[MIX_MAX_SFX];
static voice_t  vc[MIX_VOICES];
static volatile uint16_t master_gain = 256, music_gain = 256;
static uint32_t age, clips;
static uint8_t  master_v = 255, music_v = 255;
static int      auto_pool = MIX_VOICES;
/* duck (v0.5): gain on the music + aux (MIDI/song) buses, ramped per frame */
static float    duck_cur = 1.0f, duck_tgt = 1.0f, duck_step = 0.0f;
static uint8_t  duck_v = 255;
static uint32_t mix_rate = 44100;
#define MIX_MAX_BLOCK 1024
static int32_t  aux_acc[MIX_MAX_BLOCK * 2];
static int16_t  mbuf[MIX_MAX_BLOCK * MUS_MAXCH];

/* v1.0: several aux sources. "duck" sources (MIDI, songs, chip music) go
 * through the duck gain with the music stream; "dry" sources (live chips)
 * are game sound like sfx and are never ducked.
 * v1.3: each source belongs to a bus (BUSR_*) that can be routed to an output. */
#define MAX_AUX 4
static mixer_aux_fn aux_d[MAX_AUX], aux_n[MAX_AUX];
static uint8_t aux_d_bus[MAX_AUX], aux_n_bus[MAX_AUX];
static int n_aux_d, n_aux_n;
static int      mono_out;
void mixer_set_aux(mixer_aux_fn fn) { aux_d[0] = fn; aux_d_bus[0] = BUSR_MIDI; if (!n_aux_d) n_aux_d = 1; }
int mixer_add_aux_bus(mixer_aux_fn fn, int duck, unsigned bus)
{
    if (duck) { if (n_aux_d >= MAX_AUX) return -1; aux_d_bus[n_aux_d] = (uint8_t)bus; aux_d[n_aux_d++] = fn; }
    else { if (n_aux_n >= MAX_AUX) return -1; aux_n_bus[n_aux_n] = (uint8_t)bus; aux_n[n_aux_n++] = fn; }
    return 0;
}
int mixer_add_aux(mixer_aux_fn fn, int duck) { return mixer_add_aux_bus(fn, duck, duck ? BUSR_CHIP : BUSR_LIVE); }
void mixer_set_mono(int on) { mono_out = on; }
int  mixer_mono(void) { return mono_out; }

/* ---- v1.3 outputs ---- */
typedef struct {
    uint8_t  nch;                 /* 0 = absent */
    int8_t   ch[MIX_MAXCH];       /* speaker role -> channel, -1 = none */
    uint16_t sgain[MIX_MAXCH];    /* per speaker role, 256 = unity */
    float    lim_g, hr_g;
} mout_t;
static mout_t   outs[MIX_OUTS];
static uint16_t default_mask = 1;
static uint8_t bus_explicit[6];
static uint16_t bus_mask[6];      /* BUSR_* -> outputs: bit o = output o, MIX_RM_ALLWIRED = every wired output */
static uint8_t  bus_pmode[6], bus_ppos[6];   /* 1.4 bus placement (MIX_BP_*; 0 = front L/R, the default) */
static float    bpg[6][MIX_OUTS][MIX_MAXCH][2];  /* per block: placement gains of a bus on an output ... */
static uint8_t  bpx[6][MIX_OUTS];                /* ... and 1 if they differ from the plain front-pair add */
static mixer_sink_fn sink;
/* 1.4 sound (CAPS2 0800): SFX bus volume and a balance per bus (BUSR_* 1-5, MIX_BUS_SFX 6). 128 = centre =
 * both sides at unity, so the default mix is bit for bit what it was. */
static volatile uint16_t sfx_gain = 256;
static uint8_t  sfx_v = 255;
static volatile uint8_t bus_bal[MIX_BUS_SFX + 1] = { 128, 128, 128, 128, 128, 128, 128 };
static void bal_gains(uint8_t p, int32_t *gl, int32_t *gr)       /* 0..256 each */
{
    if (p == 128) { *gl = *gr = 256; return; }
    if (p < 128) { *gl = 256; *gr = (int32_t)p * 2; return; }
    *gr = 256; *gl = (int32_t)(255 - p) * 256 / 127;
}
static void bal_apply(int32_t *b, uint32_t n, uint8_t p)
{
    if (p == 128) return;
    int32_t gl, gr; bal_gains(p, &gl, &gr);
    for (uint32_t k = 0; k < n; k++) { b[2 * k] = (b[2 * k] * gl) >> 8; b[2 * k + 1] = (b[2 * k + 1] * gr) >> 8; }
}
static int32_t  oacc[MIX_OUTS][MIX_MAX_BLOCK * MIX_MAXCH];
static int16_t  obuf[MIX_MAX_BLOCK * MIX_MAXCH];
static int32_t  vtmp[MIX_MAX_BLOCK * 2];
static int32_t  busbuf[2 * MAX_AUX][MIX_MAX_BLOCK * 2];
static float    darr[MIX_MAX_BLOCK];

static void set_out_locked(unsigned o, unsigned nch, const int8_t *role_ch)
{
    mout_t *m = &outs[o];
    if (nch > MIX_MAXCH) nch = MIX_MAXCH;
    m->nch = (uint8_t)nch;
    for (int r = 0; r < MIX_MAXCH; r++) {
        int c = role_ch ? role_ch[r] : (r < (int)nch ? r : -1);
        if (nch == 2 && !role_ch) c = r == SPK_FL ? 0 : r == SPK_FR ? 1 : -1;
        if (nch == 1 && !role_ch) c = r == SPK_FL || r == SPK_FR ? 0 : -1;
        m->ch[r] = (int8_t)(c >= 0 && c < (int)nch ? c : -1);
    }
    m->lim_g = m->hr_g = 1.0f;
}
void mixer_set_sink(mixer_sink_fn fn) { sink = fn; }
void mixer_set_output(unsigned o, unsigned nch, const int8_t *role_ch)
{
    if (o >= MIX_OUTS || (o == 0 && nch == 0)) return;   /* output 0 never goes away */
    plat_lock(); set_out_locked(o, nch, role_ch); plat_unlock();
}
unsigned mixer_output_nch(unsigned o) { return o < MIX_OUTS ? outs[o].nch : 0; }
/* "all outputs" (FF) leaves out music-only outputs (Bluetooth: 150-300 ms late, no use for sound effects) */
static uint16_t allout_mask = 0xFFFF;
/* multi-route: a bus plays on every present output in its mask (bits 0-8; MIX_RM_ALLWIRED adds every
 * output that FF reaches, so Bluetooth is left out unless its bit 5 is set as well) */
void mixer_route_bus_mask(unsigned bus, unsigned mask)
{
    mask &= MIX_RM_OUTS | MIX_RM_ALLWIRED;
    if (!mask || bus > BUSR_LIVE) return;              /* no output at all: ignored (use the bus volume to mute) */
    plat_lock();
    for (unsigned b = 1; b <= BUSR_LIVE; b++) if (!bus || bus == b) {
        bus_mask[b] = (uint16_t)mask; bus_explicit[b] = 1;
    }
    plat_unlock();
}
/* Hardware policy only changes destinations that the program has not chosen. */
void mixer_default_output(unsigned o)
{
    uint16_t mask = o < MIX_OUTS ? (uint16_t)(1u << o) : 0;
    plat_lock();
    default_mask = mask;
    for (unsigned b = 1; b <= BUSR_LIVE; b++)
        if (!bus_explicit[b]) bus_mask[b] = mask;
    for (unsigned v = 0; v < MIX_VOICES; v++)
        if (vc[v].auto_out) vc[v].outmask = mask;
    plat_unlock();
}
void mixer_route_bus(unsigned bus, unsigned o)        /* 3B: one output 0-8, or FF = all wired outputs */
{
    if (o == MIX_ALLOUT) mixer_route_bus_mask(bus, MIX_RM_ALLWIRED);
    else if (o < MIX_OUTS) mixer_route_bus_mask(bus, 1u << o);
}
unsigned mixer_bus_route_mask(unsigned bus) { return bus >= 1 && bus <= BUSR_LIVE ? bus_mask[bus] : 0; }
unsigned mixer_bus_route(unsigned bus)                /* 1.3 view: the output, FF = all wired, else the lowest */
{
    unsigned m = mixer_bus_route_mask(bus);
    if (m == MIX_RM_ALLWIRED) return MIX_ALLOUT;
    m &= MIX_RM_OUTS;
    for (unsigned o = 0; o < MIX_OUTS; o++) if (m & (1u << o)) return o;
    return 0;
}
void mixer_set_out_music_only(unsigned o, int on)
{
    if (o == 0 || o >= MIX_OUTS) return;              /* output 0 always takes FF */
    plat_lock();
    if (on) allout_mask &= (uint16_t)~(1u << o); else allout_mask |= (uint16_t)(1u << o);
    plat_unlock();
}
static uint16_t outmask_of(unsigned o) { return o == MIX_ALLOUT ? allout_mask : o < MIX_OUTS ? (uint16_t)(1u << o) : 0; }
void mixer_set_out_gain(unsigned o, uint8_t l, uint8_t r)
{
    if (o >= MIX_OUTS) return;
    uint16_t gl = (uint16_t)(l + (l >> 7)), gr = (uint16_t)(r + (r >> 7)), gc = (uint16_t)((gl + gr) / 2);
    plat_lock();
    for (int s = 0; s < MIX_MAXCH; s++)
        outs[o].sgain[s] = s == SPK_FL || s == SPK_RL || s == SPK_RLC ? gl : s == SPK_FR || s == SPK_RR || s == SPK_RRC ? gr : gc;
    plat_unlock();
}
void mixer_set_spk_gain(unsigned o, unsigned spk, uint8_t v)
{
    if (o >= MIX_OUTS || spk >= MIX_MAXCH) return;
    plat_lock(); outs[o].sgain[spk] = (uint16_t)(v + (v >> 7)); plat_unlock();
}

/* equal-power pan: pan 80 = centre (gain 1 on both), 00 / FF = one side at sqrt(2) */
static void pan_lr(float x, float *gl, float *gr)       /* x -1 (left) .. +1 (right) */
{
    if (x < -1.0f) x = -1.0f; else if (x > 1.0f) x = 1.0f;
    float th = (x + 1.0f) * 0.78539816f;                 /* 0 .. pi/2 */
    *gl = 1.41421356f * cosf(th); *gr = 1.41421356f * sinf(th);
}
static float pan_x(uint8_t p) { return p >= 128 ? (float)(p - 128) / 127.0f : (float)(p - 128) / 128.0f; }
/* speaker angles (degrees, clockwise from front centre) for the room pan */
static float spk_angle(int r, const mout_t *m)
{
    int back = m->ch[SPK_RLC] >= 0 || m->ch[SPK_RRC] >= 0;   /* 7.1: RL/RR are the side surrounds */
    switch (r) {
    case SPK_FC: return 0; case SPK_FR: return 30; case SPK_FL: return 330;
    case SPK_RR: return back ? 90 : 110; case SPK_RL: return back ? 270 : 250;
    case SPK_RRC: return 150; case SPK_RLC: return 210;
    default: return -1;
    }
}
/* pairwise equal-power room pan of a mono source at angle a (degrees 0-360): the nearest speaker
 * counter-clockwise (r1, gain g1) and clockwise (r2, g2); 0 if the output has no angled speaker */
static int room_pair(const mout_t *m, float a, int *r1o, float *g1o, int *r2o, float *g2o)
{
    float best1 = -1, best2 = -1; int r1 = -1, r2 = -1;
    for (int r = 0; r < MIX_MAXCH; r++) {
        float sa = spk_angle(r, m); if (sa < 0 || m->ch[r] < 0) continue;
        float dccw = fmodf(a - sa + 360.0f, 360.0f), dcw = fmodf(sa - a + 360.0f, 360.0f);
        if (r1 < 0 || dccw < best1) { best1 = dccw; r1 = r; }
        if (r2 < 0 || dcw < best2) { best2 = dcw; r2 = r; }
    }
    if (r1 < 0) return 0;
    float span = best1 + best2, t = span > 0.0f ? best1 / span : 0.0f;
    *r1o = r1; *r2o = r2; *g1o = cosf(t * 1.57079633f); *g2o = sinf(t * 1.57079633f);
    return 1;
}
void mixer_voice_gains(unsigned mode, uint8_t pos, unsigned o, float g[MIX_MAXCH][2])
{
    memset(g, 0, sizeof(float) * MIX_MAXCH * 2);
    if (o >= MIX_OUTS || !outs[o].nch) return;
    const mout_t *m = &outs[o];
    int fl = m->ch[SPK_FL], fr = m->ch[SPK_FR];
    float gl, gr;
    if (mode == VM_PAN && pos == 0x80) {                 /* centre: the sample's own stereo */
        if (fl >= 0 && fl == fr) { g[fl][0] = g[fl][1] = 0.5f; return; }
        if (fl >= 0) g[fl][0] += 1.0f;
        if (fr >= 0) g[fr][1] += 1.0f;
        return;
    }
    if (mode == VM_SPK && pos < MIX_MAXCH) {             /* that one speaker (mono) */
        static const int8_t alt[MIX_MAXCH] = { -1, -1, -1, -1, SPK_RLC, SPK_RRC, SPK_RL, SPK_RR };
        int r = m->ch[pos] >= 0 ? (int)pos : alt[pos] >= 0 && m->ch[alt[pos]] >= 0 ? alt[pos] : -1;
        if (r >= 0) { g[m->ch[r]][0] = g[m->ch[r]][1] = 0.5f; return; }   /* 5.1: back <-> surround */
    }
    if (mode == VM_ROOM && m->nch > 2) {                 /* pairwise equal-power around the room */
        int r1, r2; float g1, g2;
        if (room_pair(m, (float)pos * (360.0f / 256.0f), &r1, &g1, &r2, &g2)) {
            g[m->ch[r1]][0] += 0.5f * g1; g[m->ch[r1]][1] += 0.5f * g1;
            if (r2 != r1) { g[m->ch[r2]][0] += 0.5f * g2; g[m->ch[r2]][1] += 0.5f * g2; }
            return;
        }
    }
    float x;                                             /* everything else: mono L/R pan on the front pair */
    if (mode == VM_SPK) x = pos == SPK_FL || pos == SPK_RL || pos == SPK_RLC ? -1.0f : pos == SPK_FR || pos == SPK_RR || pos == SPK_RRC ? 1.0f : 0.0f;
    else if (mode == VM_ROOM) x = sinf((float)pos * (6.28318531f / 256.0f));
    else x = pan_x(pos);
    pan_lr(x, &gl, &gr);
    if (fl >= 0 && fl == fr) { g[fl][0] += 0.5f; g[fl][1] += 0.5f; return; }   /* mono output */
    if (fl >= 0) { g[fl][0] += 0.5f * gl; g[fl][1] += 0.5f * gl; }
    if (fr >= 0) { g[fr][0] += 0.5f * gr; g[fr][1] += 0.5f * gr; }
}


/* ---- 1.4 bus placement ---- */
static const int8_t spk_alt[MIX_MAXCH] = { -1, -1, -1, -1, SPK_RLC, SPK_RRC, SPK_RL, SPK_RR };  /* 5.1 <-> 7.1 */
static int spk_side(int r) { return r == SPK_FL || r == SPK_RL || r == SPK_RLC ? -1 : r == SPK_FR || r == SPK_RR || r == SPK_RRC ? 1 : 0; }
static float snap(float x) { return fabsf(x) < 1e-5f ? 0.0f : fabsf(x - 1.0f) < 1e-5f ? 1.0f : x; }
void mixer_bus_gains(unsigned mode, uint8_t pos, unsigned o, float g[MIX_MAXCH][2])
{
    memset(g, 0, sizeof(float) * MIX_MAXCH * 2);
    if (o >= MIX_OUTS || !outs[o].nch) return;
    const mout_t *m = &outs[o];
    int fl = m->ch[SPK_FL], fr = m->ch[SPK_FR];
    if (fl >= 0 && fl == fr) { g[fl][0] = g[fl][1] = 0.5f; return; }      /* mono output: (L+R)/2, as always */
    if (mode == MIX_BP_SPKS && pos && !(pos & (pos - 1))) { mode = MIX_BP_SPK; pos = (uint8_t)__builtin_ctz(pos); }
    if (mode == MIX_BP_SPK && pos < MIX_MAXCH) { mixer_voice_gains(VM_SPK, pos, o, g); return; }   /* as an SPK sound */
    if (mode == MIX_BP_SPKS && pos) {
        unsigned set = 0, sides = 0;
        for (int r = 0; r < MIX_MAXCH; r++) {
            if (!(pos & (1u << r))) continue;
            sides |= spk_side(r) < 0 ? 1u : spk_side(r) > 0 ? 2u : 0u;
            int q = m->ch[r] >= 0 ? r : spk_alt[r] >= 0 && m->ch[spk_alt[r]] >= 0 ? spk_alt[r] : -1;
            if (q >= 0) set |= 1u << q;
        }
        if (set && (set & (set - 1))) {                  /* two or more speakers */
            unsigned sl = 0, sr = 0;
            for (int r = 0; r < MIX_MAXCH; r++) if (set & (1u << r)) { if (spk_side(r) < 0) sl |= 1u << r; else if (spk_side(r) > 0) sr |= 1u << r; }
            if (sl && sr) {                              /* both sides: each speaker takes its side's channel */
                for (int r = 0; r < MIX_MAXCH; r++) if (set & (1u << r)) {
                    int c = m->ch[r], sd = spk_side(r);
                    if (sd < 0) g[c][0] += 1.0f; else if (sd > 0) g[c][1] += 1.0f; else { g[c][0] += 0.5f; g[c][1] += 0.5f; }
                }
                return;
            }
            /* one side only (or only centre / sub): never drop a channel. The side speakers keep the stereo
             * along the front-back axis: L on the front-most, R on the rear-most, (L+R)/2 on any in between;
             * a single side speaker, the centre and the sub get (L+R)/2 */
            unsigned side = sl | sr; int fr_r = -1, bk_r = -1; float fa = 999.0f, ba = -1.0f;
            for (int r = 0; r < MIX_MAXCH; r++) if (side & (1u << r)) {
                float a = spk_angle(r, m); a = a > 180.0f ? 360.0f - a : a;   /* 0 = front, 180 = back */
                if (a < fa) { fa = a; fr_r = r; }
                if (a > ba) { ba = a; bk_r = r; }
            }
            for (int r = 0; r < MIX_MAXCH; r++) if (set & (1u << r)) {
                int c = m->ch[r];
                if ((side & (side - 1)) && r == fr_r) g[c][0] += 1.0f;
                else if ((side & (side - 1)) && r == bk_r) g[c][1] += 1.0f;
                else { g[c][0] += 0.5f; g[c][1] += 0.5f; }
            }
            return;
        }
        if (set) { mixer_voice_gains(VM_SPK, (uint8_t)__builtin_ctz(set), o, g); return; }
        if (sides == 1 || sides == 2) {                  /* none there, one side only: fold onto that front speaker */
            int c = sides == 1 ? fl : fr;
            if (c >= 0) { g[c][0] = g[c][1] = 0.70710678f; return; }
        }
    }
    if (mode == MIX_BP_ROOM) {
        float a = (float)pos * (360.0f / 256.0f);
        if (m->nch > 2) {                                /* L and R 30 degrees either side, left kept on the left */
            float as[2] = { a - 30.0f, a + 30.0f };
            if (pos > 0x40 && pos < 0xC0) { float t = as[0]; as[0] = as[1]; as[1] = t; }
            int ok = 1;
            for (int s = 0; s < 2 && ok; s++) {
                int r1, r2; float g1, g2, x = as[s] < 0.0f ? as[s] + 360.0f : as[s] >= 360.0f ? as[s] - 360.0f : as[s];
                if (!(ok = room_pair(m, x, &r1, &g1, &r2, &g2))) break;
                g[m->ch[r1]][s] += g1; if (r2 != r1) g[m->ch[r2]][s] += g2;
            }
            if (ok) { for (int c = 0; c < MIX_MAXCH; c++) { g[c][0] = snap(g[c][0]); g[c][1] = snap(g[c][1]); } return; }
            memset(g, 0, sizeof(float) * MIX_MAXCH * 2);
        }
        /* stereo: a balance that keeps the stereo image at front / back and folds it to one side at 40 / C0 */
        float x = sinf((float)pos * (6.28318531f / 256.0f));
        for (int s = 0; s < 2; s++) {
            float xs = 2.0f * x + (s ? 1.0f : -1.0f);
            if (xs < -1.0f) xs = -1.0f; else if (xs > 1.0f) xs = 1.0f;
            float th = (xs + 1.0f) * 0.78539816f;
            if (fl >= 0) g[fl][s] = snap(cosf(th));
            if (fr >= 0) g[fr][s] = snap(sinf(th));
        }
        return;
    }
    if (fl >= 0) g[fl][0] = 1.0f;                        /* front (default) */
    if (fr >= 0) g[fr][1] = 1.0f;
}
void mixer_place_bus(unsigned bus, unsigned mode, uint8_t pos)
{
    if (bus > BUSR_LIVE || mode > MIX_BP_SPKS || (mode == MIX_BP_SPK && pos >= MIX_MAXCH) || (mode == MIX_BP_SPKS && !pos)) return;
    if (mode == MIX_BP_FRONT) pos = 0;
    plat_lock();
    for (unsigned b = bus ? bus : 1; b <= (bus ? bus : (unsigned)BUSR_LIVE); b++) { bus_pmode[b] = (uint8_t)mode; bus_ppos[b] = pos; }
    plat_unlock();
}
unsigned mixer_bus_place(unsigned bus) { return bus >= 1 && bus <= BUSR_LIVE ? (unsigned)bus_pmode[bus] << 8 | bus_ppos[bus] : 0; }

static uint16_t v2g(uint8_t v) { return (uint16_t)(v + (v >> 7)); } /* 255 -> 256 */

/* ---- master-bus peak limiter (no look-ahead, single precision) ----
 * Per stereo frame: peak = max(|L|,|R|). Gain reduction g follows
 * min(1, LIM_THR/peak) with ~1 ms attack and ~150 ms release, then a
 * soft-knee saturator above LIM_KNEE catches attack overshoot so the
 * int16 hard clip is (practically) never reached. Optional headroom:
 * pre-gain 1/sqrt(active voices) above 2 voices, smoothed. */
static int      lim_on = 1;
static float    lim_g = 1.0f, hr_g = 1.0f, lim_att = 0.0f, lim_rel = 0.0f, hr_coef = 0.0f;
static float    lim_min_g = 1.0f;          /* deepest reduction seen (stats) */
#define LIM_THR   (0.89f * 32767.0f)        /* ~ -1 dBFS */
#define LIM_KNEE  (0.80f * 32767.0f)
#define LIM_CEIL  32767.0f

void mixer_set_limiter(int on) { lim_on = on; lim_g = 1.0f; hr_g = 1.0f; for (unsigned o = 0; o < MIX_OUTS; o++) outs[o].lim_g = outs[o].hr_g = 1.0f; }
int  mixer_limiter(void) { return lim_on; }
float mixer_limiter_min_gain(void) { float g = lim_min_g; lim_min_g = 1.0f; return g; }

static inline float softclip(float x)
{
    float a = fabsf(x);
    if (a <= LIM_KNEE) return x;
    const float r = LIM_CEIL - LIM_KNEE;
    float t = (a - LIM_KNEE) / r;           /* rational tanh-like curve, -> ceiling */
    float y = LIM_KNEE + r * t / (1.0f + t);
    return x < 0 ? -y : y;
}

/* Color BASIC SOUND. One producer and the render thread share the mixer
 * lock. The fixed rings include the current tone. No sample slots needed. */
enum { TONE_VOICES=8, TONE_QUEUE=256 };
typedef struct { uint8_t pitch, duration, volume, pan; } tone;
typedef struct {
    tone notes[TONE_QUEUE];
    unsigned head, count, remainder;
    uint32_t left, phase, step;
} tone_voice;
static tone_voice tones[TONE_VOICES];

int mixer_sound(const uint8_t *d, unsigned len)
{
    if (!d) return 2;
    if (len==1 && d[0]<=TONE_VOICES) {
        plat_lock();
        if (!d[0]) memset(tones,0,sizeof tones);
        else memset(&tones[d[0]-1],0,sizeof tones[0]);
        plat_unlock();
        return 0;
    }
    if (len!=5 || !d[0] || !d[1] || !d[4] || d[4]>TONE_VOICES) return 2;
    tone_voice *v=&tones[d[4]-1];
    plat_lock();
    if (v->count==TONE_QUEUE) { plat_unlock(); return 4; }
    v->notes[(v->head+v->count)%TONE_QUEUE]=(tone){d[0],d[1],d[2],d[3]};
    v->count++;
    plat_unlock();
    return 0;
}

void mixer_init(uint32_t rate)
{
    memset(tones,0,sizeof tones);
    memset(vc, 0, sizeof vc);
    memset(bus_explicit, 0, sizeof bus_explicit); default_mask = 1;
    if (!rate) rate = 44100;
    mix_rate = rate;
    lim_att = 1.0f - expf(-1.0f / (0.001f * (float)rate));   /* 1 ms   */
    lim_rel = 1.0f - expf(-1.0f / (0.150f * (float)rate));   /* 150 ms */
    hr_coef = 1.0f - expf(-1.0f / (0.020f * (float)rate));   /* 20 ms headroom glide */
    lim_g = hr_g = 1.0f;
    for (unsigned o = 0; o < MIX_OUTS; o++) {
        set_out_locked(o, o == 0 ? 2 : 0, NULL);
        for (int k = 0; k < MIX_MAXCH; k++) outs[o].sgain[k] = 256;
    }
    for (int b = 0; b <= BUSR_LIVE; b++) { bus_mask[b] = 1; bus_pmode[b] = bus_ppos[b] = 0; }  /* every bus on output 0, front */
}

int mixer_set_sfx(unsigned i, int16_t *d, uint32_t n)
{
    if (i >= MIX_MAX_SFX) return -1;
    plat_lock();
    const int16_t *old = sfx[i].data;
    sfx[i].data = d; sfx[i].frames = n;
    if (old) for (int v = 0; v < MIX_VOICES; v++) if (vc[v].active && vc[v].data == old) vc[v].active = 0;   /* 1.4: never play freed data */
    plat_unlock();
    free((void *)old);
    return 0;
}

unsigned mixer_sfx_count(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < MIX_MAX_SFX; i++) if (sfx[i].data) n++;
    return n;
}

int mixer_sfx_loaded(unsigned i)
{
    return i < MIX_MAX_SFX && sfx[i].data != NULL;
}

int mixer_play_sfx(int v, unsigned s, uint8_t vol, int loop) { return mixer_play_sfx_ex(v, s, vol, loop, 0); }
int mixer_play_sfx_ex(int v, unsigned s, uint8_t vol, int loop, int protect) { return mixer_play_sfx_n(v, s, vol, loop, protect, 0); }

void mixer_set_auto_pool(uint8_t n) { auto_pool = (n == 0 || n > MIX_VOICES) ? MIX_VOICES : n; }

int mixer_play_sfx_n(int v, unsigned s, uint8_t vol, int loop, int protect, int notify)
{
    if (s >= MIX_MAX_SFX || !sfx[s].data || !sfx[s].frames) return -1;
    plat_lock();
    if (v == MIX_AUTO || v < 0 || v >= MIX_VOICES) {
        int best = -1, np = auto_pool;
        v = -1;
        for (int i = 0; i < np; i++) if (!vc[i].active) { v = i; break; }
        if (v < 0) {   /* steal oldest non-looping, else oldest; never a protected voice */
            for (int i = 0; i < np; i++)
                if (!vc[i].protect && !vc[i].loop && (best < 0 || vc[i].started < vc[best].started)) best = i;
            if (best < 0) for (int i = 0; i < np; i++)
                if (!vc[i].protect && (best < 0 || vc[i].started < vc[best].started)) best = i;
            if (best < 0) { plat_unlock(); return -1; }   /* all protected: drop */
            v = best;
        }
    }
    voice_t *p = &vc[v];
    p->data = sfx[s].data; p->frames = sfx[s].frames; p->pos = 0;
    p->gain = v2g(vol); p->loop = (uint8_t)(loop != 0); p->protect = (uint8_t)(protect != 0);
    p->notify = (uint8_t)(notify != 0); p->sfxno = (uint8_t)s;
    p->started = ++age; p->outmask = default_mask; p->auto_out = 1; p->mode = VM_PAN; p->ppos = 0x80; p->active = 1;
    plat_unlock();
    return v;
}

int mixer_play_at(unsigned s, uint8_t vol, unsigned mode, uint8_t pos, unsigned o)
{
    int v = mixer_play_sfx_n(-1, s, vol, 0, 0, 0);
    if (v < 0) return v;
    plat_lock();
    vc[v].mode = (uint8_t)(mode <= VM_ROOM ? mode : VM_PAN); vc[v].ppos = pos; vc[v].auto_out = o == MIX_DEFAULT_OUT;
    vc[v].outmask = vc[v].auto_out ? default_mask : outmask_of(o);
    plat_unlock();
    return v;
}
void mixer_set_voice_pos(unsigned v, unsigned mode, uint8_t pos)
{
    if (v >= MIX_VOICES || mode > VM_ROOM) return;
    plat_lock(); vc[v].mode = (uint8_t)mode; vc[v].ppos = pos; plat_unlock();
}
void mixer_set_voice_out(unsigned v, unsigned o)
{
    uint16_t m = outmask_of(o);
    if (v >= MIX_VOICES || !m) return;
    plat_lock(); vc[v].outmask = m; vc[v].auto_out = 0; plat_unlock();
}

void mixer_duck(uint8_t level, uint8_t tenths)
{
    float t = (float)level / 255.0f;
    plat_lock();
    duck_v = level; duck_tgt = t;
    if (!tenths) { duck_cur = t; duck_step = 0.0f; }
    else duck_step = (t - duck_cur) / ((float)tenths * (float)mix_rate / 10.0f);
    plat_unlock();
}
uint8_t mixer_duck_level(void) { return duck_v; }

void mixer_stop_voice(unsigned v) { if (v < MIX_VOICES) { plat_lock(); vc[v].active = 0; plat_unlock(); } }
/* 1.4 SAY (CAPS2 2000): an sfx that is still being made (speech) counts as playing for WAIT SFX;
 * stopping every voice also drops those holds (stop_gen tells the maker its sound is no longer wanted) */
static uint8_t sfx_hold[MIX_MAX_SFX];
static volatile uint32_t stop_gen;
void mixer_stop_all(void)
{
    plat_lock(); for (int i = 0; i < MIX_VOICES; i++) vc[i].active = 0;
    memset(tones,0,sizeof tones);
    memset(sfx_hold, 0, sizeof sfx_hold); stop_gen++; plat_unlock();
}
uint32_t mixer_stop_gen(void) { return stop_gen; }
void mixer_sfx_hold(unsigned s, int d, uint32_t gen)
{
    if (s >= MIX_MAX_SFX) return;
    plat_lock();
    if (gen == stop_gen) { if (d > 0 && sfx_hold[s] < 255) sfx_hold[s]++; else if (d < 0 && sfx_hold[s]) sfx_hold[s]--; }
    plat_unlock();
}
unsigned mixer_sfx_playing(unsigned s)
{
    unsigned n = 0;
    plat_lock();
    for (int i = 0; i < MIX_VOICES; i++) n += vc[i].active && vc[i].sfxno == s;
    plat_unlock();
    return n;
}
void mixer_set_voice_vol(unsigned v, uint8_t vol) { if (v < MIX_VOICES) { plat_lock(); vc[v].gain = v2g(vol); plat_unlock(); } }
void mixer_set_master(uint8_t v) { master_v = v; master_gain = v2g(v); }
void mixer_set_sfx_vol(uint8_t v) { sfx_v = v; sfx_gain = v2g(v); }
uint8_t mixer_sfx_vol(void) { return sfx_v; }
void mixer_set_bus_pan(unsigned bus, uint8_t p)
{
    if (!bus) { for (unsigned b = 1; b <= MIX_BUS_SFX; b++) bus_bal[b] = p; }
    else if (bus <= MIX_BUS_SFX) bus_bal[bus] = p;
}
uint8_t mixer_bus_pan(unsigned bus) { return bus >= 1 && bus <= MIX_BUS_SFX ? bus_bal[bus] : 128; }
unsigned mixer_sfx_busy(int s, unsigned *loops)
{
    unsigned once = 0, lp = 0;
    plat_lock();
    for (int i = 0; i < MIX_VOICES; i++)
        if (vc[i].active && (s < 0 || vc[i].sfxno == (unsigned)s)) { if (vc[i].loop) lp++; else once++; }
    if (s < 0) { for (unsigned i=0;i<TONE_VOICES;i++) once += tones[i].count!=0;
        for (unsigned k = 0; k < MIX_MAX_SFX; k++) once += sfx_hold[k]; }
    else if (s < MIX_MAX_SFX) once += sfx_hold[s];
    plat_unlock();
    if (loops) *loops = lp;
    return once;
}
void mixer_set_music_vol(uint8_t v) { music_v = v; music_gain = v2g(v); }
uint8_t mixer_master(void) { return master_v; }
uint8_t mixer_music_vol(void) { return music_v; }
uint32_t mixer_clips(void) { return clips; }

uint16_t mixer_active_mask(void)
{
    uint16_t m = 0;
    for (int i = 0; i < MIX_VOICES && i < 16; i++) if (vc[i].active) m |= (uint16_t)(1u << i);
    return m;
}

/* final stage of one output: master gain, per-speaker gain, limiter -> s16 */
static void finish(unsigned o, int16_t *out, uint32_t n, int32_t g, int nv)
{
    mout_t *m = &outs[o];
    int32_t *acc = oacc[o];
    unsigned nc = m->nch;
    float cg[MIX_MAXCH]; int unity = 1;
    for (unsigned c = 0; c < nc; c++) cg[c] = 1.0f;
    for (int r = 0; r < MIX_MAXCH; r++) if (m->ch[r] >= 0 && m->sgain[r] != 256) { cg[m->ch[r]] = (float)m->sgain[r] / 256.0f; unity = 0; }
    if (o == 0 && mono_out && nc == 2) for (uint32_t k = 0; k < n; k++) { int32_t mm = (acc[2 * k] + acc[2 * k + 1]) / 2; acc[2 * k] = acc[2 * k + 1] = mm; }
    if (lim_on) {
        float hr_t = nv > 2 ? sqrtf(2.0f / (float)nv) : 1.0f;   /* gentle 1/sqrt(N) above 2 voices */
        float gm = (float)g * (1.0f / 256.0f), lg = m->lim_g, hg = m->hr_g, mn = lim_min_g;
        const float att = lim_att, rel = lim_rel, hc = hr_coef;
        float x[MIX_MAXCH];
        for (uint32_t k = 0; k < n; k++) {
            hg += (hr_t - hg) * hc;
            float pg = gm * hg, pk = 0.0f;
            for (unsigned c = 0; c < nc; c++) {
                x[c] = (float)acc[nc * k + c] * pg;
                if (!unity) x[c] *= cg[c];
                pk = fmaxf(pk, fabsf(x[c]));
            }
            float tg = pk > LIM_THR ? LIM_THR / pk : 1.0f;
            lg += (tg - lg) * (tg < lg ? att : rel);
            if (lg < mn) mn = lg;
            for (unsigned c = 0; c < nc; c++) {
                int32_t a = (int32_t)lrintf(softclip(x[c] * lg));
                if (a > 32767) { a = 32767; clips++; } else if (a < -32768) { a = -32768; clips++; }
                out[nc * k + c] = (int16_t)a;
            }
        }
        m->lim_g = lg; m->hr_g = hg; lim_min_g = mn;
        return;
    }
    for (uint32_t k = 0; k < n * nc; k++) {
        int32_t s = (acc[k] * g) >> 8;
        if (!unity) s = (int32_t)lrintf((float)s * cg[k % nc]);
        if (s > 32767) { s = 32767; clips++; } else if (s < -32768) { s = -32768; clips++; }
        out[k] = (int16_t)s;
    }
}

/* add a stereo bus block to output o (L -> front left speaker, R -> front right) */
static void add_bus(unsigned o, const int32_t *src, uint32_t n)
{
    mout_t *m = &outs[o]; int32_t *acc = oacc[o]; unsigned nc = m->nch;
    int fl = m->ch[SPK_FL], fr = m->ch[SPK_FR];
    if (nc == 2 && fl == 0 && fr == 1) { for (uint32_t k = 0; k < n * 2; k++) acc[k] += src[k]; return; }
    for (uint32_t k = 0; k < n; k++) {
        if (fl >= 0 && fl == fr) { acc[nc * k + fl] += (src[2 * k] + src[2 * k + 1]) / 2; continue; }
        if (fl >= 0) acc[nc * k + fl] += src[2 * k];
        if (fr >= 0) acc[nc * k + fr] += src[2 * k + 1];
    }
}

/* Approximate the normal-speed NTSC ROM loop at A964. Four calls cost
 * 23 cycles each plus INCA/BNE delays and a 7-cycle duration check.
 * Use a zero-mean 0,+,0,- DAC cycle and carry fractional sample times. */
static void render_tones(unsigned n, unsigned mask, int32_t sg, int32_t sbl, int32_t sbr)
{
    for (unsigned i=0;i<TONE_VOICES;i++) {
        tone_voice *v=&tones[i];
        unsigned k=0;
        while (k<n && v->count) {
            tone t=v->notes[v->head];
            if (!v->left) {
                unsigned cycles=99+20*(256-t.pitch);
                v->step=(uint32_t)(4294967296.0*894886.25/(cycles*(double)mix_rate)+0.5);
                v->phase=0;
                uint64_t ticks=(uint64_t)t.duration*mix_rate+v->remainder;
                v->left=(uint32_t)(ticks/15);
                v->remainder=ticks%15;
            }
            unsigned m=v->left<n-k ? v->left : n-k;
            int32_t l,r;
            bal_gains(t.pan,&l,&r);
            int32_t amp=(int32_t)v2g(t.volume)*sg/8;
            l=(int32_t)((int64_t)amp*l*sbl>>16);
            r=(int32_t)((int64_t)amp*r*sbr>>16);
            for (unsigned j=0;j<m;j++,k++) {
                unsigned quarter=v->phase>>30;
                int sign=quarter==1 ? 1 : quarter==3 ? -1 : 0;
                vtmp[2*k]=sign*l;
                vtmp[2*k+1]=sign*r;
                v->phase+=v->step;
            }
            v->left-=m;
            if (!v->left) { v->head=(v->head+1)%TONE_QUEUE; v->count--; }
        }
        if (k) for (unsigned o=0;o<MIX_OUTS;o++)
            if (mask & (1u<<o)) add_bus(o,vtmp,k);
    }
}

/* 1.4: add a stereo bus block through a placement matrix (gains from bus L, R per channel) */
static void add_mat(unsigned o, const int32_t *src, uint32_t n, float g[MIX_MAXCH][2])
{
    int32_t *acc = oacc[o]; unsigned nc = outs[o].nch;
    for (unsigned c = 0; c < nc; c++) {
        float a = g[c][0], b = g[c][1];
        if (a == 0.0f && b == 0.0f) continue;
        if (a == 1.0f && b == 0.0f) { for (uint32_t k = 0; k < n; k++) acc[nc * k + c] += src[2 * k]; continue; }
        if (a == 0.0f && b == 1.0f) { for (uint32_t k = 0; k < n; k++) acc[nc * k + c] += src[2 * k + 1]; continue; }
        if (a == b) { for (uint32_t k = 0; k < n; k++) acc[nc * k + c] += (int32_t)lrintf((float)(src[2 * k] + src[2 * k + 1]) * a); continue; }
        for (uint32_t k = 0; k < n; k++) acc[nc * k + c] += (int32_t)lrintf((float)src[2 * k] * a + (float)src[2 * k + 1] * b);
    }
}
static void bus_add(unsigned bus, unsigned o, const int32_t *src, uint32_t n)
{
    if (bpx[bus][o]) add_mat(o, src, n, bpg[bus][o]); else add_bus(o, src, n);
}

static void render_block(int16_t *out, uint32_t n)
{
    plat_lock();
    uint8_t present[MIX_OUTS]; uint16_t route[6], pmask = 0;
    for (unsigned o = 0; o < MIX_OUTS; o++) {
        present[o] = outs[o].nch != 0;
        if (present[o]) { memset(oacc[o], 0, n * outs[o].nch * sizeof(int32_t)); pmask |= (uint16_t)(1u << o); }
    }
    for (int b = 0; b <= BUSR_LIVE; b++)                 /* effective set: present outputs only */
        route[b] = (uint16_t)(((bus_mask[b] & MIX_RM_OUTS) | (bus_mask[b] & MIX_RM_ALLWIRED ? allout_mask & MIX_RM_OUTS : 0)) & pmask);
    for (int b = 1; b <= BUSR_LIVE; b++)                 /* 1.4 placement: gains for the outputs of a placed bus */
        for (unsigned o = 0; o < MIX_OUTS; o++) {
            bpx[b][o] = 0;
            if (!bus_pmode[b] || !(route[b] & (1u << o))) continue;
            float f[MIX_MAXCH][2];
            mixer_bus_gains(bus_pmode[b], bus_ppos[b], o, bpg[b][o]); mixer_bus_gains(MIX_BP_FRONT, 0, o, f);
            bpx[b][o] = memcmp(f, bpg[b][o], sizeof f) != 0;
        }
    int32_t *acc = oacc[0];
    const int32_t sg = sfx_gain; const uint8_t sb = bus_bal[MIX_BUS_SFX];
    int32_t sbl = 256, sbr = 256; bal_gains(sb, &sbl, &sbr);
    for (int i = 0; i < MIX_VOICES; i++) {
        voice_t *p = &vc[i];
        if (!p->active) continue;
        int32_t g = p->gain;
        /* 1.4 SFX bus volume (VOL 6,v) and balance in 16.16: with both at unity this is gain * 256, and
         * (s * gain * 256) >> 16 == (s * gain) >> 8, so the default mix stays bit for bit */
        const int64_t gl = (int64_t)g * sg * sbl >> 8, gr = (int64_t)g * sg * sbr >> 8;
        if (p->outmask == 1 && p->mode == VM_PAN && p->ppos == 0x80 && outs[0].nch == 2 && outs[0].ch[SPK_FL] == 0) {
            for (uint32_t k = 0; k < n; k++) {       /* the 1.2 path, bit for bit */
                if (p->pos >= p->frames) {
                    if (p->loop) p->pos = 0; else { p->active = 0; if (p->notify) ev_post(EV_VOICE_END, (uint8_t)i, p->sfxno, 0); break; }
                }
                const int16_t *s = p->data + 2 * p->pos++;
                acc[2 * k]     += (int32_t)((s[0] * gl) >> 16);
                acc[2 * k + 1] += (int32_t)((s[1] * gr) >> 16);
            }
            continue;
        }
        uint32_t kk = 0;
        for (; kk < n; kk++) {
            if (p->pos >= p->frames) {
                if (p->loop) p->pos = 0; else { p->active = 0; if (p->notify) ev_post(EV_VOICE_END, (uint8_t)i, p->sfxno, 0); break; }
            }
            const int16_t *s = p->data + 2 * p->pos++;
            vtmp[2 * kk] = (int32_t)((s[0] * gl) >> 16); vtmp[2 * kk + 1] = (int32_t)((s[1] * gr) >> 16);
        }
        for (unsigned o = 0; o < MIX_OUTS; o++) {
            if (!present[o] || !(p->outmask & (1u << o))) continue;
            float gg[MIX_MAXCH][2]; unsigned nc = outs[o].nch; int32_t *oa = oacc[o];
            mixer_voice_gains(p->mode, p->ppos, o, gg);
            for (unsigned c = 0; c < nc; c++) {
                float a = gg[c][0], b = gg[c][1];
                if (a == 0.0f && b == 0.0f) continue;
                if (a == 1.0f && b == 0.0f) { for (uint32_t k = 0; k < kk; k++) oa[nc * k + c] += vtmp[2 * k]; continue; }
                if (a == 0.0f && b == 1.0f) { for (uint32_t k = 0; k < kk; k++) oa[nc * k + c] += vtmp[2 * k + 1]; continue; }
                for (uint32_t k = 0; k < kk; k++) oa[nc * k + c] += (int32_t)lrintf((float)vtmp[2 * k] * a + (float)vtmp[2 * k + 1] * b);
            }
        }
    }
    render_tones(n,default_mask & pmask,sg,sbl,sbr);
    int nv = 0;
    for (int i = 0; i < MIX_VOICES; i++) nv += vc[i].active;
    plat_unlock();
    unsigned mnch = 2; uint8_t mpos[MUS_MAXCH];
    uint32_t m = music_read_mc(mbuf, n, &mnch, mpos), mm = 0;
    if (mnch > 2) { mm = m; m = 0; }        /* 1.4 multichannel music: its own speakers, below */
    int32_t mg = music_gain, g = master_gain;
    plat_lock();
    float dc = duck_cur, dt = duck_tgt, ds = duck_step;
    plat_unlock();
    /* each source renders once into its own buffer; buses are then added to their output */
    int nb = 0; int32_t *bb[2 * MAX_AUX]; uint16_t bo[2 * MAX_AUX]; uint8_t bbus[2 * MAX_AUX];
    for (int i = 0; i < n_aux_d; i++) if (aux_d[i]) {
        memset(busbuf[nb], 0, n * 2 * sizeof(int32_t)); aux_d[i](busbuf[nb], n);
        const unsigned bu = aux_d_bus[i] <= BUSR_LIVE ? aux_d_bus[i] : 0;
        if (bu) bal_apply(busbuf[nb], n, bus_bal[bu]);                        /* 1.4 balance */
        bb[nb] = busbuf[nb]; bo[nb] = route[bu]; bbus[nb] = (uint8_t)bu; nb++;
    }
    for (uint32_t k = 0; k < m * 2; k++) aux_acc[k] = (mbuf[k] * mg) >> 8;   /* stream bus */
    for (uint32_t k = m * 2; k < n * 2; k++) aux_acc[k] = 0;
    bal_apply(aux_acc, m, bus_bal[BUSR_STREAM]);                             /* 1.4 balance (stereo music) */
    unsigned so = route[BUSR_STREAM];       /* masks of present outputs */
    if (dc == 1.0f && dt == 1.0f) {         /* not ducked: integer adds, same sums as 1.2 */
        for (unsigned o = 0; o < MIX_OUTS; o++) if (so & (1u << o)) bus_add(BUSR_STREAM, o, aux_acc, n);
        for (int j = 0; j < nb; j++) for (unsigned o = 0; o < MIX_OUTS; o++) if (bo[j] & (1u << o)) bus_add(bbus[j], o, bb[j], n);
    } else {
        float d = dc;
        for (uint32_t k = 0; k < n; k++) {
            if (ds != 0.0f) { d += ds; if ((ds < 0.0f && d <= dt) || (ds > 0.0f && d >= dt)) { d = dt; ds = 0.0f; } }
            darr[k] = d;
        }
        for (unsigned o = 0; o < MIX_OUTS; o++) {
            const unsigned ob = 1u << o;
            static int32_t sum[MIX_MAX_BLOCK * 2];
            /* buses on the plain front pair are summed and added once (as 1.3); placed buses one by one */
            const int ss = (so & ob) && !bpx[BUSR_STREAM][o], sp = (so & ob) && bpx[BUSR_STREAM][o];
            int any = ss; for (int j = 0; j < nb; j++) any |= (bo[j] & ob) && !bpx[bbus[j]][o];
            if (any) {                           /* (route masks only hold present outputs) */
                for (uint32_t k = 0; k < n * 2; k++) {
                    int32_t v = ss ? aux_acc[k] : 0;
                    for (int j = 0; j < nb; j++) if ((bo[j] & ob) && !bpx[bbus[j]][o]) v += bb[j][k];
                    sum[k] = (int32_t)lrintf((float)v * darr[k >> 1]);
                }
                add_bus(o, sum, n);
            }
            for (int j = -1; j < nb; j++) {
                const int32_t *src = j < 0 ? aux_acc : bb[j]; unsigned bu = j < 0 ? (unsigned)BUSR_STREAM : bbus[j];
                if (j < 0 ? !sp : !((bo[j] & ob) && bpx[bu][o])) continue;
                for (uint32_t k = 0; k < n * 2; k++) sum[k] = (int32_t)lrintf((float)src[k] * darr[k >> 1]);
                add_mat(o, sum, n, bpg[bu][o]);
            }
        }
        plat_lock();
        if (duck_tgt == dt) { duck_cur = d; duck_step = ds; }   /* else a new duck arrived meanwhile */
        plat_unlock();
    }
    if (mm) {                               /* 3-8 channel music: each channel on its speaker (placement does not apply) */
        const int ducked = !(dc == 1.0f && dt == 1.0f); const float gm = (float)mg / 256.0f;
        for (unsigned o = 0; o < MIX_OUTS; o++) {
            if (!(so & (1u << o))) continue;
            float mat[MIX_MAXCH][MIX_MAXCH]; const unsigned nc = outs[o].nch; int32_t *oa = oacc[o];
            chmap_matrix(mpos, mnch, outs[o].ch, nc, mat);
            for (unsigned c = 0; c < nc; c++) {
                int any = 0; for (unsigned s = 0; s < mnch; s++) { mat[c][s] *= gm; any |= mat[c][s] != 0.0f; }
                if (!any) continue;
                for (uint32_t k = 0; k < mm; k++) {
                    const int16_t *x = mbuf + (size_t)mnch * k; float a = 0.0f;
                    for (unsigned s = 0; s < mnch; s++) a += mat[c][s] * (float)x[s];
                    oa[nc * k + c] += (int32_t)lrintf(ducked ? a * darr[k] : a);
                }
            }
        }
    }
    for (int i = 0; i < n_aux_n; i++) if (aux_n[i]) {     /* live chips: not ducked */
        unsigned bu = aux_n_bus[i] <= BUSR_LIVE ? aux_n_bus[i] : 0, om = route[bu];
        const uint8_t bal = bu ? bus_bal[bu] : 128;
        if (om == 1 && outs[0].nch == 2 && !bpx[bu][0] && bal == 128) { aux_n[i](oacc[0], n); continue; }   /* output 0 only: render in place */
        memset(busbuf[nb], 0, n * 2 * sizeof(int32_t)); aux_n[i](busbuf[nb], n);
        bal_apply(busbuf[nb], n, bal);
        for (unsigned o = 0; o < MIX_OUTS; o++) if (om & (1u << o)) bus_add(bu, o, busbuf[nb], n);
    }
    finish(0, out, n, g, nv);
    for (unsigned o = 1; o < MIX_OUTS; o++) {
        if (!present[o]) continue;
        finish(o, obuf, n, g, nv);
        if (sink) sink(o, obuf, n, outs[o].nch);
    }
}

void mixer_render(int16_t *out, uint32_t frames)
{
    while (frames) {
        uint32_t n = frames > MIX_MAX_BLOCK ? MIX_MAX_BLOCK : frames;
        render_block(out, n);
        out += 2 * n; frames -= n;
    }
}
