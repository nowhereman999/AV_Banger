/* protocol.h - serial command protocol (DY-SV5W style framing):
 *   0xAA, cmd, len, data[len], sum   where sum = (sum of all previous bytes) & 0xFF
 * Bad checksum frames are silently dropped. Only queries reply. */
#ifndef PROTOCOL_H
#define PROTOCOL_H
#include <stdint.h>
#include "midi.h"

#define PROTO_VERSION_MAJ 0
#define PROTO_VERSION_MIN 5

/* DY-SV5W compatible (map to music stream) */
#define DY_QUERY_STATUS   0x01  /* reply AA 01 01 st SM (0 stop,1 play,2 pause) */
#define DY_PLAY           0x02
#define DY_PAUSE          0x03
#define DY_STOP           0x04
#define DY_PREV           0x05
#define DY_NEXT           0x06
#define DY_PLAY_TRACK     0x07  /* hi lo */
#define DY_QUERY_COUNT    0x0C  /* reply AA 0C 02 H L SM */
#define DY_QUERY_TRACK    0x0D  /* reply AA 0D 02 H L SM */
#define DY_SET_VOLUME     0x13  /* 0..30 -> music volume */

/* CoCoMixer extensions 0x20-0x3F */
#define MX_PLAY_SFX       0x20  /* voice(0xFF=auto) sfx vol flags(b0=loop, v0.5 b1=protect) */
#define MX_STOP_VOICE     0x21  /* voice */
#define MX_STOP_ALL_SFX   0x22
#define MX_VOICE_VOL      0x23  /* voice vol */
#define MX_PLAY_MUSIC     0x24  /* hi lo [flags b0=loop] */
#define MX_STOP_MUSIC     0x25
#define MX_PAUSE_MUSIC    0x26
#define MX_RESUME_MUSIC   0x27
#define MX_MUSIC_VOL      0x28  /* vol 0..255 */
#define MX_MASTER_VOL     0x29  /* vol 0..255 */
#define MX_QUERY_STATUS   0x2A  /* reply AA 2A 07 maskH maskL mstate trkH trkL master musvol SM */
#define MX_QUERY_VERSION  0x2B  /* reply AA 2B 02 maj min SM */
#define MX_QUERY_SFXCOUNT 0x2C  /* reply AA 2C 02 H L SM */
#define MX_STOP_EVERYTHING 0x2D /* stop all sfx + music */
#define MX_QUERY_MIDI     0x2E  /* reply AA 2E 08 flags voices evH evM evL peakH peakL midivol SM
                                   flags b0 = synth enabled, b1 = soundfont loaded */
#define MX_MIDI           0x2F  /* data = raw MIDI bytes (1..255), same parser as 5C */
/* v0.4 song player (.mid files in <base>/songs, numbered by file-name prefix) */
#define MX_SONG_PLAY      0x30  /* song flags(b0=loop) */
#define MX_SONG_STOP      0x31  /* [fade tenths of a second, 0/absent = now] */
#define MX_SONG_PAUSE     0x32
#define MX_SONG_RESUME    0x33
#define MX_SONG_VOL       0x34  /* vol 0..255 */
#define MX_SONG_TEMPO     0x35  /* percent 10..255 (0 = 100) */
#define MX_SONG_STATUS    0x36  /* reply AA 36 04 state song vol tempo SM
                                   state 0 stop,1 play,2 pause,3 loading (bit7 = looping) */
#define MX_SONG_INFO      0x37  /* reply AA 37 04 count type(0 GM,1 GS,2 XG) fontready midivoices SM */

/* Short commands (v0.2, fire-and-forget, no checksum, never reply).
 * Any byte seen while idle that is not 0xAA starts a short command:
 *   0x80-0xFF (!=0xAA)  play sfx (b & 0x7F) on auto voice at default vol
 *   0x00          NOP (padding/resync)
 *   0x1v s        play sfx s on voice v (0-15), default vol
 *   0x2v vol      set voice v volume
 *   0x3v          stop voice v
 *   0x40 s        play sfx s, auto voice, default vol (escape for 0x2A, >0x7F)
 *   0x41 s        same, looped
 *   0x42 s vol    play sfx s, auto voice, given vol
 *   0x43 vol      set default short-sfx volume (power-on 255)
 *   0x50 stop all sfx  0x51 stop music  0x52 pause  0x53 resume  0x54 stop everything
 *   0x58 t        play music track t (1-255) once   0x59 t  looped
 *   0x5A vol      music volume      0x5B vol  master volume
 * v0.3 MIDI (General MIDI synth, libfluidsynth):
 *   0x5C n b1..bn MIDI packet: n (1-255) raw MIDI bytes; n=0 is a NOP
 *   0x5D          enter MIDI mode: every following byte is raw MIDI until 0xF5
 *                 (exits; F5 is an undefined MIDI status). No inter-byte timeout.
 *   0x5E          MIDI panic: all sound off + reset all controllers, 16 channels
 *   0x5F vol      MIDI synth volume 0-255 (power-on 255)
 *   Running status, sysex (F0..F7, GM reset) and realtime bytes are accepted;
 *   (live MIDI uses synth channels 0-15; 5E panic and GM reset touch only those)
 * v0.4 songs (whole .mid files on the Pi, played by a separate song synth):
 *   0x60 n f      play song n (1-255), f bit0 = loop. Starts a pristine song synth.
 *   0x61 t        stop song, fade out over t/10 s (0 = now)
 *   0x62 / 0x63   pause / resume song
 *   0x64 vol      song volume 0-255 (power-on 255)
 *   0x65 pct      song tempo percent 10-255 (0 = 100)
 *   0x54 (stop everything) also stops the song.
 *   parser state (running status) persists per link across packets.
 * v0.5 game helpers (new opcodes only; older bytes unchanged):
 *   0x44 v s vol f  play sfx s on voice v (0-15, FF=auto) at vol; f b0 = loop,
 *                   b1 = protect (auto allocation never steals it while it plays)
 *   0x45 n          auto-voice pool = voices 0..n-1 (1-16, 0 = 16); voices n..15
 *                   are then only used when named explicitly (reserved for loops)
 *   0x66 n f t      switch song: fade the current song out over t/10 s, then start
 *                   song n (f b0 = loop). The new song is loaded during the fade.
 *                   Nothing playing (or t = 0) = start at once, like 0x60.
 *   0x67 lvl t      duck: ramp the music/song/live-MIDI buses (not sfx) to lvl/255
 *                   over t/10 s (0 = at once). 0x67 FF t = unduck. Global, not
 *                   reset by 0x54.
 *   others        reserved, ignored (1 byte) */
#define SC_DEFAULT_VOL 255

typedef void (*proto_reply_fn)(void *ctx, const uint8_t *buf, unsigned len);
typedef struct {
    int st; uint8_t cmd, len, idx, sum;
    uint8_t data[255];
    uint32_t last_ms;
    proto_reply_fn reply; void *ctx;
    uint8_t sop, sneed, sarg[4], sidx, svol;   /* short-command state */
    uint32_t good, bad, shorts;
    uint8_t  mleft;                             /* 5C bytes still to pass through */
    midi_in_t mi;                               /* MIDI running-status parser */
} proto_t;

void proto_init(proto_t *p, proto_reply_fn fn, void *ctx);
void proto_feed(proto_t *p, uint8_t b, uint32_t now_ms);
/* build a frame into out (needs len+4 bytes); returns size */
unsigned proto_build(uint8_t *out, uint8_t cmd, const uint8_t *data, uint8_t len);
#endif
