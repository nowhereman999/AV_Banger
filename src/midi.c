/* midi.c - libfluidsynth GM synth embedded in the mixer + MIDI stream parser. */
#include "midi.h"
#include "play.h"
#include "plat.h"
#include "song.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

void midi_in_reset(midi_in_t *m) { memset(m, 0, sizeof *m); }

#ifdef NO_MIDI
int midi_play(const uint8_t *d,unsigned n) { (void)d; (void)n; return 3; }
int midi_init(const char *s, uint32_t r, int p) { (void)s; (void)r; (void)p; return -1; }
void midi_shutdown(void) {}
int midi_enabled(void) { return 0; }
int midi_ready(void) { return 0; }
static void deliver(const uint8_t *b, unsigned n) { (void)b; (void)n; }
static void deliver_sysex(const uint8_t *b, unsigned n) { (void)b; (void)n; }
void midi_panic(void) {}
void midi_gm_reset(void) {}
void midi_set_vol(uint8_t v) { (void)v; }
void midi_set_profile(int legacy) { (void)legacy; }
void midi_bank_probe_quiet(const char *b) { (void)b; }
int midi_profile_legacy(void) { return 0; }
unsigned midi_output_rate(void) { return 0; }
uint8_t midi_vol(void) { return 0; }
void midi_render_add(int32_t *a, uint32_t n) { (void)a; (void)n; }
void midi_live_render_add(int32_t *a, uint32_t n) { (void)a; (void)n; }
void midi_song_render_add(int32_t *a, uint32_t n) { (void)a; (void)n; }
uint32_t midi_events(void) { return 0; }
unsigned midi_active_voices(void) { return 0; }
uint16_t midi_peak(void) { return 0; }
unsigned midi_live_voices(void) { return 0; }
uint32_t midi_ring_drops(void) { return 0; }
uint32_t midi_engine_swaps(void) { return 0; }
int midi_spare_ready(void) { return 0; }
int midi_bank_park(unsigned ms) { (void)ms; return 0; }
void midi_bank_resume(const char *b) { (void)b; }
#else
#include "vlc_song_engine.h"
#include <fluidsynth.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

/* v0.5: two live profiles.
 *  calibrated (default): live CoCo MIDI renders through the SAME calibrated
 *    engine/profile as songs (vlc_song_engine.c: 44.1 kHz, gain .81, linear
 *    interpolation, 256 voices, GS bank select, VLC reverb/chorus, 88-frame peak
 *    guard, no EQ) with the song bank. It is still a separate bus/instance, so 5E
 *    panic never touches a playing song. Events are queued lock-free by the
 *    control thread and applied by the audio thread at the start of the next
 *    render call with VLC's boundary ordering (controllers/programs first, then
 *    note on/off). FluidSynth is never called from two threads.
 *  legacy (-l legacy): the pre-v0.5 thread-safe live synth/tone settings and -F
 *    font, without the v0.4.2 +4 dB 150 Hz shelf and live peak limiter. */
static int               legacy;
static atomic_int        ready;
static atomic_uint       nev;
static atomic_uint       peak;
static volatile float    vgain = 1.0f;
static uint8_t           vol_v = 255;
static char              sfpath[512];
static uint32_t          out_rate;
static int               enabled;
#define MB 1024
static float fl[MB], fr[MB];

void midi_set_profile(int l) { legacy = !!l; }
int midi_profile_legacy(void) { return legacy; }
unsigned midi_output_rate(void) { return enabled ? out_rate : 0; }

/* ---------------- calibrated live engine ---------------- */
#define RING 4096u                       /* power of two; > 1 s of 38400-baud MIDI */
enum { MSG_CHANNEL = 0, MSG_PANIC = 1, MSG_RESET = 2 };
static uint32_t            ring[RING];
static atomic_uint         ring_w, ring_r, ring_drops;
static pthread_mutex_t     post_mx = PTHREAD_MUTEX_INITIALIZER;   /* producers only */
static atomic_int          panic_overflow;
static vlc_live_engine_t  *live;                                  /* audio thread owns */
static _Atomic(vlc_live_engine_t *) published, spare, garbage;
static atomic_uint         live_voices, swaps;
static atomic_int          worker_quit;
static pthread_t           worker_id;
static int                 worker_running;

