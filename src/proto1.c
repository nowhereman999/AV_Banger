#include "mirror3_wire.h"
/* proto1.c - AV_Banger protocol 1.2 (1.0 superset) parser/dispatcher (see proto1.h) */
#include "proto1.h"
#include "vproto.h"
#include "video_link.h"
#include "mixer.h"
#include "music.h"
#include "song.h"
#include "midi.h"
#include "chipmus.h"
#include "livechip.h"
#include "events.h"
#include "plat.h"
#include "store.h"
#include "say.h"
#include "joy.h"
#include "remote.h"
#include "pair.h"
#include "hidin.h"
#include "sfxlib.h"
#include "printer.h"
#include "pic.h"
#include "medialist.h"
#include "sfbank.h"
#include "avbmode.h"
#include <string.h>
#include <time.h>

#define TIMEOUT_MS 200
enum { T_SYNC, T_LEN, T_CMD, T_DATA, T_SUM, T_ARGS, T_BODY, T_MMODE };
static uint32_t p_rate = 44100;
static unsigned caps_extra;
void proto1_set_caps_extra(unsigned c) { caps_extra = c; }
int proto1_at_boundary(const proto1_t *p, uint32_t now)
{
    return p->st == T_SYNC || (p->st != T_MMODE && now - p->last_ms > TIMEOUT_MS);
}

void proto1_reset(proto1_t *p) { p->st = T_SYNC; p->vleft = 0; }
void proto1_set_rate(uint32_t r) { p_rate = r ? r : 44100; }

unsigned proto1_build(uint8_t *o, uint8_t cmd, const uint8_t *d, uint8_t len)
{
    unsigned n = 0; uint8_t s = 0;
    o[n++] = P1_SYNC; o[n++] = len; s += len; o[n++] = cmd; s += cmd;
    for (unsigned i = 0; i < len; i++) { o[n++] = d[i]; s += d[i]; }
    o[n++] = (uint8_t)(0x100 - s);
    return n;
}

void proto1_init(proto1_t *p, proto1_reply_fn fn, void *ctx)
{
    memset(p, 0, sizeof *p);
    p->st = T_SYNC; p->reply = fn; p->ctx = ctx; p->svol = 255; p->fp_wait = -2;
    midi_in_reset(&p->mi);
}

static void reply(proto1_t *p, uint8_t cmd, const uint8_t *d, uint8_t len)
{
    uint8_t b[260];
    unsigned n = proto1_build(b, cmd, d, len);
    if (p->reply) p->reply(p->ctx, b, n);
}

/* ---- user-stop bookkeeping so a deliberate stop is not reported as "end" ---- */
enum { BUS_SONG = 0, BUS_STREAM = 1 };
static volatile uint32_t ustop[2];
void proto1_note_user_stop(int bus) { if (bus >= 0 && bus < 2) ustop[bus] = plat_ms() | 1; }
int proto1_take_user_stop(int bus)
{
    if (bus < 0 || bus >= 2 || !ustop[bus]) return 0;
    uint32_t t = ustop[bus]; ustop[bus] = 0;
    return plat_ms() - t < 3000;
}
static struct { uint8_t used; uint32_t ms; } scue[8];
int proto1_song_cue(uint8_t id, uint32_t ms) { if (id >= 8) return -1; scue[id].ms = ms; scue[id].used = 1; return 0; }

void proto1_monitor_tick(void)
{
    static int ls = SONG_STOP, lm = MUS_STOP; static uint64_t lloops; static unsigned lsong, ltrk;
    int s = song_state(), m = music_state();
    if (ls == SONG_PLAY && s == SONG_STOP && !proto1_take_user_stop(BUS_SONG)) ev_post(EV_SONG_END, (uint8_t)lsong, 0, 0);
    if (s == SONG_PLAY) {
        uint64_t l = song_loop_count();
        if (l > lloops && ls == SONG_PLAY) ev_post(EV_SONG_LOOP, (uint8_t)song_num(), (uint8_t)l, 0);
        lloops = l;
        uint32_t ms = (uint32_t)(song_rendered_frames() * 1000 / p_rate);
        for (int i = 0; i < 8; i++) if (scue[i].used && ms >= scue[i].ms) { scue[i].used = 0; ev_post(EV_CUE, (uint8_t)i, 2, 0); }
    } else if (s != SONG_PAUSE) lloops = 0;
    if (lm == MUS_PLAY && m == MUS_STOP && !proto1_take_user_stop(BUS_STREAM)) ev_post(EV_STREAM_END, (uint8_t)ltrk, (uint8_t)(ltrk >> 8), 0);
    ls = s; lm = m; lsong = song_num(); ltrk = music_track();
}

/* number of fixed argument bytes after a short opcode; variable-length
 * opcodes (28, 31, 32, 33) return their header size */
static uint8_t short_need(uint8_t op)
{
    if (op >= 0x40 && op <= 0x4f) return vproto_header(op);
    switch (op) {
    case 0x01: case 0x03: case 0x05: case 0x06: return 1;
    case 0x04: case 0x07: case 0x08: case 0x09: return 2;
    case 0x02: return 4;
    case 0x10: return 2; case 0x11: return 3; case 0x12: return 1; case 0x15: return 4; case 0x16: case 0x17: return 1;
    case 0x18: return 2; case 0x19: return 1; case 0x1C: return 3; case 0x1D: return 1;
    case 0x20: return 2;
    case 0x24: return 3;                                                               /* 1.4 multi-route */
    case 0x26: return 5; case 0x27: return 8;                                          /* 1.4 seek / play at */
    case 0x25: return 3;                                                               /* 1.4 bus placement */
    case 0x28: return 1;
    case 0x30: return 2; case 0x31: case 0x32: case 0x33: return 2; case 0x34: return 3; case 0x35: return 1;
    case 0x37: return 2; case 0x38: case 0x39: return 1;
    case 0x0D: return 2; case 0x0E: return 4; case 0x0F: return 3;                      /* 1.3 */
    case 0x3A: case 0x3B: return 2; case 0x3C: case 0x3D: return 4; case 0x3E: return 3; case 0x3F: return 2;
    default: return 0;
    }
}

static void stop_everything(void)
{
    mixer_stop_all();
    proto1_note_user_stop(BUS_STREAM); music_stop();
    midi_panic();
    proto1_note_user_stop(BUS_SONG); song_stop(0);
    chipmus_stop(0);
    for (unsigned i = 0; i < LC_SLOTS; i++) if (lc_type(i)) lc_reset(i);
    mixer_duck(255, 0);
}

static void bus_vol(uint8_t bus, uint8_t v)
{
    switch (bus) {
    case 0: mixer_set_master(v); break;
    case 1: mixer_set_music_vol(v); break;
    case 2: song_set_vol(v); break;
    case 3: midi_set_vol(v); break;
    case 4: chipmus_set_vol(v); break;
    case 5: lc_set_bus_vol(v); break;
    case MIX_BUS_SFX: mixer_set_sfx_vol(v); break;                      /* 1.4 (CAPS2 0800) every sfx voice */
    default: break;
    }
}

