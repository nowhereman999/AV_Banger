#include "protocol.h"
#include "mixer.h"
#include "music.h"
#include "song.h"
#include "plat.h"

#define FRAME_TIMEOUT_MS 200   /* inter-byte gap that aborts a partial frame */
enum { S_SYNC, S_CMD, S_LEN, S_DATA, S_SUM, S_SHORT, S_MLEN, S_MPKT, S_MMODE };

void proto_init(proto_t *p, proto_reply_fn fn, void *ctx)
{
    p->st = S_SYNC; p->reply = fn; p->ctx = ctx; p->good = p->bad = p->shorts = 0; p->svol = SC_DEFAULT_VOL; p->last_ms = 0;
    p->mleft = 0; midi_in_reset(&p->mi);
}

static void reply(proto_t *p, uint8_t cmd, const uint8_t *d, uint8_t len)
{
    uint8_t b[24];
    unsigned n = proto_build(b, cmd, d, len);
    if (p->reply) p->reply(p->ctx, b, n);
}

static void dispatch(proto_t *p, uint8_t c, const uint8_t *d, uint8_t n)
{
    uint8_t r[12];
    unsigned t;
    switch (c) {
    case DY_QUERY_STATUS: r[0] = (uint8_t)music_state(); reply(p, c, r, 1); break;
    case DY_PLAY:
        if (music_state() == MUS_PAUSE) music_resume();
        else if (music_state() == MUS_STOP) music_play(music_track() ? music_track() : 1, 0);
        break;
    case DY_PAUSE: music_pause(); break;
    case DY_STOP: music_stop(); break;
    case DY_PREV: t = music_track(); music_play(t > 1 ? t - 1 : 1, 0); break;
    case DY_NEXT: t = music_track() + 1; music_play(t <= music_track_count() ? t : 1, 0); break;
    case DY_PLAY_TRACK: if (n >= 2) music_play((unsigned)(d[0] << 8 | d[1]), 0); break;
    case DY_QUERY_COUNT: t = music_track_count(); r[0] = (uint8_t)(t >> 8); r[1] = (uint8_t)t; reply(p, c, r, 2); break;
    case DY_QUERY_TRACK: t = music_track(); r[0] = (uint8_t)(t >> 8); r[1] = (uint8_t)t; reply(p, c, r, 2); break;
    case DY_SET_VOLUME: if (n >= 1) mixer_set_music_vol((uint8_t)((d[0] > 30 ? 30 : d[0]) * 255 / 30)); break;

    case MX_PLAY_SFX: if (n >= 4) mixer_play_sfx_ex(d[0], d[1], d[2], d[3] & 1, (d[3] >> 1) & 1); break;
    case MX_STOP_VOICE: if (n >= 1) mixer_stop_voice(d[0]); break;
    case MX_STOP_ALL_SFX: mixer_stop_all(); break;
    case MX_VOICE_VOL: if (n >= 2) mixer_set_voice_vol(d[0], d[1]); break;
    case MX_PLAY_MUSIC: if (n >= 2) music_play((unsigned)(d[0] << 8 | d[1]), n >= 3 && (d[2] & 1)); break;
    case MX_STOP_MUSIC: music_stop(); break;
    case MX_PAUSE_MUSIC: music_pause(); break;
    case MX_RESUME_MUSIC: music_resume(); break;
    case MX_MUSIC_VOL: if (n >= 1) mixer_set_music_vol(d[0]); break;
    case MX_MASTER_VOL: if (n >= 1) mixer_set_master(d[0]); break;
    case MX_QUERY_STATUS: {
        uint16_t m = mixer_active_mask(); t = music_track();
        r[0] = (uint8_t)(m >> 8); r[1] = (uint8_t)m; r[2] = (uint8_t)music_state();
        r[3] = (uint8_t)(t >> 8); r[4] = (uint8_t)t; r[5] = mixer_master(); r[6] = mixer_music_vol();
        reply(p, c, r, 7); break;
    }
    case MX_QUERY_VERSION: r[0] = PROTO_VERSION_MAJ; r[1] = PROTO_VERSION_MIN; reply(p, c, r, 2); break;
    case MX_QUERY_SFXCOUNT: t = mixer_sfx_count(); r[0] = (uint8_t)(t >> 8); r[1] = (uint8_t)t; reply(p, c, r, 2); break;
    case MX_STOP_EVERYTHING: mixer_stop_all(); music_stop(); midi_panic(); song_stop(0); break;
    case MX_QUERY_MIDI: {
        uint32_t e = midi_events(); unsigned v = midi_active_voices(); uint16_t pk = midi_peak();
        r[0] = (uint8_t)(midi_enabled() | midi_ready() << 1); r[1] = (uint8_t)(v > 255 ? 255 : v);
        r[2] = (uint8_t)(e >> 16); r[3] = (uint8_t)(e >> 8); r[4] = (uint8_t)e;
        r[5] = (uint8_t)(pk >> 8); r[6] = (uint8_t)pk; r[7] = midi_vol();
        reply(p, c, r, 8); break;
    }
    case MX_SONG_PLAY: if (n >= 1) song_play(d[0], n >= 2 && (d[1] & 1)); break;
    case MX_SONG_STOP: song_stop(n >= 1 ? d[0] : 0); break;
    case MX_SONG_PAUSE: song_pause(); break;
    case MX_SONG_RESUME: song_resume(); break;
    case MX_SONG_VOL: if (n >= 1) song_set_vol(d[0]); break;
    case MX_SONG_TEMPO: if (n >= 1) song_set_tempo(d[0]); break;
    case MX_SONG_STATUS:
        r[0] = (uint8_t)(song_state() | (song_loop() && song_state() ? 0x80 : 0)); r[1] = (uint8_t)song_num();
        r[2] = song_vol(); r[3] = song_tempo(); reply(p, c, r, 4); break;
    case MX_SONG_INFO: {
        unsigned v = midi_active_voices();
        r[0] = (uint8_t)song_count(); r[1] = (uint8_t)song_type(); r[2] = (uint8_t)song_font_ready(); r[3] = (uint8_t)(v > 255 ? 255 : v);
        reply(p, c, r, 4); break;
    }
    case MX_MIDI: for (unsigned i = 0; i < n; i++) midi_in_byte(&p->mi, d[i]); break;
    default: break;   /* unknown: ignore */
    }
}