static int post(uint32_t m)
{
    pthread_mutex_lock(&post_mx);
    unsigned w = atomic_load_explicit(&ring_w, memory_order_relaxed);
    int ok = w - atomic_load_explicit(&ring_r, memory_order_acquire) < RING;
    if (ok) { ring[w & (RING - 1)] = m; atomic_store_explicit(&ring_w, w + 1, memory_order_release); }
    else atomic_fetch_add(&ring_drops, 1);
    pthread_mutex_unlock(&post_mx);
    return ok;
}

static vlc_live_engine_t *build(void)
{
    char err[256];
    vlc_live_engine_t *e = vlc_live_engine_new(sfpath, out_rate, RING, err, sizeof err);
    if (!e) plat_log("midi: calibrated live engine: %s (%s)", err, sfpath);
    return e;
}
/* Bank switch (sfbank.c): park = delete every live engine so the old bank can be freed, resume = build
 * on the new bank. park_req: 1 asked, 2 parked, 3 failed (the audio thread did not answer).
 * audio_park: the worker sets 1, the audio thread retires its engine and answers 2. */
static atomic_int          park_req, audio_park, parked, resume_req;
static _Atomic(vlc_live_engine_t *) retired;

static int park_now(void)                 /* worker */
{
    int had = atomic_load(&ready);
    atomic_store(&ready, 0);                                  /* deliver() drops new events */
    atomic_store(&audio_park, 1);
    uint32_t t0 = plat_ms();
    while (atomic_load(&audio_park) != 2) {
        if (plat_ms() - t0 > 1500 || atomic_load(&worker_quit)) {
            /* the audio thread is not rendering: keep the engine where it is */
            int one = 1; atomic_compare_exchange_strong(&audio_park, &one, 0);
            if (atomic_load(&audio_park) == 2) break;        /* it answered just now */
            atomic_store(&ready, had);
            plat_log("midi: bank switch: the audio thread did not answer; live engine kept");
            return -1;
        }
        struct timespec t = { 0, 2000000 }; nanosleep(&t, NULL);
    }
    atomic_store(&audio_park, 0);
    vlc_live_engine_delete(atomic_exchange(&retired, NULL));
    vlc_live_engine_delete(atomic_exchange(&garbage, NULL));
    vlc_live_engine_delete(atomic_exchange(&spare, NULL));
    atomic_store(&parked, 1);
    return 0;
}

/* Worker: initial bank load, then keeps one pristine spare engine so a GM/GS
 * reset (or FF) swaps in an exactly-fresh renderer, identical to a song start.
 * All allocation/file I/O/destruction happen here, never in the audio thread. */
static void *live_worker(void *a)
{
    (void)a;
    uint32_t t0 = plat_ms();
    int have = 0, failed = 0;
    while (!atomic_load(&worker_quit)) {
        if (atomic_load(&park_req) == 1) { int r = park_now(); if (!r) have = 0; atomic_store(&park_req, r ? 3 : 2); }
        if (atomic_exchange(&resume_req, 0)) { atomic_store(&parked, 0); have = failed = 0; t0 = plat_ms(); }
        if (!atomic_load(&parked) && !have && !failed) {
            vlc_live_engine_t *e = build();
            if (!e) failed = 1;
            else {
                atomic_store(&published, e);          /* audio thread adopts it */
                plat_log("midi: calibrated live engine (song profile) bank %s loaded in %u ms", sfpath, (unsigned)(plat_ms() - t0));
                atomic_store(&ready, 1); have = 1;
            }
        }
        vlc_live_engine_t *g = atomic_exchange(&garbage, NULL);
        if (g) vlc_live_engine_delete(g);
        if (have && !failed && !atomic_load(&parked) && !atomic_load(&spare)) {
            vlc_live_engine_t *s = build(); if (!s) failed = 1; else atomic_store(&spare, s);
        }
        struct timespec t = { 0, 20000000 }; nanosleep(&t, NULL);
    }
    return NULL;
}
int midi_bank_park(unsigned ms)
{
    if (!enabled || legacy || !worker_running) return 0;
    atomic_store(&park_req, 1);
    play_reset();
    uint32_t t0 = plat_ms();
    for (;;) {
        int r = atomic_load(&park_req);
        if (r == 2) return 0;
        if (r == 3 || plat_ms() - t0 > ms) return -1;
        struct timespec t = { 0, 5000000 }; nanosleep(&t, NULL);
    }
}
void midi_bank_resume(const char *bank)
{
    if (!enabled || legacy || !worker_running) return;
    if (atomic_load(&park_req) != 2) return;                  /* not parked: nothing to do */
    snprintf(sfpath, sizeof sfpath, "%s", bank);              /* the worker is parked: it does not read sfpath now */
    atomic_store(&park_req, 0);
    atomic_store(&resume_req, 1);
}