/* returns number of variable body bytes that follow (0 = done) */
static uint16_t exec_short(proto1_t *p, uint8_t op, const uint8_t *a)
{
    p->shorts++;
    if (op >= 0x40 && op <= 0x4f) {
        unsigned header = vproto_header(op);
        unsigned body = vproto_body(op, header ? a[0] : 0);
        if (!body) avbv_send(p->last_ms, op, a, header);
        else {
            p->video_used = header;
            memcpy(p->video, a, header);
        }
        return body;
    }
    switch (op) {
    case 0x01: mixer_play_sfx(-1, a[0], p->svol, 0); break;
    case 0x02: mixer_play_sfx_n(a[0], a[1], a[2], a[3] & 1, (a[3] >> 1) & 1, (a[3] >> 2) & 1); break;
    case 0x03: if (a[0] == 0xFF) mixer_stop_all(); else mixer_stop_voice(a[0]); break;
    case 0x04: mixer_set_voice_vol(a[0], a[1]); break;
    case 0x05: mixer_set_auto_pool(a[0]); break;
    case 0x06: p->svol = a[0]; break;
    case 0x07: mixer_play_sfx(-1, a[0], a[1], 0); break;
    case 0x08: bus_vol(a[0], a[1]); break;
    case 0x09: mixer_duck(a[0], a[1]); break;
    case 0x0A:
        stop_everything();
        { const uint8_t mstop[] = { 2, 0xA8, 1 }; avbv_send(p->last_ms, 0x41, mstop, sizeof mstop); }
        p->stopall++;
        break;
    case 0x0B: song_pause(); music_pause(); chipmus_pause(); break;
    case 0x0C: song_resume(); music_resume(); chipmus_resume(); break;
    case 0x10: if (a[0]) chipmus_play(a[0], 0, a[1] & 1); break;
    case 0x11: if (a[0]) chipmus_play(a[0], a[1], a[2] & 1); break;
    case 0x12: chipmus_stop(a[0]); break;
    case 0x13: chipmus_pause(); break;
    case 0x14: chipmus_resume(); break;
    case 0x15: if (a[0]) chipmus_switch(a[0], a[1], a[2] & 1, a[3]); break;
    case 0x16: chipmus_subtune(a[0]); break;
    case 0x17: chipmus_set_tempo(a[0]); break;
    case 0x18: proto1_note_user_stop(BUS_SONG); song_play(a[0], a[1] & 1); break;
    case 0x19: proto1_note_user_stop(BUS_SONG); song_stop(a[0]); break;
    case 0x1A: song_pause(); break;
    case 0x1B: song_resume(); break;
    case 0x1C: proto1_note_user_stop(BUS_SONG); song_switch(a[0], a[1] & 1, a[2]); break;
    case 0x1D: song_set_tempo(a[0]); break;
    case 0x20: proto1_note_user_stop(BUS_STREAM); if (a[0]) music_play(a[0], a[1] & 1); break;
    case 0x26: {                                                                        /* 1.4 seek */
        uint32_t v = (uint32_t)a[2] << 16 | (uint32_t)a[3] << 8 | a[4]; int md = a[1] ? 1 : 0;
        if (a[0] == 1) { if (music_seek(v, md)) plat_log("seek: bus 1 (stream): nothing playing"); }
        else if (a[0] == 2) { if (song_seek(v, md)) plat_log("seek: bus 2 (songs): no song playing"); }
        else plat_log("seek: bus %u has no seek (1 = stream music, 2 = songs)", a[0]);
        break;
    }
    case 0x27: {                                                                        /* 1.4 play at a position */
        unsigned n = (unsigned)a[1] << 8 | a[2]; uint32_t v = (uint32_t)a[5] << 16 | (uint32_t)a[6] << 8 | a[7]; int md = a[4] ? 1 : 0;
        if (!n) break;
        if (a[0] == 1) { proto1_note_user_stop(BUS_STREAM); music_play_at(n, a[3] & 1, v, md); }
        else if (a[0] == 2 && n <= 255) { proto1_note_user_stop(BUS_SONG); song_play_at(n, a[3] & 1, v, md); }
        else plat_log("play at: bus %u track %u not supported (1 = stream music, 2 = songs 1-255)", a[0], n);
        break;
    }
    case 0x21: proto1_note_user_stop(BUS_STREAM); music_stop(); break;
    case 0x22: music_pause(); break;
    case 0x23: music_resume(); break;
    case 0x28: return a[0];
    case 0x29: midi_panic(); break;
    case 0x30: lc_attach(a[0], a[1], 0); break;
    case 0x31: case 0x33: p->vslot = a[0]; p->vport = op == 0x33; p->vhalf = 0; return (uint16_t)(a[1] * 2);
    case 0x32: p->vslot = a[0]; return a[1];
    case 0x34: lc_set_vol(a[0], a[1], a[2]); break;
    case 0x35: lc_reset(a[0]); break;
    case 0x36: lc_tick(); break;
    case 0x37: lc_write(p->sel, 0, a[0], a[1]); break;
    case 0x38: p->sel = a[0] < LC_SLOTS ? a[0] : 0; break;
    case 0x39: lc_write_data(p->sel, a[0]); break;
    case 0x0D: mixer_set_voice_pos(a[0], VM_PAN, a[1]); break;                       /* 1.3 outputs */
    case 0x0E: mixer_play_at(a[0], a[1], VM_PAN, a[2], a[3]); break;
    case 0x0F: mixer_set_out_gain(a[0], a[1], a[2]); break;
    case 0x3A: mixer_set_voice_out(a[0], a[1]); break;
    case 0x3B: mixer_route_bus(a[0], a[1]); break;
    case 0x24: mixer_route_bus_mask(a[0], (unsigned)a[1] << 8 | a[2]); break;          /* 1.4 multi-route */
    case 0x25: mixer_place_bus(a[0], a[1], a[2]); break;                                /* 1.4 bus placement */
    case 0x3C: if (a[2] < MIX_MAXCH) mixer_play_at(a[0], a[1], VM_SPK, a[2], a[3]); break;
    case 0x3D: mixer_play_at(a[0], a[1], VM_ROOM, a[2], a[3]); break;
    case 0x3E: mixer_set_spk_gain(a[0], a[1], a[2]); break;
    case 0x3F: mixer_set_voice_pos(a[0], VM_ROOM, a[1]); break;
    default: p->shorts--; break;      /* 00 NOP, reserved */
    }
    return 0;
}

static void body_byte(proto1_t *p, uint8_t b)
{
    switch (p->op) {
    case 0x28: midi_in_byte(&p->mi, b); break;
    case 0x31: case 0x33:
        if (!p->vhalf) { p->vreg = b; p->vhalf = 1; }
        else { lc_write(p->vslot, p->vport, p->vreg, b); p->vhalf = 0; }
        break;
    case 0x32: lc_write_data(p->vslot, b); break;
    }
}

static void put24(uint8_t *r, uint32_t v) { r[0] = (uint8_t)(v >> 16); r[1] = (uint8_t)(v >> 8); r[2] = (uint8_t)v; }

/* Capture a tunneled line's last query without writing asynchronous serial bytes.
 * WAIT is polled by the client, never while holding the audio command mutex. */
static void fp_capture(void *ctx, const uint8_t *b, unsigned n)
{
    proto1_t *p = ctx;
    if (n == 8 && (b[2] == F1_SFXWAIT || b[2] == F1_SFXLIB)) {
        p->fp_wait = b[5] ? -1 : b[6];
    } else if (n >= 4 && b[1] <= sizeof p->fp_data && n == (unsigned)b[1] + 4) {
        p->fp_cmd = b[2]; p->fp_n = b[1];
        memset(p->fp_data, 0, sizeof p->fp_data);
        memcpy(p->fp_data, b + 3, p->fp_n);
    }
}
static int (*power_fn)(int reboot);
void proto1_power_hook(int (*fn)(int reboot)) { power_fn = fn; }

