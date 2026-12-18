/* proto1.h - AV_Banger serial protocol 1.2 (1.0 superset; see docs/PROTOCOL_V1.md).
 * 1.2 adds BASIC text mode and the BREAK hello on the UART (src/avbmode.h); the byte protocol is 1.1.
 *
 * Designed for CoCo 1/2/3 bit-banger serial at <= 38400 baud:
 *  - 80-FF        one-byte sfx trigger (sfx 0-127, auto voice, default volume)
 *  - 01-7D        short commands, fixed or self-describing length, no reply
 *  - 7E           framed packet: 7E LEN CMD DATA[LEN] CHK,
 *                 (LEN + CMD + DATA... + CHK) & 0xFF == 0. Queries reply with
 *                 the same frame layout and the same CMD.
 *  - framed form of any short command: CMD = 0x80 | opcode, DATA = its args
 *  - 00 NOP, 7F reserved (ignored)
 * Every link (UART, each socket client) has its own parser state. */
#ifndef PROTO1_H
#define PROTO1_H
#include <stdint.h>
#include "midi.h"
#ifdef __cplusplus
extern "C" {
#endif
#define P1_VERSION_MAJ 1
#define P1_VERSION_MIN 4   /* 1.1: new chip formats/caps; 1.2: BASIC text mode + hello on the UART; 1.3: outputs */
#define P1_SYNC 0x7E

/* ---- short commands ---- */
#define S1_NOP        0x00
#define S1_SFX        0x01  /* s */
#define S1_SFXX       0x02  /* v s vol f   f: b0 loop, b1 protect, b2 notify end */
#define S1_STOPV      0x03  /* v (FF = all sfx) */
#define S1_VVOL       0x04  /* v vol */
#define S1_POOL       0x05  /* n */
#define S1_SFXDEF     0x06  /* vol (default for 01 / 80-FF) */
#define S1_SFXVOL     0x07  /* s vol */
#define S1_BUSVOL     0x08  /* bus vol: 0 master 1 stream 2 song 3 MIDI 4 chip 5 live chips */
#define S1_DUCK       0x09  /* lvl t   (FF = unduck) */
#define S1_STOPALL    0x0A  /* everything + unduck */
#define S1_PAUSEALL   0x0B
#define S1_RESUMEALL  0x0C
#define S1_CHIP       0x10  /* n f       chip tune n (1-255), f b0 loop */
#define S1_CHIPSUB    0x11  /* n s f     with subtune s (1-based, 0 default) */
#define S1_CHIPSTOP   0x12  /* t         fade t/10 s */
#define S1_CHIPPAUSE  0x13
#define S1_CHIPRESUME 0x14
#define S1_CHIPSWITCH 0x15  /* n s f t   fade current out over t/10 s, then n */
#define S1_CHIPSELSUB 0x16  /* s         restart current tune at subtune s */
#define S1_CHIPTEMPO  0x17  /* pct */
#define S1_SONG       0x18  /* n f */
#define S1_SONGSTOP   0x19  /* t */
#define S1_SONGPAUSE  0x1A
#define S1_SONGRESUME 0x1B
#define S1_SONGSWITCH 0x1C  /* n f t */
#define S1_SONGTEMPO  0x1D  /* pct */
#define S1_STREAM     0x20  /* t f */
#define S1_STREAMSTOP 0x21
#define S1_STREAMPAUSE 0x22
#define S1_STREAMRESUME 0x23
#define S1_MIDI       0x28  /* n bytes... */
#define S1_MIDIPANIC  0x29
#define S1_MIDIMODE   0x2A  /* raw MIDI until F5 */
#define S1_LCATTACH   0x30  /* slot type */
#define S1_LCREGS     0x31  /* slot n (reg val)*n   port 0 */
#define S1_LCDATA     0x32  /* slot n data*n        SN76489 data bytes */
#define S1_LCREGS1    0x33  /* slot n (reg val)*n   port 1 (OPL3 high bank; Sega PSG: val = GG stereo) */
#define S1_LCVOL      0x34  /* slot vol pan */
#define S1_LCRESET    0x35  /* slot */
#define S1_LCTICK     0x36  /* frame tick (tick mode) */
#define S1_LCW        0x37  /* reg val      to the selected slot (port 0) */
#define S1_LCSEL      0x38  /* slot         select slot for 37 / 39 */
#define S1_LCD        0x39  /* data         SN76489 data byte to the selected slot */
/* 1.3: outputs (0 = -D device, 1-4 USB sockets, 8 HDMI; FF = all present), pan, speakers, routing */
#define S1_VPAN       0x0D  /* v pan                    00 left, 80 centre, FF right (equal power) */
#define S1_SFXAT      0x0E  /* s vol pan out            sfx on an auto voice, panned, on an output */
#define S1_OUTVOL     0x0F  /* out lvol rvol            output left / right volume */
#define S1_VOUT       0x3A  /* v out                    move a voice to an output */
#define S1_ROUTE      0x3B  /* bus out                  bus 1 stream 2 songs 3 live MIDI 4 chip 5 live chips (0 = all); out FF = all wired */
#define S1_ROUTEM     0x24  /* bus maskH maskL          1.4 multi-route: bits 0-8 = outputs 0-8, 8000 = all wired (CAPS2 0040) */
#define S1_BUSPLACE   0x25  /* bus mode pos             1.4 bus placement (CAPS2 0080): mode 0 front, 1 room angle, 2 speaker, 3 speaker mask */
#define S1_SEEK       0x26  /* bus mode pH pM pL        1.4 seek (CAPS2 0100): bus 1 stream, 2 songs; mode 0 = ms (24 bit),
                                                      1 = hundredths of a percent of the length (0-10000) */
#define S1_PLAYAT     0x27  /* bus nH nL f mode pH pM pL 1.4 start a stream track (bus 1) / song (bus 2, n <= 255) at a
                                                      position (mode as 26), f b0 loop (CAPS2 0100) */
#define S1_SFXSPK     0x3C  /* s vol spk out            sfx on ONE speaker (0 FL 1 FR 2 LFE 3 FC 4 SL 5 SR 6 BL 7 BR) */
#define S1_SFXROOM    0x3D  /* s vol angle out          sfx at a room angle (00 front, 40 right, 80 back, C0 left) */
#define S1_SPKVOL     0x3E  /* out spk vol              one speaker's volume */
#define S1_VROOM      0x3F  /* v angle                  move a voice to a room angle */

/* ---- framed commands (7E LEN CMD ... CHK) ---- */
#define F1_VERSION    0x01  /* -> maj min capsH capsL */
#define F1_STATUS     0x02  /* -> voicesH voicesL stream song chip duck events flags */
#define F1_CHIPSTAT   0x03  /* -> state tuneH tuneL sub subs fmt posH posM posL order row */
#define F1_EVENTS     0x04  /* [max] -> count, count x (type a b c) */
#define F1_SONGSTAT   0x05  /* -> state song vol tempo posH posM posL */
#define F1_STREAMSTAT 0x06  /* -> state trkH trkL vol countH countL */
#define F1_CHIPINFO   0x07  /* nH nL -> fmt subs len title[len] */
#define F1_COUNTS     0x08  /* -> sfxH sfxL songs chipH chipL trkH trkL */
#define F1_MIDISTAT   0x09  /* -> flags voices evH evM evL peakH peakL vol */
#define F1_LIVESTAT   0x0A  /* -> type0 type1 type2 type3 writesH writesM writesL overflows */
#define F1_PING       0x0B  /* data -> same data */
#define F1_OUTPUTS    0x0C  /* 1.3: -> 9 bytes, channels of outputs 0-8 (0 = absent) */
#define F1_CAPS2      0x0D
#define F1_VIDEOINFO  0x0E
#define F1_SPRINFO    0x0F
#define F1_ROUTES     0x10  /* 1.4 multi-route: -> 10 bytes, route mask (H L) of buses 1-5 (CAPS2 0040) */
#define CAPS2_ROUTEM  0x0040 /* CAPS2 bit: short 24 and frame 10 */
#define F1_PLACES     0x11  /* 1.4 bus placement: -> 10 bytes, mode pos of buses 1-5 (CAPS2 0080) */
#define CAPS2_PLACE   0x0080 /* CAPS2 bit: short 25 and frame 11 */
#define F1_POSITION   0x12  /* 1.4 bus -> bus state posB3..B0 totalB3..B0 (ms, big endian; 0 total = unknown) (CAPS2 0100) */
#define CAPS2_SEEK    0x0100 /* CAPS2 bit: shorts 26, 27 and frame 12 */
#define F1_SPRASK     0x13  /* 1.4 sprite question: kind n pH pL -> w0H w0L w1H w1L w2H w2L w3H w3L (signed words;
                               w0 = 8000 = no renderer / no answer). kind 0 WHERE n -> x y frame flags,
                               1 HIT n,p -> touch box, 2 HIT n (any) -> first count last, 3 HITTILE n,p -> hit tile col row,
                               4 TILEAT n -> tile col row (CAPS2 0200; also BASIC WHERE/HIT/HITTILE/TILEAT) */