static void cal_drain(void)    /* audio thread */
{
    unsigned r = atomic_load_explicit(&ring_r, memory_order_relaxed);
    unsigned w = atomic_load_explicit(&ring_w, memory_order_acquire);
    for (; r != w; r++) {
        uint32_t m = ring[r & (RING - 1)];
        switch (m >> 24) {
        case MSG_CHANNEL: vlc_live_engine_event(live, (uint8_t)m, (uint8_t)(m >> 8), (uint8_t)(m >> 16)); break;
        case MSG_PANIC: vlc_live_engine_panic(live); break;
        case MSG_RESET: {
            vlc_live_engine_t *s = atomic_load(&garbage) ? NULL : atomic_exchange(&spare, NULL);
            if (s) { atomic_store(&garbage, live); live = s; atomic_store(&published, s); atomic_fetch_add(&swaps, 1); }
            else vlc_live_engine_reset(live);   /* spare still building: in-place reset */
            break;
        }
        }
    }
    atomic_store_explicit(&ring_r, r, memory_order_release);
    if (atomic_exchange(&panic_overflow, 0)) vlc_live_engine_panic(live);
}

static float song_equal_gain(float bus)
{
    /* Same float expression as song.c at song volume 255, so equal floats give equal ints. */
    unsigned v = 255; return bus * (float)v / 255.f * 32767.f;
}

int midi_play(const uint8_t *d,unsigned n)
{
    return enabled ? play_submit(d,n) : 3;
}

static void play_cal(unsigned status,unsigned a,unsigned b)
{
    vlc_live_engine_event(live,status,a,b);
}

static void cal_render_add(int32_t *acc, uint32_t n)
{
    if (atomic_load(&audio_park) == 1) {                          /* bank switch: hand the engine back */
        vlc_live_engine_t *p = live ? live : atomic_load(&published);
        atomic_store(&retired, p); live = NULL; atomic_store(&published, NULL);
        atomic_store_explicit(&ring_r, atomic_load_explicit(&ring_w, memory_order_acquire), memory_order_release);
        atomic_store(&live_voices, 0);
        atomic_store(&audio_park, 2);
        return;
    }
    if (!live && !(live = atomic_load(&published))) return;
    cal_drain();
    float g = song_equal_gain(vgain), pk = 0.0f;
    while (n) {
        uint32_t k = n > MB / 2 ? MB / 2 : n;
        k = play_step(k,out_rate,play_cal);
        size_t got = vlc_live_engine_read(live, fl, k);   /* fl holds interleaved stereo */
        for (size_t i = 0; i < got; i++) {
            float l = fl[2 * i] * g, r = fl[2 * i + 1] * g;
            float a = fmaxf(fabsf(l), fabsf(r)); if (a > pk) pk = a;
            acc[2 * i] += (int32_t)lrintf(l); acc[2 * i + 1] += (int32_t)lrintf(r);
        }
        if (got < k) break;
        acc += 2 * k; n -= k;
    }
    atomic_store(&live_voices, vlc_live_engine_voices(live));
    unsigned p = pk > 65535.0f ? 65535u : (unsigned)pk, o = atomic_load(&peak);
    while (p > o && !atomic_compare_exchange_weak(&peak, &o, p)) {}
}

/* ---------------- legacy live synth (fallback) ---------------- */
static fluid_settings_t *fs;
static fluid_synth_t    *syn;

static void *legacy_load_thread(void *a)
{
    (void)a;
    uint32_t t0 = plat_ms();
    /* Load into a private helper synth, then move the font over, so the main synth's
     * API lock is not held while the font is read. The helper stays allocated (small). */
    fluid_settings_t *ls = new_fluid_settings();
    fluid_settings_setint(ls, "synth.polyphony", 16);
    fluid_settings_setint(ls, "synth.reverb.active", 0); fluid_settings_setint(ls, "synth.chorus.active", 0);
    fluid_synth_t *ld = new_fluid_synth(ls);
    int lid = ld ? fluid_synth_sfload(ld, sfpath, 0) : FLUID_FAILED;
    if (lid == FLUID_FAILED) { plat_log("midi: cannot load soundfont %s", sfpath); return NULL; }
    fluid_sfont_t *sf = fluid_synth_get_sfont_by_id(ld, lid);
    fluid_synth_remove_sfont(ld, sf);
    fluid_synth_add_sfont(syn, sf);
    plat_log("midi: legacy live soundfont %s loaded in %u ms", sfpath, (unsigned)(plat_ms() - t0));
    atomic_store(&ready, 1);
    return NULL;
}