static void fp_result(proto1_t *p)
{
    if (p->fp_wait != -2) {
        if (!mixer_sfx_busy(p->fp_wait, NULL)) { p->fp_wait = -2; p->fp_status = 0; }
        else if (p->last_ms - p->fp_wait_start >= 10000) { p->fp_wait = -2; p->fp_status = 6; }
    }
    uint8_t r[36] = {p->fp_status, p->fp_seq, p->fp_cmd, p->fp_n};
    memcpy(r + 4, p->fp_data, p->fp_n);
    reply(p, F1_FASTPRINT, r, sizeof r);
}
static void fp_error(proto1_t *p, uint8_t seq, uint8_t status)
{
    uint8_t r[36] = {status, seq}; reply(p, F1_FASTPRINT, r, sizeof r);
}
static void fastprint(proto1_t *p, const uint8_t *d, unsigned n)
{
    if ((n == 5 && d[0] == 5) || (n == 1 && d[0] == 7)) {
        if (p->link_legacy) p->link_legacy(p->ctx,d,n);
        else { const uint8_t r=3; reply(p,F1_FASTPRINT,&r,1); }
        return;
    }
    if (n == 1 && d[0] == 4) {
        uint8_t status = p->link_exit ? p->link_exit(p->ctx) : 3;
        reply(p, F1_FASTPRINT, &status, 1); return;
    }
    if (n == 1 && d[0] == 3) {
        /* Diagnostic only: exact successful LINKRATE ACK, without changing
         * baud or session state. Caller inspects the raw reply (opcode 2C).
         */
        const uint8_t r[] = {0, 1, 0xc2, 0, 0x51};
        reply(p, 0x2c, r, sizeof r); return;
    }
    if (n == 1 && d[0] == 0) { /* protocol version 1, maximum complete line length */
        uint8_t r[] = {0, 0, 1, FP_LINE_MAX};
        /* Explicit session open; a new helper may start its sequence at zero. */
        p->fp_valid = 0; p->fp_wait = -2;
        reply(p, F1_FASTPRINT, r, sizeof r); return;
    }
    if (n == 2 && d[0] == 2) {
        if (!p->fp_valid || d[1] != p->fp_seq) fp_error(p, d[1], 5);
        else fp_result(p);
        return;
    }
    if (n < 2 || d[0] != 1 || n > FP_LINE_MAX + 2) {
        fp_error(p, n > 1 ? d[1] : 0, 2); return;
    }
    if (p->fp_valid && d[1] == p->fp_seq) {
        if (n - 2 != p->fp_len || memcmp(d + 2, p->fp_line, p->fp_len)) fp_error(p, d[1], 5);
        else fp_result(p);
        return;
    }
    if (p->fp_wait != -2) { fp_error(p, d[1], 4); return; }
    p->fp_valid = 1; p->fp_seq = d[1]; p->fp_len = n - 2;
    memcpy(p->fp_line, d + 2, p->fp_len);
    p->fp_status = p->fp_cmd = p->fp_n = 0;
    memset(p->fp_data, 0, sizeof p->fp_data);
    char line[FP_LINE_MAX + 1];
    for (unsigned i = 0; i < p->fp_len; i++) {
        if (d[i + 2] < 32 || d[i + 2] > 126) { p->fp_status = 2; fp_result(p); return; }
        line[i] = (char)d[i + 2];
    }
    line[p->fp_len] = 0;
    uint8_t out[AVBM_OUT_MAX]; unsigned count = 0, flags = 0;
    avbtext_parse(line, out, sizeof out, &count, &flags);
    /* Reject the entire line before side effects, including a valid prefix.
     * Stream modes require an explicit return to the legacy printer path. */
    if (flags & AVBT_BAD) p->fp_status = 2;
    else if (flags & (AVBT_MODEM | AVBT_PRINTER | AVBT_PRN_DBG_ON | AVBT_PRN_DBG_OFF)) p->fp_status = 3;
    if (p->fp_status) { fp_result(p); return; }
    if (flags & (AVBT_POWEROFF | AVBT_REBOOT)) {
        int reboot = (flags & AVBT_REBOOT) != 0;
        if (!power_fn || !power_fn(reboot)) p->fp_status = 3;
        fp_result(p);
        return;
    }
    /* A PLAY or SOUND line produces exactly one frame. Capture queue and runtime
     * errors here, after duplicate suppression and before acknowledging. */
    if (count>=4 && out[0]==P1_SYNC && (out[2]==F1_PLAY || out[2]==F1_SOUND) && count==out[1]+4u) {
        p->fp_status=(uint8_t)(out[2]==F1_SOUND ? mixer_sound(out+3,out[1]) : midi_play(out+3,out[1]));
        fp_result(p);
        return;
    }
    /* WAIT may end a compound line, but commands after it need a new PRINT.
     * Walk translated command boundaries before executing any prefix. */
    for (unsigned i = 0; i < count;) {
        unsigned start = i, op = out[i++], size;
        if (op == P1_SYNC) {
            if (i + 2 > count || i + out[i] + 3 > count) { p->fp_status = 2; break; }
            size = out[i] + 4;
            int wait = out[i + 1] == F1_SFXWAIT ||
                (out[i + 1] == F1_SFXLIB && out[i] && out[i + 2] == 3);
            i = start + size;
            if (wait && i != count) { p->fp_status = 3; break; }
        } else {
            size = short_need(op);
            if (i + size > count) { p->fp_status = 2; break; }
            /* MIDI 28 has a byte count followed by opaque data. A note
             * number can equal any opcode, including a frame sync. */
            if (op == 0x28) size += out[i];
            else if (op >= 0x40 && op <= 0x4f)
                size += vproto_body(op, size ? out[i] : 0);
            i += size;
            if (i > count) { p->fp_status = 2; break; }
        }
    }
    if (p->fp_status) { fp_result(p); return; }
    proto1_t inner; proto1_init(&inner, fp_capture, p); inner.svol = p->svol;
    for (unsigned i = 0; i < count; i++) proto1_feed(&inner, out[i], p->last_ms);
    p->svol = inner.svol;
    if (flags & AVBT_RESET) {
        const uint8_t reset[] = {0}; avbv_send(p->last_ms, 0x40, reset, sizeof reset);
        const uint8_t mstop[] = {2, 0xA8, 1}; avbv_send(p->last_ms, 0x41, mstop, sizeof mstop);
        pair_on_reset();
    } else if (flags & AVBT_HELLO) {
        const uint8_t fade[] = {5, 0, 0}, tint[] = {11, 0, 0, 0, 0};
        avbv_send(p->last_ms, 0x40, fade, sizeof fade);
        avbv_send(p->last_ms, 0x40, tint, sizeof tint);
    }
    /* BAUD is a legacy hint; it must not change this negotiated connection. */
    if (p->fp_wait != -2) { p->fp_wait_start = p->last_ms; p->fp_status = 1; }
    fp_result(p);
}