#define CAPS2_SPRASK  0x0200 /* CAPS2 bit: frame 13, live SPRINFO (0F), BASIC replies on the printer line */
#define CAPS2_PATHFX  0x0400 /* CAPS2 bit: 40 0B TINT (new length 4), PATHDEF 41 len 83, SPRPATH 40 14, SPRSTOP 40 20, FADE 40 05 live */
#define P1_ASK_MS     100    /* longest wait for the renderer's answer */
#define F1_BUSPAN     0x14  /* 1.4 bus pan: bus pan (bus 1-6, 0 = all; 00 left, 80 centre, FF right), no reply (CAPS2 0800) */
#define F1_SFXWAIT    0x15  /* 1.4 [s] -> once loops any s: playing one-shot / looping voices of sfx s; no data = any sfx (any = 1) (CAPS2 0800).
                             * In BASIC (WAIT SFX) the reply is not sent: the printer line stays BUSY until once = 0 */
#define CAPS2_SOUND   0x0800 /* CAPS2 bit: frames 14 and 15, 08 bus 6 (sfx), BASIC short words, VOL bus,v, BUSPAN, VOICEVOL, WAIT SFX */
/* 1.4 SAVE / LOAD (CAPS2 1000): small named blobs on the Pi's persistent storage (src/store.h).
 * name = 1-8 letters/digits; a blob is 0-4096 bytes; at most 64 names. status: 0 ok, 1 bad name,
 * 2 too big, 3 store full, 4 storage error, 5 not saved (no such name) */
