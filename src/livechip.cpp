/* livechip.cpp - live chip register mode, see livechip.h */
#include "livechip.h"
extern "C" {
#include "plat.h"
}
#include <atomic>
#include <mutex>
#include <thread>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include "soundchip.h"
#include "vendor/residfp/SID.h"
#include "vendor/resid/sid.h"

static uint32_t g_rate = 44100;
static int g_lsid_engine = 1;   /* 1 reSID, 0 reSIDfp */

/* calibrated so one full-volume square/tone on a channel peaks ~ -14 dBFS */
static const float type_gain[LC_TYPES] = { 0, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
static const char *type_name[LC_TYPES] = { "none", "SN76489", "SN76494", "SegaPSG", "AY-3-8910", "YM2149",
                                           "SID6581", "SID8580", "OPL2", "OPL3", "OPLL" };
static const uint32_t def_clock[LC_TYPES] = { 0, 3579545, 447443, 3579545, 1789773, 2000000, 985248, 985248,
                                              3579545, 14318180, 3579545 };

struct Slot {
    int type = LC_NONE; uint32_t clock = 0;
    std::unique_ptr<avb::Voice> synth;
    /* live SID: classic reSID (default, ~4x cheaper on a Pi 3) or reSIDfp (lc_set_sid_engine(0)) */
    struct LSid {
        virtual ~LSid() {}
        virtual void write(unsigned r, unsigned v) = 0;
        virtual void reset() = 0;
        virtual int clock(unsigned cyc, short *buf) = 0;     /* returns samples (<= 4096) */
    };
    struct LSidFp : LSid {
        reSIDfp::SID s;
        LSidFp(bool m6581, double clk, double rate) { s.setChipModel(m6581 ? reSIDfp::MOS6581 : reSIDfp::MOS8580);
            s.setSamplingParameters(clk, reSIDfp::DECIMATE, rate); s.reset(); }
        void write(unsigned r, unsigned v) override { s.write((int)r, (unsigned char)v); }
        void reset() override { s.reset(); }
        int clock(unsigned cyc, short *buf) override { return s.clock(cyc, buf); }
    };
    struct LSidR : LSid {
        reSID::SID s;
        LSidR(bool m6581, double clk, double rate) { s.set_chip_model(m6581 ? reSID::MOS6581 : reSID::MOS8580);
            s.enable_filter(true); s.set_sampling_parameters(clk, reSID::SAMPLE_INTERPOLATE, rate);   /* SAMPLE_FAST is silent on the 8580 in this reSID */ s.reset(); }
        void write(unsigned r, unsigned v) override { s.write((reSID::reg8)r, (reSID::reg8)v); }
        void reset() override { s.reset(); }
        int clock(unsigned cyc, short *buf) override { reSID::cycle_count dt = (reSID::cycle_count)cyc; return s.clock(dt, buf, 4096); }
    };
    LSid *sid = nullptr; double sid_cyc_per_smp = 0, sid_frac = 0;
    short sidbuf[4096]; int sid_have = 0;
    float gl = 1.0f, gr = 1.0f;

};
static Slot slots[LC_SLOTS];
static std::mutex slot_mx;           /* attach/detach vs render */
static std::atomic<int> bus_g{256};
static uint8_t bus_v = 255;

/* write queue: command thread -> audio thread (SPSC) */
struct W { uint64_t t; uint8_t slot, port, reg, val, kind; };   /* kind 0 reg, 1 data, 2 reset */
#define WQ 16384u
static W wq[WQ];
static std::atomic<uint32_t> wq_w{0}, wq_r{0};
static std::atomic<uint32_t> n_writes{0}, n_over{0};
/* sample clock shared with the command thread */
static std::atomic<uint64_t> clk_frames{0};
static std::atomic<int64_t> clk_ns{0};
static uint32_t latency_ms = 30;
static uint32_t tick_chz = 0; static uint64_t tick_base = 0, tick_n = 0; static uint64_t cur_stamp = 0; static bool tick_init = false;

static int64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec; }
static uint64_t arrival_frame(void)
{
    uint64_t f = clk_frames.load(); int64_t ns = now_ns() - clk_ns.load();
    if (ns < 0) ns = 0;
    if (ns > 200000000LL) ns = 200000000LL;
    return f + (uint64_t)((double)ns * g_rate / 1e9) + (uint64_t)latency_ms * g_rate / 1000;
}
static uint64_t stamp(void)
{
    if (!tick_chz) return arrival_frame();
    return cur_stamp;
}