static void dispatch(proto1_t *p, uint8_t c, const uint8_t *d, uint8_t n)
{
    uint8_t r[64]; unsigned t;
    if (c & 0x80) {                              /* framed short command */
        uint8_t op = c & 0x7F, need = short_need(op), a[8] = { 0 };
        if (op >= 0x40 && op <= 0x4f) {
            if (n >= need && n == need + vproto_body(op, need ? d[0] : 0))
                avbv_send(p->last_ms, op, d, n);
            return;
        }
        if (n < need) return;
        memcpy(a, d, need);
        p->op = op;
        uint16_t body = exec_short(p, op, a);
        for (unsigned i = need; i < n && body; i++, body--) body_byte(p, d[i]);
        return;
    }
    switch (c) {
    case 0x34: { /* Optional 32x16 mirror, independent of FASTPRINT result cache. */
        uint8_t status=2, a[242], caps[14];
        if ((n==2 && d[0]==0 && d[1]<=1) || (n==34 && d[0]==1 && d[1]<16) ||
            (n>=4 && n<=131 && d[0]==2 && (((unsigned)d[1]<<8)|d[2])+(unsigned)n-3<=512) || mirror3_batch_valid(d,n)) {
            status=0;
            if (d[0]==0 && d[1]==1 &&
                (!avbv_ask(p->last_ms,7,0,0,caps,100) || caps[0]!=0x4d || caps[1]!=0x33)) status=3;
            if (!status && d[0]!=0 && !avbv_alive(p->last_ms)) status=3;
            if (!status) {
                a[0]=(uint8_t)(n+1); a[1]=0x90; memcpy(a+2,d,n);
                if (!avbv_try_send(p->last_ms,0x41,a,n+2)) status=4;
            }
        }
        reply(p,0x34,&status,1); break;
    }

    case F1_CAPS2: case F1_VIDEOINFO: case F1_SPRINFO:
        if (n == (c == F1_SPRINFO)) {
            unsigned count = avbv_query(p->last_ms, c, n ? d[0] : 0, r);
            if (c == F1_CAPS2 && count == 2 && p->link_rate) r[1] |= 0x20;
            if (c == F1_CAPS2 && count == 2) { r[1] |= CAPS2_ROUTEM | CAPS2_PLACE; r[0] |= (CAPS2_SEEK | CAPS2_SPRASK | CAPS2_PATHFX | CAPS2_SOUND | CAPS2_SAVE | CAPS2_XFORM | CAPS2_JOY | (say_available() ? CAPS2_SAY : 0)) >> 8; }
            reply(p, c, r, count);
        }
        break;
    case F1_SPRASK:
        if (n >= 2 && n <= 4) {
            unsigned param = n == 4 ? (unsigned)(d[2] << 8 | d[3]) : n == 3 ? d[2] : 0;
            if (d[0] <= AVBV_ASK_KIND_MAX) avbv_ask(p->last_ms, d[0], d[1], (uint16_t)param, r, P1_ASK_MS);
            else { memset(r, 0, 8); r[0] = 0x80; }
            reply(p, c, r, 8);
        }
        break;
    case F1_GRAB:                                                               /* REV-7 (CAPS2 4000) */
        if (n == 0) { avbv_ask(p->last_ms, AVBV_ASK_GRAB, 0, 0, r, P1_GRAB_MS); reply(p, c, r, 8); }
        break;
    case F1_BUSPAN:                                                           /* 1.4 (CAPS2 0800) */
        if (n == 2) {
            const int changed = d[0] == 0 || (d[0] <= 6 && mixer_bus_pan(d[0]) != d[1]);
            mixer_set_bus_pan(d[0], d[1]);
            /* logged once per change, so the journal shows whether a BP line arrived (pan tests) */
            if (changed && d[0] <= 6) plat_log("BUSPAN: bus %u%s balance %u (%s)", d[0], d[0] ? "" : " = all buses 1-6", d[1],
                                               d[1] < 128 ? "left" : d[1] > 128 ? "right" : "centre");
        }
        break;
    case F1_SFXWAIT:                                                            /* 1.4 (CAPS2 0800) */
        if (n <= 1) {
            unsigned loops = 0, once = mixer_sfx_busy(n ? d[0] : -1, &loops);
            r[0] = (uint8_t)once; r[1] = (uint8_t)loops; r[2] = !n; r[3] = n ? d[0] : 0; reply(p, c, r, 4);
        }
        break;
    case F1_SAVE:                                                               /* 1.4 (CAPS2 1000) */
        if (n >= 2 && n >= 2u + d[1]) {
            unsigned size = 0, fr = 0;
            int st = store_save(d + 2, d[1], d[0], d + 2 + d[1], n - 2u - d[1], &size, &fr);
            if (st) plat_log("SAVE: status %d", st);
            memset(r, 0, 8); r[1] = (uint8_t)st; r[2] = (uint8_t)(size >> 8); r[3] = (uint8_t)size; r[4] = (uint8_t)(fr >> 8); r[5] = (uint8_t)fr;
            reply(p, c, r, 8);
        }
        break;
    case F1_LOAD:
        /* frame 17 is unchanged: 1-byte off/cnt, 1-byte size (255 if the blob is larger; use frame 29 for the true length). */
        if (n >= 3 && n == 3u + d[2] && d[1] <= 253) {
            uint8_t buf[STORE_MAX_BYTES], o[2 + 253]; unsigned size = 0;
            int st = store_load(d + 3, d[2], buf, &size);
            o[0] = (uint8_t)st; o[1] = (uint8_t)(size > 255 ? 255 : size);
            for (unsigned k = 0; k < d[1]; k++) o[2 + k] = d[0] + k < size ? buf[d[0] + k] : 0;
            reply(p, c, o, (uint8_t)(2 + d[1]));
        }
        break;
    case F1_LOADW:
        if (n >= 2 && n == 2u + d[1]) {
            uint8_t buf[STORE_MAX_BYTES]; unsigned size = 0;
            int st = store_load(d + 2, d[1], buf, &size);
            for (unsigned k = 0; k < 4; k++) {
                unsigned b = 2u * (d[0] + k);
                if (st || b >= size) { r[2 * k] = 0x80; r[2 * k + 1] = 0; }
                else { r[2 * k] = buf[b]; r[2 * k + 1] = b + 1 < size ? buf[b + 1] : 0; }
            }
            reply(p, c, r, 8);
        }
        break;
    case F1_SAY: if (n) say_text(d, n, p->svol); break;
    case F1_GAME:                                                               /* REV-8 (CAPS3 0001) */
        {
            int st = store_set_game(d, n); unsigned names = 0, fr = 0, hs = 0;
            if (st) plat_log("GAME: bad name (status %d)", st);
            else { sfxlib_set_game(store_game()); pic_set_game(store_game());
                   { const char *g = store_game(); unsigned nlen = (unsigned)strlen(g);
                     uint8_t a[12]; a[0] = (uint8_t)(nlen + 2); a[1] = 0x8B; a[2] = (uint8_t)nlen;
                     if (nlen) memcpy(a + 3, g, nlen);
                     avbv_send(p->last_ms, 0x41, a, nlen + 3); }
                 }
            store_info(&names, &fr, &hs);
            memset(r, 0, 8); r[1] = (uint8_t)st; r[2] = (uint8_t)(names >> 8); r[3] = (uint8_t)names; r[5] = (uint8_t)fr; r[7] = (uint8_t)hs;
            reply(p, c, r, 8);
        }
        break;
    case F1_HISCORE:
        if (n == 2 && d[0] == 0) {
            hs_entry e; unsigned cnt = 0;
            int st = hs_get(d[1], &e, &cnt);
            unsigned w[16] = { 0 }, L = (unsigned)strlen(e.name);
            w[0] = e.score / 10000; w[1] = e.score % 10000; w[2] = L;
            for (unsigned k = 0; k < L; k++) w[3 + k] = (uint8_t)e.name[k];
            w[13] = d[1]; w[14] = cnt; w[15] = (unsigned)st;
            for (unsigned k = 0; k < 16; k++) { r[2 * k] = (uint8_t)(w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 32);
        } else if (n >= 5 && d[0] == 1) {
            unsigned rank = 0, cnt = 0;
            uint32_t sc = (uint32_t)d[1] << 24 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 8 | d[4];
            int st = hs_add(d + 5, n - 5u, sc, &rank, &cnt);
            if (st) plat_log("HISCORE: status %d", st);
            memset(r, 0, 8); r[1] = (uint8_t)rank; r[3] = (uint8_t)cnt; r[5] = (uint8_t)st;
            reply(p, c, r, 8);
        } else if (n == 1 && d[0] == 2) {
            int st = hs_clear();
            plat_log("HISCORE: table cleared (%s, status %d)", store_game()[0] ? store_game() : "no game", st);
            memset(r, 0, 8); r[5] = (uint8_t)st;
            reply(p, c, r, 8);
        }
        break;
    case F1_CLOCK:                                                              /* CAPS3 0002 */
        if (n == 1 && d[0] <= 2) {
            time_t now = time(NULL);
            struct tm loc;
            int16_t w[8];
            unsigned nw;
            memset(w, 0, sizeof w);
            if (now != (time_t)-1 && localtime_r(&now, &loc)) {
                w[0] = (int16_t)(loc.tm_year + 1900);
                w[1] = (int16_t)(loc.tm_mon + 1);
                w[2] = (int16_t)loc.tm_mday;
                w[3] = (int16_t)loc.tm_wday;
                w[4] = (int16_t)loc.tm_hour;
                w[5] = (int16_t)loc.tm_min;
                w[6] = (int16_t)loc.tm_sec;
                w[7] = (int16_t)(loc.tm_gmtoff / 60);
            }
            if (d[0] == 0) {                    /* CLOCK: all 8 words */
                nw = 8;
            } else if (d[0] == 1) {             /* DATE: year month day weekday */
                nw = 4;
            } else {                            /* TIME: hour minute second weekday */
                w[0] = w[4]; w[1] = w[5]; w[2] = w[6]; /* w[3] already weekday */
                nw = 4;
            }
            for (unsigned k = 0; k < nw; k++) {
                uint16_t u = (uint16_t)w[k];
                r[2 * k] = (uint8_t)(u >> 8); r[2 * k + 1] = (uint8_t)u;
            }
            reply(p, c, r, (uint8_t)(2 * nw));
        }
        break;
    case F1_FILES:                                                              /* CAPS3 0004 */
        if (n >= 1 && d[0] == 0) {                                            /* DIR */
            unsigned names = 0, fr = 0, hs = 0;
            store_info(&names, &fr, &hs);
            if (n == 1 || (n == 2 && d[1] == 0)) {
                memset(r, 0, 8); r[3] = (uint8_t)names; r[5] = (uint8_t)fr;
                reply(p, c, r, 8);
            } else if (n == 2) {
                char nm[STORE_NAME_MAX + 1]; unsigned sz = 0;
                int st = store_dir_entry(d[1], nm, &sz);
                unsigned w[16] = { 0 }, L = 0;
                if (st == ST_OK) {
                    L = (unsigned)strlen(nm); w[0] = sz; w[1] = L;
                    for (unsigned k = 0; k < L; k++) w[2 + k] = (uint8_t)nm[k];
                }
                w[10] = d[1]; w[11] = names; w[12] = fr; w[15] = (unsigned)st;
                for (unsigned k = 0; k < 16; k++) { r[2 * k] = (uint8_t)(w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
                reply(p, c, r, 32);
            }
        } else if (n >= 2 && d[0] == 1 && (n == 2u + d[1] || n == 4u + d[1])) { /* LOADS */
            unsigned off = 0, size = 0;
            if (n == 4u + d[1]) off = (unsigned)d[2 + d[1]] << 8 | d[3 + d[1]];
            uint8_t buf[STORE_MAX_BYTES];
            int st = store_load(d + 2, d[1], buf, &size);
            unsigned w[16] = { 0 };
            w[0] = (unsigned)st; w[1] = size;
            for (unsigned k = 0; k < 14; k++)
                w[2 + k] = (st == ST_OK && off + k < size) ? buf[off + k] : 0;
            for (unsigned k = 0; k < 16; k++) { r[2 * k] = (uint8_t)(w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 32);
        } else if (n >= 2 && d[0] == 2 && n == 2u + d[1]) {                   /* KILL */
            unsigned size = 0, fr = 0;
            int st = store_save(d + 2, d[1], 0, NULL, 0, &size, &fr);
            if (st) plat_log("KILL: status %d", st);
            memset(r, 0, 8); r[1] = (uint8_t)st; r[5] = (uint8_t)fr;
            reply(p, c, r, 8);
        } else if (n >= 4 && d[0] == 3 && n >= 4u + d[3]) {                   /* 16-bit-offset SAVE */
            unsigned off = (unsigned)d[1] << 8 | d[2], nlen = d[3], size = 0, fr = 0;
            int st = store_save(d + 4, nlen, off, d + 4 + nlen, n - 4u - nlen, &size, &fr);
            if (st) plat_log("SAVE: status %d", st);
            memset(r, 0, 8); r[1] = (uint8_t)st; r[2] = (uint8_t)(size >> 8); r[3] = (uint8_t)size;
            r[4] = (uint8_t)(fr >> 8); r[5] = (uint8_t)fr;
            reply(p, c, r, 8);
        }
        break;
    case F1_PAIR:                                                               /* CAPS3 0008 */
        if ((n == 1 && d[0] == 0) || (n == 2 && d[0] == 0)) {                 /* PAIR / PAIR KEYBOARD|MOUSE|PAD|KEYS */
            int16_t w[16]; unsigned nw = 4;
            pair_cmd(w, &nw, n == 2 ? d[1] : 0);
            if (nw > 16) nw = 16;
            for (unsigned k = 0; k < nw; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, (uint8_t)(2 * nw));
        } else if (n == 2 && d[0] == 1) {                                     /* PAIR i */
            int16_t w[16]; unsigned nw = 0;
            pair_list(d[1], w, &nw);
            for (unsigned k = 0; k < nw; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, (uint8_t)(2 * nw));
        } else if (n == 2 && d[0] == 2) {                                     /* PAIR FORGET i */
            int16_t w[4];
            pair_forget(d[1], w);
            for (unsigned k = 0; k < 4; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 8);
        } else if (n == 1 && d[0] == 3) {                                     /* PAIR YES */
            int16_t w[4];
            pair_yes(w);
            for (unsigned k = 0; k < 4; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 8);
        } else if (n == 1 && d[0] == 4) {                                     /* PAIR NO */
            int16_t w[4];
            pair_no(w);
            for (unsigned k = 0; k < 4; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 8);
        } else if (n == 5 && d[0] == 5) {                                     /* PAIR PIN n */
            int16_t w[4];
            unsigned long pin = ((unsigned long)d[1] << 24) | ((unsigned long)d[2] << 16)
                              | ((unsigned long)d[3] << 8) | (unsigned long)d[4];
            pair_pin(pin, w);
            for (unsigned k = 0; k < 4; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 8);
        }
        break;
    case F1_HID:                                                                /* CAPS3 0020 */
        if (n == 1 && d[0] <= 4) {
            int16_t w[4];
            if (d[0] == 0) hidin_key(w);
            else hidin_mouse(d[0] == 1 ? HIDIN_MOUSE_255 : d[0] == 2 ? HIDIN_MOUSE_63 :
                             d[0] == 3 ? HIDIN_MOUSE_CENTER : HIDIN_MOUSE_DELTA, w);
            for (unsigned k = 0; k < 4; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 8);
        }
        break;
    case F1_REMOTE:                                                             /* CAPS3 0040 */
        if (n == 0) {
            int16_t w[4];
            remote_read(w);
            for (unsigned k = 0; k < 4; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 8);
        }
        break;
    case F1_SFXLIB:                                                             /* CAPS3 0010 */
        if (n >= 1 && d[0] == 0) {                                            /* SOUNDS / SOUNDS 0 */
            if (n == 1 || (n == 2 && d[1] == 0)) {
                unsigned names = 0, fr = 0, gn = 0;
                sfxlib_info(&names, &fr, &gn);
                memset(r, 0, 8); r[3] = (uint8_t)names; r[5] = (uint8_t)fr; r[7] = (uint8_t)gn;
                reply(p, c, r, 8);
            }
        } else if (n == 2 && d[0] == 1) {                                     /* SOUNDS i */
            char nm[SFXLIB_NAME_MAX + 1]; unsigned slot = 0, names = 0, fr = 0, gn = 0;
            int from_game = 0;
            int st = sfxlib_entry(d[1], nm, &slot, &from_game);
            sfxlib_info(&names, &fr, &gn);
            unsigned w[16] = { 0 }, L = 0;
            if (st == SFXLIB_OK) {
                L = (unsigned)strlen(nm); w[0] = slot; w[1] = L;
                for (unsigned k = 0; k < L; k++) w[2 + k] = (uint8_t)nm[k];
            }
            w[10] = d[1]; w[11] = names; w[12] = fr; w[13] = (unsigned)from_game; w[15] = (unsigned)st;
            for (unsigned k = 0; k < 16; k++) { r[2 * k] = (uint8_t)(w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 32);
        } else if (n >= 2 && d[0] == 2 && n >= 2u + d[1] && d[1] >= 1 && d[1] <= SFXLIB_NAME_MAX
                   && n - (2u + d[1]) <= 3) {                                /* play by name */
            int slot = sfxlib_lookup(d + 2, d[1]);
            unsigned extra = n - 2u - d[1];
            if (slot < 0) {
                char nbuf[SFXLIB_NAME_MAX + 1] = { 0 };
                unsigned L = d[1] < SFXLIB_NAME_MAX ? d[1] : SFXLIB_NAME_MAX;
                memcpy(nbuf, d + 2, L); nbuf[L] = 0;
                plat_log("SFX: \"%s\" ignored: no such named sound", nbuf);
            } else if (extra == 0) mixer_play_sfx(-1, (unsigned)slot, p->svol, 0);
            else if (extra == 1) mixer_play_sfx(-1, (unsigned)slot, d[2 + d[1]], 0);
            else {
                uint8_t vol = d[2 + d[1]], pan = d[3 + d[1]];
                unsigned out = extra > 2 ? d[4 + d[1]] : MIX_DEFAULT_OUT;
                mixer_play_at((unsigned)slot, vol, VM_PAN, pan, out);
            }
        } else if (n >= 2 && d[0] == 3 && n == 2u + d[1] && d[1] >= 1 && d[1] <= SFXLIB_NAME_MAX) { /* wait by name */
            int slot = sfxlib_lookup(d + 2, d[1]);
            if (slot < 0) {
                char nbuf[SFXLIB_NAME_MAX + 1] = { 0 };
                unsigned L = d[1] < SFXLIB_NAME_MAX ? d[1] : SFXLIB_NAME_MAX;
                memcpy(nbuf, d + 2, L); nbuf[L] = 0;
                plat_log("WAIT SFX: \"%s\" ignored: no such named sound", nbuf);
            } else {
                unsigned loops = 0, once = mixer_sfx_busy(slot, &loops);
                r[0] = (uint8_t)once; r[1] = (uint8_t)loops; r[2] = 0; r[3] = (uint8_t)slot;
                reply(p, c, r, 4);
            }
        }
        break;
    case F1_PRINTER:
        if (n == 0) {
            int status = 1, kept = 0, dbg = 0;
            unsigned pages = 0;
            uint32_t sz = 0;
            char name[PRINTER_NAME_MAX + 1];
            unsigned k;
            memset(name, 0, sizeof name);
            printer_query(&status, &pages, &sz, name, &kept, &dbg);
            memset(r, 0, 32);
            r[0] = (uint8_t)((uint16_t)status >> 8); r[1] = (uint8_t)status;
            r[2] = (uint8_t)(pages >> 8); r[3] = (uint8_t)pages;
            r[4] = (uint8_t)(sz >> 24); r[5] = (uint8_t)(sz >> 16);
            r[6] = (uint8_t)(sz >> 8);  r[7] = (uint8_t)sz;
            for (k = 0; k < 16 && name[k]; k++) r[8 + k] = (uint8_t)name[k];
            r[24] = 0; r[25] = (uint8_t)((kept ? 1 : 0) | (dbg ? 2 : 0));
            reply(p, c, r, 32);
        }
        break;
    case F1_PIC:                                                                /* CAPS3 0100 */
        {
            memset(r, 0, 32);
            if (n >= 1 && d[0] == 0 && n == 1) {
                unsigned names = (unsigned)pic_count(), fr = (unsigned)pic_free_slots();
                r[3] = (uint8_t)(names > 255 ? 255 : names);
                r[5] = (uint8_t)(fr > 255 ? 255 : fr);
                reply(p, c, r, 8);
            } else if (n == 2 && d[0] == 1) {
                char name[PIC_NAME_MAX + 1]; int from = 0, w = 0, h = 0;
                int ok = pic_entry(d[1], name, &from, &w, &h);
                unsigned names = (unsigned)pic_count(), fr = (unsigned)pic_free_slots();
                unsigned wr[16] = { 0 };
                if (ok) {
                    unsigned L = (unsigned)strlen(name);
                    wr[0] = (unsigned)w; wr[1] = (unsigned)h; wr[2] = L;
                    for (unsigned k = 0; k < L; k++) wr[3 + k] = (uint8_t)name[k];
                    wr[14] = (unsigned)from; wr[15] = 0;
                } else wr[15] = PIC_NOTFOUND;
                wr[11] = d[1]; wr[12] = names; wr[13] = fr;
                for (unsigned k = 0; k < 16; k++) { r[2 * k] = (uint8_t)(wr[k] >> 8); r[2 * k + 1] = (uint8_t)wr[k]; }
                reply(p, c, r, 32);
            } else if (n >= 12 && d[0] == 2 && d[1] >= 1 && d[1] <= PIC_NAME_MAX && n == 10u + d[1]) {
                unsigned nlen = d[1];
                uint8_t cmd[16];
                cmd[0] = (uint8_t)(nlen + 10);
                cmd[1] = 0x86;
                cmd[2] = (uint8_t)nlen;
                memcpy(cmd + 3, d + 2, nlen);
                memcpy(cmd + 3 + nlen, d + 2 + nlen, 8);
                avbv_send(p->last_ms, 0x41, cmd, nlen + 11);
                if (!avbv_ask(p->last_ms, AVBV_ASK_GET, 0, 0, r, P1_GET_MS)) {
                    memset(r, 0, 8); r[0] = 0x80; /* 8000 */
                }
                reply(p, c, r, 8);
            } else if (n >= 3 && d[0] == 3 && d[1] >= 1 && d[1] <= PIC_NAME_MAX && n == 2u + d[1]) {
                char name[PIC_NAME_MAX + 1];
                memcpy(name, d + 2, d[1]); name[d[1]] = 0;
                uint8_t cmd[12];
                cmd[0] = (uint8_t)(d[1] + 2); cmd[1] = 0x8C; cmd[2] = d[1];
                memcpy(cmd + 3, d + 2, d[1]);
                avbv_send(p->last_ms, 0x41, cmd, d[1] + 3);
                int st = pic_kill(name);
                unsigned names = (unsigned)pic_count(), fr = (unsigned)pic_free_slots();
                r[1] = (uint8_t)st; r[3] = (uint8_t)names; r[5] = (uint8_t)fr;
                reply(p, c, r, 8);
            }
        }
        break;
    case F1_SOUNDFONT:                                                          /* CAPS3 0200 */
        {
            unsigned w[16] = { 0 }, nw = 0;
            if (n == 1 && d[0] == 0) {                                          /* status */
                sfbank_status_t st; sfbank_get_status(&st);
                unsigned L = (unsigned)strlen(st.name);
                w[0] = st.number; w[1] = (unsigned)st.state; w[2] = st.count; w[3] = L;
                for (unsigned k = 0; k < L && k < 8; k++) w[4 + k] = (uint8_t)st.name[k];
                w[12] = st.size_mb; w[13] = st.gain_pct; w[14] = st.switches; w[15] = st.default_number; nw = 16;
            } else if (n == 2 && d[0] == 1) {                                   /* entry i */
                char nm[SFBANK_NAME_MAX + 1]; int present = 0, cur = 0; unsigned mb = 0, gp = 0;
                int stt = sfbank_entry(d[1], nm, &present, &mb, &gp, &cur);
                sfbank_status_t st; sfbank_get_status(&st);
                unsigned L = (unsigned)strlen(nm);
                w[0] = d[1]; w[1] = (unsigned)present; w[2] = mb; w[3] = L;
                for (unsigned k = 0; k < L && k < 8; k++) w[4 + k] = (uint8_t)nm[k];
                w[12] = st.count; w[13] = (unsigned)cur; w[14] = gp; w[15] = (unsigned)stt; nw = 16;
            } else if (n == 2 && d[0] == 4) {                                   /* DEFAULT n: next start */
                int stt = sfbank_set_default(d[1]);
                sfbank_status_t st; sfbank_get_status(&st);
                w[0] = (unsigned)stt; w[1] = d[1]; w[2] = st.count; w[3] = st.default_number; nw = 4;
            } else if ((n == 2 && d[0] == 2) || (n >= 3 && d[0] == 3 && n == 2u + d[1])) {   /* select */
                int stt = d[0] == 2 ? sfbank_select(d[1]) : sfbank_select_name((const char *)d + 2, d[1]);
                sfbank_status_t st; sfbank_get_status(&st);
                w[0] = (unsigned)stt; w[1] = d[0] == 2 ? d[1] : 0; w[2] = st.count; w[3] = (unsigned)st.state; nw = 4;
            }
            if (nw) {
                for (unsigned k = 0; k < nw; k++) { r[2 * k] = (uint8_t)(w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
                reply(p, c, r, (uint8_t)(2 * nw));
            }
        }
        break;
    case F1_SOUND:
        if (mixer_sound(d,n)) plat_log("SOUND: invalid parameters or full queue");
        break;
    case F1_PLAY:
        if (midi_play(d,n)) plat_log("PLAY: invalid score, full queue or MIDI unavailable");
        break;
    case F1_FASTPRINT: fastprint(p, d, n); break;
    case F1_MOVIE:
        if (n >= 1) {
            uint8_t sub = d[0];
            if (sub == 8 && n == 1) {
                avbv_movie_stat(r);
                reply(p, c, r, 8);
            } else if (sub == 9 && n == 4) {
                unsigned idx = ((unsigned)d[2] << 8) | d[3];
                unsigned rn = medialist_query(d[1], idx, r, sizeof r);
                if (rn) reply(p, c, r, (uint8_t)rn);
            } else if (sub == 6 && n == 2) {
                avbv_movie_set_vol(d[1]);
                uint8_t m[4] = { 3, 0xA8, 6, d[1] };
                avbv_send(p->last_ms, 0x41, m, sizeof m);
            } else if ((sub <= 7 || sub == 10) && n <= 16) {
                uint8_t m[20];
                m[0] = (uint8_t)(n + 1);
                m[1] = 0xA8;
                memcpy(m + 2, d, n);
                avbv_send(p->last_ms, 0x41, m, (unsigned)n + 2u);
            }
        }
        break;
    case F1_CAPS3:
        if (n == 0) {
            unsigned caps = CAPS3_GAME | CAPS3_CLOCK | CAPS3_FILES | CAPS3_PAIR | CAPS3_SFXLIB | CAPS3_HID | CAPS3_REMOTE | CAPS3_PRINTER | CAPS3_PIC | CAPS3_SOUNDFONT | CAPS3_FASTPRINT | CAPS3_MINIMAP;
            caps |= CAPS3_SOUND;
            if (p->uart_controls) caps |= CAPS3_CONTROL;
            if (midi_enabled()) caps |= CAPS3_PLAY;
            r[0] = (uint8_t)(caps >> 8); r[1] = (uint8_t)(caps & 0xFF); reply(p, c, r, 2);
        }
        break;                       /* 1.4 (CAPS2 2000) */
    case F1_JOY:                                                                /* 1.4 (CAPS2 8000) */
        if (n == 1 || n == 2 || (n == 3 && d[1] == 3)) {
            int16_t w[4];
            unsigned part = n >= 2 ? d[1] : 0;
            if (n == 3) part |= (unsigned)d[2] << 8;      /* REV-13: JOY n,3,speed */
            joy_read(d[0], part, w);
            for (unsigned k = 0; k < 4; k++) { r[2 * k] = (uint8_t)((uint16_t)w[k] >> 8); r[2 * k + 1] = (uint8_t)w[k]; }
            reply(p, c, r, 8);
        }
        break;
    case 0x2c:
        if (p->link_rate) p->link_rate(p->ctx, d, n);
        break;
    case F1_VERSION: {
        unsigned caps = chipmus_caps() | CAP_LIVECHIP | CAP_EVENTS | (midi_enabled() ? CAP_MIDI : 0) | CAP_OUTPUTS | caps_extra;
        r[0] = P1_VERSION_MAJ; r[1] = P1_VERSION_MIN; r[2] = (uint8_t)(caps >> 8); r[3] = (uint8_t)caps;
        reply(p, c, r, 4); break;
    }
    case F1_STATUS: {
        uint16_t m = mixer_active_mask();
        r[0] = (uint8_t)(m >> 8); r[1] = (uint8_t)m; r[2] = (uint8_t)music_state(); r[3] = (uint8_t)song_state();
        r[4] = (uint8_t)chipmus_state(); r[5] = mixer_duck_level(); t = ev_pending(); r[6] = (uint8_t)(t > 255 ? 255 : t);
        r[7] = (uint8_t)(midi_ready() | mixer_mono() << 1);
        reply(p, c, r, 8); break;
    }
    case F1_CHIPSTAT: {
        int st = chipmus_state(); t = chipmus_num(); int o = chipmus_order(), rw = chipmus_row();
        r[0] = (uint8_t)(st | (chipmus_loop() && st ? 0x80 : 0)); r[1] = (uint8_t)(t >> 8); r[2] = (uint8_t)t;
        r[3] = (uint8_t)chipmus_sub(); r[4] = (uint8_t)chipmus_subcount(); r[5] = (uint8_t)chipmus_format();
        put24(r + 6, chipmus_pos_ms()); r[9] = (uint8_t)(o < 0 ? 0xFF : o); r[10] = (uint8_t)(rw < 0 ? 0xFF : rw);
        reply(p, c, r, 11); break;
    }
    case F1_EVENTS: {
        avb_event_t e[8]; unsigned max = n >= 1 && d[0] && d[0] <= 8 ? d[0] : 4;
        unsigned k = ev_take(e, max);
        r[0] = (uint8_t)k;
        for (unsigned i = 0; i < k; i++) { r[1 + 4 * i] = e[i].type; r[2 + 4 * i] = e[i].a; r[3 + 4 * i] = e[i].b; r[4 + 4 * i] = e[i].c; }
        reply(p, c, r, (uint8_t)(1 + 4 * k)); break;
    }
    case F1_SONGSTAT:
        r[0] = (uint8_t)(song_state() | (song_loop() && song_state() ? 0x80 : 0)); r[1] = (uint8_t)song_num();
        r[2] = song_vol(); r[3] = song_tempo(); put24(r + 4, (uint32_t)(song_rendered_frames() * 1000 / p_rate));
        reply(p, c, r, 7); break;
    case F1_STREAMSTAT:
        t = music_track(); r[0] = (uint8_t)music_state(); r[1] = (uint8_t)(t >> 8); r[2] = (uint8_t)t; r[3] = mixer_music_vol();
        t = music_track_count(); r[4] = (uint8_t)(t >> 8); r[5] = (uint8_t)t;
        reply(p, c, r, 6); break;
    case F1_CHIPINFO: {
        if (n < 2) break;
        char title[32]; int fmt = 0; unsigned subs = 0;
        int rc = chipmus_info((unsigned)(d[0] << 8 | d[1]), title, 25, &fmt, &subs);
        if (rc == -1) { r[0] = 0; r[1] = 0; r[2] = 0; reply(p, c, r, 3); break; }
        size_t L = strlen(title); if (L > 24) L = 24;
        r[0] = (uint8_t)fmt; r[1] = (uint8_t)(subs > 255 ? 255 : subs); r[2] = (uint8_t)L; memcpy(r + 3, title, L);
        reply(p, c, r, (uint8_t)(3 + L)); break;
    }
    case F1_COUNTS:
        t = mixer_sfx_count(); r[0] = (uint8_t)(t >> 8); r[1] = (uint8_t)t; t = song_count(); r[2] = (uint8_t)(t > 255 ? 255 : t);
        t = chipmus_count(); r[3] = (uint8_t)(t >> 8); r[4] = (uint8_t)t; t = music_track_count(); r[5] = (uint8_t)(t >> 8); r[6] = (uint8_t)t;
        reply(p, c, r, 7); break;
    case F1_MIDISTAT: {
        uint32_t e = midi_events(); unsigned v = midi_active_voices(); uint16_t pk = midi_peak();
        r[0] = (uint8_t)(midi_enabled() | midi_ready() << 1); r[1] = (uint8_t)(v > 255 ? 255 : v);
        put24(r + 2, e); r[5] = (uint8_t)(pk >> 8); r[6] = (uint8_t)pk; r[7] = midi_vol();
        reply(p, c, r, 8); break;
    }
    case F1_LIVESTAT:
        for (unsigned i = 0; i < 4; i++) r[i] = (uint8_t)lc_type(i);
        put24(r + 4, lc_writes()); t = lc_overflows(); r[7] = (uint8_t)(t > 255 ? 255 : t);
        reply(p, c, r, 8); break;
    case F1_PING: reply(p, c, d, n); break;
    case F1_OUTPUTS: for (unsigned o = 0; o < MIX_OUTS; o++) r[o] = (uint8_t)mixer_output_nch(o); reply(p, c, r, MIX_OUTS); break;
    case F1_ROUTES:
        if (n == 0) {
            for (unsigned b = 1; b <= BUSR_LIVE; b++) { unsigned m = mixer_bus_route_mask(b); r[2 * b - 2] = (uint8_t)(m >> 8); r[2 * b - 1] = (uint8_t)m; }
            reply(p, c, r, 10);
        }
        break;
    case F1_POSITION:
        if (n == 1) {
            uint32_t pos = 0, tot = 0; int st = 0;
            if (d[0] == 1) { st = music_state(); pos = st ? music_now_ms() : 0; tot = st ? music_total_ms() : 0; }
            else if (d[0] == 2) { st = song_state(); pos = song_now_ms(); tot = song_total_ms(); }
            else if (d[0] == 4) { st = chipmus_state(); pos = chipmus_pos_ms(); }
            r[0] = d[0]; r[1] = (uint8_t)st;
            for (int k = 0; k < 4; k++) { r[2 + k] = (uint8_t)(pos >> (24 - 8 * k)); r[6 + k] = (uint8_t)(tot >> (24 - 8 * k)); }
            reply(p, c, r, 10);
        }
        break;
    case F1_PLACES:
        if (n == 0) {
            for (unsigned b = 1; b <= BUSR_LIVE; b++) { unsigned m = mixer_bus_place(b); r[2 * b - 2] = (uint8_t)(m >> 8); r[2 * b - 1] = (uint8_t)m; }
            reply(p, c, r, 10);
        }
        break;
    case F1_CUE:
        if (n >= 5 && d[1] == 0) chipmus_cue_time(d[0], (uint32_t)d[2] << 16 | (uint32_t)d[3] << 8 | d[4]);
        else if (n >= 4 && d[1] == 1) chipmus_cue_row(d[0], d[2], d[3]);
        else if (n >= 5 && d[1] == 2) proto1_song_cue(d[0], (uint32_t)d[2] << 16 | (uint32_t)d[3] << 8 | d[4]);
        break;
    case F1_CUECLEAR: chipmus_cue_clear(); for (int i = 0; i < 8; i++) proto1_song_cue((uint8_t)i, 0xFFFFFFFFu); break;
    case F1_EVMASK: if (n >= 2) ev_set_mask((uint16_t)(d[0] << 8 | d[1])); break;
    case F1_LCCLOCK: if (n >= 6) lc_attach(d[0], d[1], (uint32_t)d[2] << 24 | (uint32_t)d[3] << 16 | (uint32_t)d[4] << 8 | d[5]); break;
    case F1_TICKRATE: if (n >= 2) lc_set_tick_rate((uint32_t)(d[0] << 8 | d[1])); break;
    case F1_LATENCY: if (n >= 2) lc_set_latency((uint32_t)(d[0] << 8 | d[1])); break;
    case F1_MONO: if (n >= 1) mixer_set_mono(d[0] != 0); break;
    case F1_CHIP16: if (n >= 4) chipmus_play((unsigned)(d[0] << 8 | d[1]), d[2], d[3] & 1); break;
    case F1_STREAM16: if (n >= 3) { proto1_note_user_stop(BUS_STREAM); music_play((unsigned)(d[0] << 8 | d[1]), d[2] & 1); } break;
    default: break;
    }
}

/* Only the normal physical UART path can hand a completed control to
 * the serial state machine. A socket, a nested FASTPRINT command and a
 * negotiated-rate parser all call proto1_feed directly. */
unsigned proto1_feed_uart(proto1_t *p, uint8_t b, uint32_t now)
{
    uint32_t good = p->good;
    p->uart_controls = 1;
    proto1_feed(p, b, now);
    p->uart_controls = 0;
    return p->good != good && p->cmd == F1_CONTROL ? p->len : 0;
}

void proto1_feed(proto1_t *p, uint8_t b, uint32_t now)
{
    if (p->st == T_MMODE) {
        p->last_ms = now;
        if (b == 0xF5) { p->st = T_SYNC; p->shorts++; } else midi_in_byte(&p->mi, b);
        return;
    }
    if (p->st != T_SYNC && now - p->last_ms > TIMEOUT_MS) p->st = T_SYNC;
    p->last_ms = now;
    switch (p->st) {
    case T_SYNC:
        if (b & 0x80) { p->shorts++; mixer_play_sfx(-1, b & 0x7F, p->svol, 0); return; }
        if (b == P1_SYNC) { p->sum = 0; p->st = T_LEN; return; }
        if (b == S1_MIDIMODE) { p->st = T_MMODE; return; }
        p->op = b; p->have = 0; p->need = short_need(b);
        if (!p->need) exec_short(p, b, p->args);
        else p->st = T_ARGS;
        return;
    case T_ARGS:
        p->args[p->have++] = b;
        if (p->have >= p->need) {
            p->st = T_SYNC;
            uint16_t body = exec_short(p, p->op, p->args);
            if (body) { p->vleft = body; p->st = T_BODY; }
        }
        return;
    case T_BODY:
        if (p->op == 0x40 || p->op == 0x41) {
            p->video[p->video_used++] = b;
            if (p->vleft == 1) avbv_send(now, p->op, p->video, p->video_used);
        } else body_byte(p, b);
        if (--p->vleft == 0) p->st = T_SYNC;
        return;
    case T_LEN: p->len = b; p->sum = b; p->st = T_CMD; return;
    case T_CMD: p->cmd = b; p->sum += b; p->idx = 0; p->st = p->len ? T_DATA : T_SUM; return;
    case T_DATA: p->data[p->idx++] = b; p->sum += b; if (p->idx >= p->len) p->st = T_SUM; return;
    case T_SUM:
        p->st = T_SYNC;
        if ((uint8_t)(p->sum + b) == 0) { p->good++; dispatch(p, p->cmd, p->data, p->len); }
        else p->bad++;
        return;
    case T_MMODE: return;
    }
}

/* Legacy mirror sessions use checksummed frames exclusively. Do not let a
 * power-cycled CoCo's misclocked startup bytes become compact audio commands.
 * Keep normal proto1_feed unchanged for games, sockets and FASTPRINT alone. */
void proto1_feed_framed(proto1_t *p, uint8_t b, uint32_t now)
{
    if (p->st != T_SYNC && now - p->last_ms > TIMEOUT_MS) proto1_reset(p);
    if (p->st == T_SYNC && b != P1_SYNC) return;
    proto1_feed(p, b, now);
}