#define F1_SAVE       0x16  /* off nlen name[nlen] data[k] -> status 00 sizeH sizeL freeH freeL 00 00 (four words: status size free 0).
                             * off 0: the blob becomes data (k = 0 deletes it); off > 0: bytes off.. replaced, the rest kept */
#define F1_LOAD       0x17  /* off cnt nlen name[nlen] -> status size data[cnt] (cnt 0-240; bytes past the end are 0) */
#define F1_LOADW      0x18  /* word nlen name[nlen] -> w0H w0L .. w3H w3L: words word..word+3 of the blob (big endian,
                             * signed; past the end or no such name: 8000). BASIC LOAD; the AVBRX helper reads it */
#define CAPS2_SAVE    0x1000 /* CAPS2 bit: frames 16, 17, 18; BASIC SAVE / LOAD */
/* 1.4 SAY (CAPS2 2000, set only when the Pi has a speech program): text to speech as sfx 255 */
#define F1_SAY        0x19  /* text[1-200] (printable ASCII), no reply. Spoken at the 06 sfx volume on an auto voice */
#define CAPS2_SAY     0x2000 /* CAPS2 bit: frame 19 works (a speech program was found) */
#define F1_JOY        0x1A  /* n [part] -> 8 bytes, four signed words of USB gamepad n (0-3): part 0 x y buttons dpad, 1 rx ry lt rt,
                                2 pads-count 0 0 0; no pad n = 8000 0 0 0 (CAPS2 8000). BASIC JOY n[,part].
                                REV-13: n 3 speed (3 data bytes, part must be 3) -> dx dy (steps -speed..speed, default 8), presses since the
                                last such question, buttons held. BASIC JOY n,3[,speed] */