static int legacy_init(uint32_t rate, int poly)
{
    fs = new_fluid_settings();
    fluid_settings_setnum(fs, "synth.sample-rate", (double)rate);
    fluid_settings_setint(fs, "synth.polyphony", poly);
    fluid_settings_setnum(fs, "synth.gain", 0.6);
    fluid_settings_setint(fs, "synth.reverb.active", 1);
    fluid_settings_setint(fs, "synth.chorus.active", 1);
    fluid_settings_setnum(fs, "synth.reverb.room-size", 0.7);
    fluid_settings_setnum(fs, "synth.reverb.width", 0.8);
    fluid_settings_setnum(fs, "synth.reverb.level", 0.8);
    fluid_settings_setnum(fs, "synth.chorus.level", 0.5);
    fluid_settings_setint(fs, "synth.threadsafe-api", 1);
    fluid_settings_setint(fs, "synth.midi-channels", 16);
    fluid_settings_setstr(fs, "synth.midi-bank-select", "gm");
    syn = new_fluid_synth(fs);
    if (!syn) { plat_log("midi: new_fluid_synth failed"); delete_fluid_settings(fs); fs = NULL; return -1; }
    fluid_synth_set_interp_method(syn, -1, FLUID_INTERP_LINEAR);
    pthread_t t;
    pthread_create(&t, NULL, legacy_load_thread, NULL); pthread_detach(t);
    plat_log("midi: LEGACY live profile, fluidsynth %s, polyphony %d, loading %s", fluid_version_str(), poly, sfpath);
    return 0;
}

static void deliver(const uint8_t *b,unsigned n);
static void play_legacy(unsigned status,unsigned a,unsigned b)
{
    const uint8_t msg[]={status,a,b};
    deliver(msg,3);
}

static void legacy_render_add(int32_t *acc, uint32_t n)
{
    float pk = 0.0f;
    while (n) {
        uint32_t k = n > MB ? MB : n;
        if (atomic_load(&ready)) k=play_step(k,out_rate,play_legacy);
        memset(fl, 0, k * sizeof fl[0]); memset(fr, 0, k * sizeof fr[0]);
        fluid_synth_write_float(syn, (int)k, fl, 0, 1, fr, 0, 1);
        float g = vgain * 32767.0f;
        for (uint32_t i = 0; i < k; i++) {
            float l = fl[i] * g, r = fr[i] * g;
            float a = fmaxf(fabsf(l), fabsf(r)); if (a > pk) pk = a;
            acc[2 * i] += (int32_t)lrintf(l); acc[2 * i + 1] += (int32_t)lrintf(r);
        }
        acc += 2 * k; n -= k;
    }
    unsigned p = pk > 65535.0f ? 65535u : (unsigned)pk, o = atomic_load(&peak);
    while (p > o && !atomic_compare_exchange_weak(&peak, &o, p)) {}
}

static void legacy_gm_reset(void)
{
    for (int c = 0; c < 16; c++) {
        fluid_synth_all_sounds_off(syn, c); fluid_synth_cc(syn, c, 121, 0);
        fluid_synth_set_channel_type(syn, c, c == 9 ? CHANNEL_TYPE_DRUM : CHANNEL_TYPE_MELODIC);
        fluid_synth_bank_select(syn, c, c == 9 ? 128 : 0); fluid_synth_program_change(syn, c, 0);
        fluid_synth_cc(syn, c, 7, 100); fluid_synth_cc(syn, c, 10, 64); fluid_synth_cc(syn, c, 11, 127);
        fluid_synth_cc(syn, c, 91, 40); fluid_synth_cc(syn, c, 93, 0);
    }
}

/* ---------------- FluidSynth log filter (DLS bank probing) ---------------- */
static atomic_int quiet_dls_bank;      /* 1: a *.dls bank is in use: its SF2-loader probe message is expected */
static atomic_int quiet_logged;

static int has_dls_suffix(const char *p)
{
    size_t n = p ? strlen(p) : 0;
    return n >= 4 && (p[n - 4] == '.') && (p[n - 3] | 0x20) == 'd' && (p[n - 2] | 0x20) == 'l' && (p[n - 1] | 0x20) == 's';
}