static void free_slot(Slot &s)
{
    s.synth.reset();
    delete s.sid; s.sid=nullptr; s.type=LC_NONE; s.sid_have=0;
}

extern "C" {
/* reSID builds big static filter tables in its first constructor (slow on a Pi 3).
 * Build them once in a background thread at init, never under slot_mx. */
static std::once_flag resid_once;
static void resid_prewarm(void) { std::call_once(resid_once, [] { reSID::SID tmp; (void)tmp; }); }
void lc_init(uint32_t rate)
{
    g_rate = rate ? rate : 44100; clk_ns = now_ns();
    std::thread(resid_prewarm).detach();
}
void lc_shutdown(void) { std::lock_guard<std::mutex> g(slot_mx); for (auto &s : slots) free_slot(s); }

int lc_attach(unsigned i, unsigned type, uint32_t clock)
{
    if (i >= LC_SLOTS || type >= LC_TYPES) return -1;
    if ((type == LC_SID6581 || type == LC_SID8580) && g_lsid_engine) resid_prewarm();
    std::lock_guard<std::mutex> g(slot_mx);
    Slot &s = slots[i];
    free_slot(s);
    if (type == LC_NONE) return 0;
    if (!clock) clock = def_clock[type];
    bool ok=false;
    if(type!=LC_SID6581 && type!=LC_SID8580){
        using avb::Chip;
        static const Chip chips[]={Chip::SN,Chip::SN,Chip::SN94,Chip::Sega,Chip::AY,
            Chip::YM2149,Chip::SN,Chip::SN,Chip::OPL2,Chip::OPL3,Chip::OPLL};
        try {s.synth=avb::voice(chips[type],clock,g_rate);ok=bool(s.synth);}
        catch(...) {ok=false;}
    } else {
        try {
            if (g_lsid_engine) s.sid = new Slot::LSidR(type == LC_SID6581, (double)clock, (double)g_rate);
            else s.sid = new Slot::LSidFp(type == LC_SID6581, (double)clock, (double)g_rate);
            s.sid_cyc_per_smp = (double)clock / g_rate; s.sid_frac = 0; s.sid_have = 0;
            ok = true;
        } catch (...) { ok = false; }
    }
    if (!ok) { free_slot(s); plat_log("livechip %u: %s failed", i, type_name[type]); return -1; }
    s.type = (int)type; s.clock = clock;
    plat_log("livechip %u: %s @ %u Hz", i, type_name[type], clock);
    return 0;
}
int lc_type(unsigned i) { return i < LC_SLOTS ? slots[i].type : 0; }
uint32_t lc_clock(unsigned i) { return i < LC_SLOTS ? slots[i].clock : 0; }

static void enqueue(uint8_t slot, uint8_t kind, uint8_t port, uint8_t reg, uint8_t val)
{
    uint32_t w = wq_w.load(), r = wq_r.load();
    if (w - r >= WQ) { n_over++; return; }
    wq[w % WQ] = { stamp(), slot, port, reg, val, kind };
    wq_w.store(w + 1); n_writes++;
}
void lc_reset(unsigned i) { if (i < LC_SLOTS) enqueue((uint8_t)i, 2, 0, 0, 0); }
void lc_write(unsigned i, unsigned port, uint8_t reg, uint8_t val) { if (i < LC_SLOTS) enqueue((uint8_t)i, 0, (uint8_t)port, reg, val); }
void lc_write_data(unsigned i, uint8_t val) { if (i < LC_SLOTS) enqueue((uint8_t)i, 1, 0, 0, val); }
void lc_set_vol(unsigned i, uint8_t vol, uint8_t pan)
{
    if (i >= LC_SLOTS) return;
    float v = (float)(vol + (vol >> 7)) / 256.0f;
    float l = pan <= 128 ? 1.0f : (float)(255 - pan) / 127.0f, r = pan >= 128 ? 1.0f : (float)pan / 128.0f;
    slots[i].gl = v * l; slots[i].gr = v * r;
}
void lc_set_bus_vol(uint8_t v) { bus_v = v; bus_g = v + (v >> 7); }
uint8_t lc_bus_vol(void) { return bus_v; }
void lc_set_latency(uint32_t ms) { latency_ms = ms > 500 ? 500 : ms; }
void lc_set_tick_rate(uint32_t chz) { tick_chz = chz; tick_init = false; }
void lc_tick(void)
{
    if (!tick_chz) return;
    uint64_t a = arrival_frame();
    double spt = (double)g_rate * 100.0 / tick_chz;
    tick_n++;
    uint64_t t = tick_base + (uint64_t)(tick_n * spt);
    /* (re)synchronise when the CoCo stalls or drifts by more than 3 ticks */
    if (!tick_init || (double)a > t + 3 * spt || (double)a + 3 * spt < t) { tick_base = a; tick_n = 0; t = a; tick_init = true; }
    cur_stamp = t;
}
uint32_t lc_writes(void) { return n_writes.load(); }
uint32_t lc_overflows(void) { return n_over.load(); }

static void apply(const W &w)
{
    Slot &s = slots[w.slot];
    if (s.type == LC_NONE) return;
    if (w.kind == 2) {
        if (s.synth) s.synth->reset();
        if (s.sid) s.sid->reset();
        return;
    }
    if (s.sid) { if (w.kind == 0) s.sid->write(w.reg & 0x1F, w.val); return; }
    if (w.kind==1 && s.type>LC_SEGAPSG) return;
    s.synth->write((s.type==LC_OPL3 || s.type==LC_SEGAPSG) && w.port, w.reg,w.val);
}

static void render_slot(Slot &s, int32_t *acc, uint32_t n, float bg)
{
    if (s.type == LC_NONE) return;
    float gl = s.gl * bg * type_gain[s.type], gr = s.gr * bg * type_gain[s.type];
    if (s.sid) {
        uint32_t done = 0;
        while (done < n) {
            if (s.sid_have == 0) {
                uint32_t want = n - done; if (want > 1024) want = 1024;
                double c = want * s.sid_cyc_per_smp + s.sid_frac;
                unsigned cyc = (unsigned)c; s.sid_frac = c - cyc;
                s.sid_have = s.sid->clock(cyc, s.sidbuf);
                if (s.sid_have <= 0) { s.sid_have = 0; break; }
                s.sid_have = s.sid_have > 4096 ? 4096 : s.sid_have;
                memmove(s.sidbuf + 4096 - s.sid_have, s.sidbuf, (size_t)s.sid_have * 2);
            }
            int k = (int)(n - done) < s.sid_have ? (int)(n - done) : s.sid_have;
            short *src = s.sidbuf + 4096 - s.sid_have;
            for (int i = 0; i < k; i++) { acc[2 * (done + i)] += (int32_t)(src[i] * gl); acc[2 * (done + i) + 1] += (int32_t)(src[i] * gr); }
            s.sid_have -= k; done += (uint32_t)k;
        }
        return;
    }
    for(uint32_t i=0;i<n;i++){
        auto v=s.synth->sample();
        acc[2*i]+=int32_t(v.l*gl); acc[2*i+1]+=int32_t(v.r*gr);
    }
}

void lc_render_add(int32_t *acc, uint32_t n)
{
    uint64_t f0 = clk_frames.load();
    clk_ns = now_ns();                 /* render clock reference for arrival stamps */
    std::unique_lock<std::mutex> g(slot_mx, std::try_to_lock);
    if (g.owns_lock()) {
        bool any = false;
        for (auto &s : slots) if (s.type) any = true;
        float bg = (float)bus_g.load() / 256.0f;
        uint32_t pos = 0;
        while (pos < n) {
            /* apply all writes due at or before f0+pos, then render up to the next due write */
            uint32_t r = wq_r.load(), w = wq_w.load();
            while (r != w && wq[r % WQ].t <= f0 + pos) { apply(wq[r % WQ]); r++; }
            wq_r.store(r);
            uint32_t end = n;
            if (r != w) { uint64_t t = wq[r % WQ].t; if (t < f0 + n) end = (uint32_t)(t - f0); }
            if (end <= pos) end = pos + 1;
            if (any) for (auto &s : slots) render_slot(s, acc + 2 * pos, end - pos, bg);
            pos = end;
        }
    } else {
        /* attach in progress: drop due writes later; keep the clock running */
    }
    clk_frames.store(f0 + n);
}
} /* extern "C" */
void lc_set_sid_engine(int e) { g_lsid_engine = e; }