#define CAPS2_JOY     0x8000 /* CAPS2 bit: frame 1A (USB gamepads; answers 8000 while none is plugged in) */
#define F1_GRAB       0x1B  /* (no data) -> status number files free (four signed words): the renderer saves the current frame as
                                GRABnnnn.PNG (/sbdata/grab; --grab DIR); status 0 saved, 3 full (AVB_GRAB_MAX files, default 100),
                                4 can't write; 8000 = no renderer / no answer in 1.5 s (CAPS2 4000). BASIC GRAB */
#define P1_GRAB_MS    1500
#define CAPS2_XFORM   0x4000 /* CAPS2 bit: sprite scale / rotation 41 03 84 n s, 41 03 85 n a (BASIC SCALE / ROTATE); HIT etc. honour them */
/* REV-8 per-game folders and high scores (CAPS3 0001; src/store.h). CAPS2 is full, so frame 1E asks for CAPS3. */
#define F1_GAME       0x1C  /* name[0-8] -> status names free hiscores (four words). name = 1-8 letters/digits selects the
                             * folder GAMES/NAME (/sbdata/games/NAME) for SAVE / LOAD / HISCORE; no name = the default
                             * folder (/sbdata/save). Bad name: status 1, game unchanged. BASIC GAME 'NAME' / GM */
#define F1_HISCORE    0x1D  /* kind ...: the current game's top-10 table (DIR/HISCORE.TXT)
                             *  00 i              -> 32 bytes, 16 words: score/10000, score MOD 10000, length, ch1..ch10
                             *                       (0 past the end), i, entries, status (0 ok, 5 no entry i: all else 0)
                             *  01 s3 s2 s1 s0 nm -> place entries status 0 (place 1-10, 0 = not in the table; score
                             *                       0-99999999 big endian; name 1-10 printable, longer is cut; status
                             *                       1 bad name, 2 score too big, 4 storage error)
                             *  02                -> 0 0 status 0 (table cleared)
                             * BASIC HISCORE 'NAME',score / HISCORE i / HISCORE CLEAR (HS); AVBRX reads up to 16 words */