static void fluid_log_filter(int level, const char *msg, void *data)
{
    (void)data;
    if (level == FLUID_ERR && atomic_load(&quiet_dls_bank) && msg && strcmp(msg, "Not a SoundFont file") == 0) {
        if (!atomic_exchange(&quiet_logged, 1))
            plat_log("midi: the song bank is a DLS file; FluidSynth's SF2 loader skips it and its DLS loader reads it (expected)");
        return;
    }
    const char *lv = level == FLUID_PANIC ? "panic" : level == FLUID_ERR ? "error" : level == FLUID_WARN ? "warning" : "info";
    fprintf(stderr, "fluidsynth: %s: %s\n", lv, msg ? msg : "");
}

void midi_bank_probe_quiet(const char *bank)
{
    if (has_dls_suffix(bank)) atomic_store(&quiet_dls_bank, 1);
    fluid_set_log_function(FLUID_PANIC, fluid_log_filter, NULL);
    fluid_set_log_function(FLUID_ERR, fluid_log_filter, NULL);
    fluid_set_log_function(FLUID_WARN, fluid_log_filter, NULL);
}

/* ---------------- common API ---------------- */
int midi_init(const char *bank, uint32_t rate, int poly)
{
    fluid_set_log_function(FLUID_DBG, NULL, NULL);
    fluid_set_log_function(FLUID_INFO, NULL, NULL);
    snprintf(sfpath, sizeof sfpath, "%s", bank);
    out_rate = rate;
    play_reset();
    if (legacy) { if (legacy_init(rate, poly)) return -1; enabled = 1; return 0; }
    atomic_store(&worker_quit, 0);
    if (pthread_create(&worker_id, NULL, live_worker, NULL)) { plat_log("midi: worker creation failed"); return -1; }
    worker_running = 1; enabled = 1;
    plat_log("midi: CALIBRATED live profile (same engine as songs), fluidsynth %s, %u Hz out, loading %s",
             fluid_version_str(), (unsigned)rate, bank);
    return 0;
}
void midi_shutdown(void)    /* call after the audio thread has stopped */
{
    atomic_store(&ready, 0);
    if (worker_running) {
        atomic_store(&worker_quit, 1); pthread_join(worker_id, NULL); worker_running = 0;
        vlc_live_engine_delete(atomic_exchange(&garbage, NULL));
        vlc_live_engine_delete(atomic_exchange(&retired, NULL));
        vlc_live_engine_delete(atomic_exchange(&spare, NULL));
        vlc_live_engine_delete(atomic_exchange(&published, NULL)); live = NULL;
    }
    /* legacy synth: process exit frees it */
}
int midi_enabled(void) { return enabled; }
int midi_ready(void) { return atomic_load(&ready); }

static void deliver(const uint8_t *b, unsigned n)
{
    if (!enabled || !atomic_load(&ready)) return;
    int ch = b[0] & 15, d1 = n > 1 ? b[1] : 0, d2 = n > 2 ? b[2] : 0;
    if ((b[0] & 0xF0) < 0x80 || (b[0] & 0xF0) > 0xE0) return;
    if (!legacy) {
        if (post((uint32_t)b[0] | (uint32_t)d1 << 8 | (uint32_t)d2 << 16)) atomic_fetch_add(&nev, 1);
        return;
    }
    switch (b[0] & 0xF0) {
    case 0x80: fluid_synth_noteoff(syn, ch, d1); break;
    case 0x90: if (d2) fluid_synth_noteon(syn, ch, d1, d2); else fluid_synth_noteoff(syn, ch, d1); break;
    case 0xA0: fluid_synth_key_pressure(syn, ch, d1, d2); break;
    case 0xB0: fluid_synth_cc(syn, ch, d1, d2); break;
    case 0xC0: fluid_synth_program_change(syn, ch, d1); break;
    case 0xD0: fluid_synth_channel_pressure(syn, ch, d1); break;
    case 0xE0: fluid_synth_pitch_bend(syn, ch, d1 | d2 << 7); break;
    }
    atomic_fetch_add(&nev, 1);
}