/* number of argument bytes following short opcode b */
static uint8_t short_args(uint8_t b)
{
    if (b & 0x80) return 0;
    switch (b >> 4) {
    case 1: case 2: return 1;
    case 4: return b == 0x40 || b == 0x41 || b == 0x43 || b == 0x45 ? 1 : b == 0x42 ? 2 : b == 0x44 ? 4 : 0;
    case 5: return (b >= 0x58 && b <= 0x5B) || b == 0x5F ? 1 : 0;
    case 6: return b == 0x60 || b == 0x67 ? 2 : b == 0x66 ? 3 : b == 0x61 || b == 0x64 || b == 0x65 ? 1 : 0;
    default: return 0;
    }
}

static void short_exec(proto_t *p, uint8_t op, const uint8_t *a)
{
    p->shorts++;
    if (op & 0x80) { mixer_play_sfx(-1, op & 0x7F, p->svol, 0); return; }
    switch (op >> 4) {
    case 1: mixer_play_sfx(op & 15, a[0], p->svol, 0); return;
    case 2: mixer_set_voice_vol(op & 15, a[0]); return;
    case 3: mixer_stop_voice(op & 15); return;
    }
    switch (op) {
    case 0x40: mixer_play_sfx(-1, a[0], p->svol, 0); break;
    case 0x41: mixer_play_sfx(-1, a[0], p->svol, 1); break;
    case 0x42: mixer_play_sfx(-1, a[0], a[1], 0); break;
    case 0x43: p->svol = a[0]; break;
    case 0x44: mixer_play_sfx_ex(a[0], a[1], a[2], a[3] & 1, (a[3] >> 1) & 1); break;
    case 0x45: mixer_set_auto_pool(a[0]); break;
    case 0x50: mixer_stop_all(); break;
    case 0x51: music_stop(); break;
    case 0x52: music_pause(); break;
    case 0x53: music_resume(); break;
    case 0x54: mixer_stop_all(); music_stop(); midi_panic(); song_stop(0); break;
    case 0x58: music_play(a[0], 0); break;
    case 0x59: music_play(a[0], 1); break;
    case 0x5A: mixer_set_music_vol(a[0]); break;
    case 0x5B: mixer_set_master(a[0]); break;
    case 0x5E: midi_panic(); break;
    case 0x5F: midi_set_vol(a[0]); break;
    case 0x60: song_play(a[0], a[1] & 1); break;
    case 0x61: song_stop(a[0]); break;
    case 0x62: song_pause(); break;
    case 0x63: song_resume(); break;
    case 0x64: song_set_vol(a[0]); break;
    case 0x65: song_set_tempo(a[0]); break;
    case 0x66: song_switch(a[0], a[1] & 1, a[2]); break;
    case 0x67: mixer_duck(a[0], a[1]); break;
    default: p->shorts--; break;   /* NOP / reserved */
    }
}

void proto_feed(proto_t *p, uint8_t b, uint32_t now)
{
    if (p->st == S_MMODE) {                      /* MIDI mode: only F5 leaves */
        p->last_ms = now;
        if (b == 0xF5) { p->st = S_SYNC; p->shorts++; } else midi_in_byte(&p->mi, b);
        return;
    }
    if (p->st != S_SYNC && now - p->last_ms > FRAME_TIMEOUT_MS) p->st = S_SYNC;
    p->last_ms = now;
    switch (p->st) {
    case S_SYNC:
        if (b == 0xAA) { p->sum = b; p->st = S_CMD; return; }
        if (b == 0x5C) { p->st = S_MLEN; return; }
        if (b == 0x5D) { p->st = S_MMODE; return; }
        p->sop = b; p->sidx = 0; p->sneed = short_args(b);
        if (!p->sneed) short_exec(p, b, p->sarg); else p->st = S_SHORT;
        return;
    case S_SHORT:
        p->sarg[p->sidx++] = b;
        if (p->sidx >= p->sneed) { p->st = S_SYNC; short_exec(p, p->sop, p->sarg); }
        return;
    case S_MLEN: p->mleft = b; p->st = b ? S_MPKT : S_SYNC; return;
    case S_MPKT:
        midi_in_byte(&p->mi, b);
        if (--p->mleft == 0) { p->st = S_SYNC; p->shorts++; }
        return;
    case S_MMODE: return;   /* handled above */
    case S_CMD:  p->cmd = b; p->sum += b; p->st = S_LEN; return;
    case S_LEN:  p->len = b; p->sum += b; p->idx = 0; p->st = b ? S_DATA : S_SUM; return;
    case S_DATA: p->data[p->idx++] = b; p->sum += b; if (p->idx >= p->len) p->st = S_SUM; return;
    case S_SUM:
        p->st = S_SYNC;
        if (b == p->sum) { p->good++; dispatch(p, p->cmd, p->data, p->len); }
        else p->bad++;
        return;
    }
}