#define F1_CAPS3      0x1E  /* -> capsH capsL. An older Pi does not answer: treat as 0000 */
#define CAPS3_GAME    0x0001 /* CAPS3 bit: frames 1C, 1D; SAVE / LOAD scoped to the game folder */
#define F1_CLOCK      0x1F  /* kind: 00 CLOCK, 01 DATE, 02 TIME. Reply is signed big-endian words
                             * from localtime_r (the Pi's local zone):
                             *  00 -> 16 bytes, 8 words: year month day weekday(0=Sun) hour(0-23)
                             *         minute second tz-minutes-from-UTC (EST -300, EDT -240)
                             *  01 -> 8 bytes, 4 words: year month day weekday
                             *  02 -> 8 bytes, 4 words: hour minute second weekday
                             * Other lengths / kinds: no reply. BASIC CLOCK / DATE / TIME (CK / DT / TM) */
#define CAPS3_CLOCK   0x0002 /* CAPS3 bit: frame 1F (wall clock) */
#define F1_FILES      0x29  /* file cabinet (CAPS3 0004): DIR, LOADS, KILL, 16-bit-offset SAVE.
                             *  00 i                 -> i 0: 8 bytes status names free 0 (DIR summary).
                             *                          i 1-64: 32 bytes, 16 words: size, length L,
                             *                          ch1..ch8, i, names, free, 0, 0, status
                             *                          (0 ok, 5 no entry i: L=0, size=0). Names A-Z then 0-9.
                             *  01 nlen name [offH offL] -> 32 bytes: status, total length, 14 bytes from off
                             *                          (0 past the end). off default 0. LOADS 'NAME'[,i]
                             *  02 nlen name         -> 8 bytes status 0 names-free 0 (KILL, same as empty SAVE)
                             *  03 offH offL nlen name data[k] -> 8 bytes status size free 0 (SAVE at a
                             *                          16-bit offset; same rules as frame 16). Used for
                             *                          blobs past the 1-byte off of frame 16.
                             * Other lengths / kinds: no reply. BASIC DIR / DIR i (DR), KILL (KL),
                             * LOADS (LS), SAVE 'NAME','text' (frame 16), SAVE 'NAME',@off,... */
#define CAPS3_FILES   0x0004 /* CAPS3 bit: frame 29 (DIR / LOADS / KILL / 4 KB blobs) */
#define F1_PAIR       0x2A  /* Bluetooth PAIR (CAPS3 0008): kind 00 start/status; kind 01 i list; kind 02 i forget;
                             * kind 03 YES; kind 04 NO; kind 05 p3..p0 (32-bit PIN 0-999999). Statuses 6-9 = passkey / confirm / host PIN / failed. */
#define CAPS3_PAIR    0x0008 /* CAPS3 bit: frame 2A (PAIR / PAIR i / PAIR FORGET i) */
#define F1_SFXLIB     0x2B  /* named sound-effect library (CAPS3 0010): kind 00 summary; kind 01 i list;
                             * kind 02 nlen name [vol [pan [out]]] play by name; kind 03 nlen name wait
                             * (same hold as frame 15). Names are resolved from the in-memory table
                             * (shared bank at start, game bank on GAME). No disk I/O at play time. */
#define CAPS3_SFXLIB  0x0010 /* CAPS3 bit: frame 2B (SFX 'NAME' / WAIT SFX 'NAME' / SOUNDS) */
#define F1_HID        0x2E  /* Bluetooth HID (CAPS3 0020): KEY and MOUSE. Do not use 2C/2D (115200 handshake).
                             *  00                -> 8 bytes: key (CoCo ASCII, 0 if empty), remaining, modifiers, flags
                             *  01                -> 8 bytes: mouse x y 0-255 (clamped) buttons flags    (BASIC MOUSE)
                             *  02                -> 8 bytes: mouse x y 0-63 buttons flags               (BASIC MOUSE 0)
                             *  03                -> recenter to the middle (128,128 = 32,32), clear deltas, reply the new
                             *                       0-255 position + buttons like kind 01                (BASIC MOUSE 1)
                             *  04                -> 8 bytes: dx dy since the last kind 04 (signed, then cleared), buttons flags
                             *                                                                           (BASIC MOUSE 2)
                             * Kinds 01-04 were renumbered on 1 Dec 2026 (before 1: 01 = 0-63, 02 = deltas, 03 = recenter);
                             * kind 00 (KEY) is unchanged. Same 4-word reply for every mouse kind.
 * flags (word 3, REV-21 1 Dec 2026, was 0): bit 0 a keyboard is connected, bit 1 a mouse is connected
 * (USB / Bluetooth only; a keyboard+mouse node without LEDs counts as a mouse; see hidin.h).
                             * Other lengths / kinds: no reply. BASIC KEY (KY), MOUSE / MOUSE 0 / MOUSE 1 / MOUSE 2 (MS). */
#define CAPS3_HID     0x0020 /* CAPS3 bit: frame 2E (KEY / MOUSE) */
#define F1_REMOTE     0x2F  /* BLE remote buttons (CAPS3 0040): no data -> 8 bytes:
                             * linux KEY_* code (0 if empty), remaining, 0, connected remotes.
                             * Presses only; queue 32, drop oldest. BASIC REMOTE (RM). */
#define CAPS3_REMOTE  0x0040 /* CAPS3 bit: frame 2F (REMOTE / RM) */
#define F1_PRINTER    0x30  /* Line Printer VII (CAPS3 0080): no data -> 32 bytes, 16 words:
                             * status (0 ok, 1 no job yet, 2 PDF failed), pages, pdf-size high,
                             * pdf-size low, then 16 bytes of name (0-padded), flags
                             * (bit 0 = .prn kept, bit 1 = debug on), then zeros.
                             * BASIC PRINTER JOB / LP JOB. */
#define CAPS3_PRINTER 0x0080 /* CAPS3 bit: frame 30 (PRINTER / LP capture and PRINTER JOB) */
#define F1_PIC        0x31  /* GET/PUT pictures (CAPS3 0100): kind 00 summary (8 bytes: 0 names free 0);
                             * kind 01 i list (32 bytes, 16 words: w h nlen ch1..ch8 i names free from-game status);
                             * kind 02 nlen name x1 y1 x2 y2 (GET, 8 bytes: status width height free);
                             * kind 03 nlen name (KILPIC, 8 bytes: status names free 0).
                             * Status 0 ok, 1 bad name, 2 bad rectangle, 3 full (32), 4 can't write,
                             * 5 not found, 8000 no renderer / timeout. BASIC GET / IMAGES / KILPIC.
                             * PUT / PAINT / DRAW / PSET / PRESET / SPRITE n,x,y,'NAME' are video bytes
                             * (41 86/87/88/89, 40 5A/5B). Do not use 2C/2D. Short 0x31 is still LCREGS. */
#define CAPS3_PIC     0x0100 /* CAPS3 bit: frame 31 and the GET/PUT/PAINT/DRAW/SPRPIC video commands */
#define P1_GET_MS     1500
#define F1_SOUNDFONT  0x32  /* song / live-MIDI bank (CAPS3 0200). Answers are 16-bit big-endian words.
                             * kind 00 (SOUNDFONT / SOUNDFONTS) -> 32 bytes: number (0 = start-up bank not in
                             *   banks.txt), state (0 ready, 1 loading, 2 failed: the previous bank is back), count,
                             *   name length L, 8 name chars, size MB, gain x100, switches since start, default (the
                             *   banks.txt line default.txt names, 0 = none: the -G bank).
                             * kind 01 i (SOUNDFONTS i, 1-16) -> 32 bytes: i, present (file there), size MB, L,
                             *   8 name chars, count, current (1 = in use), gain x100, status (0 ok, 5 no entry).
                             * kind 02 n (SOUNDFONT n, 0 = start-up bank) / kind 03 nlen name (SOUNDFONT 'NAME')
                             *   -> 8 bytes: status (0 started / already in use, 1 bad name, 5 no such bank,
                             *   6 file missing, 7 busy: a switch is still loading), n (kind 03: 0), count, state.
                             * kind 04 n (SOUNDFONT DEFAULT n) -> 8 bytes: status (0 ok, 5 no entry, 6 file missing
                             *   or default.txt not writable), n, count, default. Writes soundfonts/default.txt
                             *   (n 0 removes it) for the NEXT start; the bank in use does not change.
                             * A switch stops the song and silences live MIDI until the new bank is in (seconds
                             * for a big bank): poll kind 00 until state 0. SOUNDFONT n is not saved: a restart = start-up bank.
                             * Do not use 2C/2D. Short 0x32 is still LCDATA (framed B2). */
#define CAPS3_SOUNDFONT 0x0200 /* CAPS3 bit: frame 32 (SOUNDFONT / SOUNDFONTS) */
/* Optional fast PRINT #-2 transport. 2C/2D retain their existing meanings. */
#define F1_FASTPRINT  0x33
#define F1_MOVIE      0x35  /* sub: 0 play, 1 stop, 2 pause, 3 resume, 4 seek, 5 skip, 6 vol, 7 speed, 8 stat */
#define F1_PLAY       0x36  /* compact PLAY body, no standalone reply */
#define F1_SOUND      0x37
#define F1_CONTROL    0x38  /* physical serial session controls, see docs/NATIVE_CONTROL.md */
#define CAPS3_CONTROL 0x4000
#define CAPS3_SOUND   0x2000
#define CAPS3_PLAY    0x1000
#define CAPS3_FASTPRINT 0x0400
#define CAPS3_MINIMAP   0x0800 /* video 41 E2/E3 and bank minimap */
#define FP_LINE_MAX 96
#define F1_CUE        0x20  /* id kind ...: kind 0 chip ms (H M L), 1 chip order row, 2 song ms (H M L) */
#define F1_CUECLEAR   0x21
#define F1_EVMASK     0x22  /* maskH maskL */
#define F1_LCCLOCK    0x23  /* slot type hz(4 bytes, big endian): attach with clock */
#define F1_TICKRATE   0x24  /* centi-Hz H L (0 = off) */
#define F1_LATENCY    0x25  /* ms H L */
#define F1_MONO       0x26  /* 0/1 */
#define F1_CHIP16     0x27  /* nH nL sub flags (b0 loop) */
#define F1_STREAM16   0x28  /* tH tL flags */
#define F1_SHORT      0x80  /* 0x80|op: any short command, checksummed */

typedef void (*proto1_reply_fn)(void *ctx, const uint8_t *buf, unsigned len);
typedef struct {
    int st;
    uint8_t len, cmd, idx, sum;
    uint8_t data[256];
    uint8_t op, need, have, args[8];
    uint8_t video[256];
    unsigned video_used;
    uint16_t vleft;              /* variable-length body bytes still expected */
    uint8_t vslot, vport, vreg, vhalf, sel;
    uint8_t svol;
    uint32_t last_ms;
    uint32_t good, bad, shorts;
    uint32_t stopall;            /* 1.2: count of executed 0A (stop all) */
    /* Set only on a negotiating physical UART, never on control socket clients. */
    void (*link_rate)(void *ctx, const uint8_t *data, unsigned count);
    void (*link_legacy)(void *ctx, const uint8_t *data, unsigned count); /* frame33 sub5/7: CoCo1/2 */
    int (*link_exit)(void *ctx); /* physical UART only: acknowledge before rate reset */
    uint8_t uart_controls; /* true only while parsing a base-rate UART byte */
    proto1_reply_fn reply; void *ctx;
    /* One completed text line per request, last response cached for safe retries. */
    uint8_t fp_valid, fp_seq, fp_status, fp_cmd, fp_n, fp_len;
    uint8_t fp_data[32], fp_line[FP_LINE_MAX];
    int fp_wait;                 /* -2 none, -1 any SFX, otherwise slot */
    uint32_t fp_wait_start;
    midi_in_t mi;
} proto1_t;

void     proto1_init(proto1_t *p, proto1_reply_fn fn, void *ctx);
unsigned proto1_feed_uart(proto1_t *p, uint8_t b, uint32_t now_ms);
void     proto1_feed(proto1_t *p, uint8_t b, uint32_t now_ms);
/* UART mirror session: ignore unframed bytes, including after a packet timeout. */
void     proto1_feed_framed(proto1_t *p, uint8_t b, uint32_t now_ms);
int      proto1_at_boundary(const proto1_t *p, uint32_t now);
void     proto1_reset(proto1_t *p);          /* drop a half-received command (state only) */
void     proto1_set_caps_extra(unsigned caps); /* daemon: extra VERSION caps (CAP_BASIC) */
unsigned proto1_build(uint8_t *out, uint8_t cmd, const uint8_t *data, uint8_t len);
/* hooks set by the daemon (song/stream user-stop marking for events) */
void     proto1_note_user_stop(int bus);
int      proto1_take_user_stop(int bus);
/* song-time cues (handled by the daemon's monitor) */
int      proto1_song_cue(uint8_t id, uint32_t ms);
void     proto1_monitor_tick(void);   /* call every ~5 ms: song/stream events and song cues */
void     proto1_set_rate(uint32_t rate);
void     proto1_power_hook(int (*fn)(int reboot)); /* daemon: schedule safe Pi poweroff/reboot */
#ifdef __cplusplus
}
#endif
#endif