static void deliver_sysex(const uint8_t *b, unsigned n)   /* b excludes F0/F7 */
{
    if (!enabled || !atomic_load(&ready)) return;
    /* GM System On (7E xx 09 01), GM2 On (7E xx 09 03), GS reset (41 xx 42 12 40 00 7F 00 xx) */
    int reset = (n >= 4 && b[0] == 0x7E && b[2] == 0x09 && (b[3] == 1 || b[3] == 3)) ||
                (n >= 8 && b[0] == 0x41 && b[2] == 0x42 && b[3] == 0x12 && b[4] == 0x40 && b[5] == 0 && b[6] == 0x7F);
    if (reset) midi_gm_reset();
    else if (legacy) fluid_synth_sysex(syn, (const char *)b, (int)n, NULL, NULL, NULL, 0);
    /* calibrated: other SysEx is dropped, exactly as the VLC song schedule drops it */
    atomic_fetch_add(&nev, 1);
}

void midi_panic(void)
{
    if (!enabled) return;
    play_reset();
    if (!legacy) { if (!post((uint32_t)MSG_PANIC << 24)) atomic_store(&panic_overflow, 1); return; }
    if (!syn) return;
    for (int c = 0; c < 16; c++) { fluid_synth_all_sounds_off(syn, c); fluid_synth_cc(syn, c, 121, 0); }
}
/* Reset of the live bus only (songs are separate engines). Calibrated: swap in
 * a pristine engine identical to a fresh song renderer (in-place reset if the
 * spare is still being prepared). */
void midi_gm_reset(void)
{
    if (!enabled) return;
    play_reset();
    if (!legacy) { if (!post((uint32_t)MSG_RESET << 24)) atomic_store(&panic_overflow, 1); return; }
    if (syn) legacy_gm_reset();
}
void midi_set_vol(uint8_t v) { vol_v = v; vgain = (float)v / 255.0f; }
uint8_t midi_vol(void) { return vol_v; }
uint32_t midi_events(void) { return atomic_load(&nev); }
unsigned midi_live_voices(void)
{
    if (legacy) return syn ? (unsigned)fluid_synth_get_active_voice_count(syn) : 0;
    return atomic_load(&live_voices);
}
unsigned midi_active_voices(void) { return midi_live_voices() + song_active_voices(); }
uint16_t midi_peak(void) { unsigned l = atomic_exchange(&peak, 0), song = song_peak(); return (uint16_t)(l > song ? l : song); }
uint32_t midi_ring_drops(void) { return atomic_load(&ring_drops); }
uint32_t midi_engine_swaps(void) { return atomic_load(&swaps); }
int midi_spare_ready(void) { return atomic_load(&spare) != NULL && atomic_load(&garbage) == NULL; }

void midi_render_add(int32_t *acc, uint32_t n)
{
    if (!enabled) return;
    if (legacy) { if (syn) legacy_render_add(acc, n); }
    else cal_render_add(acc, n);
    /* Songs: separate calibrated bus, same MIDI bus volume; unchanged sample/master mixer. */
    song_render_add(acc, n, vgain);
}
/* v1.3: the same two buses separately, so each can be routed to its own output */
void midi_live_render_add(int32_t *acc, uint32_t n)
{
    if (!enabled) return;
    if (legacy) { if (syn) legacy_render_add(acc, n); }
    else cal_render_add(acc, n);
}
void midi_song_render_add(int32_t *acc, uint32_t n) { if (enabled) song_render_add(acc, n, vgain); }
#endif

/* ---- parser: running status, realtime bytes pass through, sysex buffered ---- */
static uint8_t data_len(uint8_t st)
{
    switch (st & 0xF0) { case 0xC0: case 0xD0: return 1; default: return 2; }
}
void midi_in_byte(midi_in_t *m, uint8_t b)
{
    if (b >= 0xF8) { if (b == 0xFF) { midi_gm_reset(); midi_in_reset(m); } return; }  /* realtime; FF = system reset */
    if (b == 0xF0) { m->in_sysex = 1; m->sxn = 0; m->status = 0; return; }
    if (b == 0xF7) { if (m->in_sysex) deliver_sysex(m->sx, m->sxn); m->in_sysex = 0; return; }
    if (b >= 0xF1) { m->in_sysex = 0; m->status = 0; return; }       /* system common: ignored, cancels running status */
    if (b & 0x80) { m->in_sysex = 0; m->status = b; m->need = data_len(b); m->have = 0; return; }
    if (m->in_sysex) { if (m->sxn < sizeof m->sx) m->sx[m->sxn++] = b; return; }
    if (!m->status) return;                                          /* stray data byte */
    m->d[m->have++] = b;
    if (m->have >= m->need) {
        uint8_t msg[3] = { m->status, m->d[0], m->d[1] };
        deliver(msg, 1 + m->need);
        m->have = 0;                                                 /* keep running status */
    }
}
