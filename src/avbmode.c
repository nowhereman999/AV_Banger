/* avbmode.c - AV_Banger 1.2/1.3 serial link modes: AUTO / DETECT / FAST / BASIC / DY (see avbmode.h).
 * GPL-2.0-or-later. */
#include "avbmode.h"
#include "play_score.h"
#include "modem_rates.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define Q_MS        25    /* DETECT ends after this much quiet ... */
#define DET_MAX_MS  120   /* ... or after this long */
#define AVBM_R1_BAD   3   /* REV-16 sticky speed: this many bad bytes in one burst = another speed */
#define AVBM_R2_MS    10000 /* ... or two small bad bursts this close together (no good line between) */
#define AVBM_REDETECT_MS 15000 /* ... then the USB windows (old speed first) for at most this long */
#define HOLD_QUIET  3     /* AUTO: clean bytes wait this long for a following framing error */
#define HOLD_MAX    20
#define FRAME_GAP_MS 200   /* match proto1 inter-byte timeout */
#define PULSE_QUIET 20    /* AUTO: no READY pulse within this long of received data */
/* 1.3 CoCoMp3. A CoCo bit-banging DY frames at 9600 shows up at 38400 as a run of framing errors
 * with non-zero data or clean 0x80/0xF8-type bytes, >= 8 events for a 4-byte query (usually read in
 * one go); one BASIC character at 9600 gives <= 3 events and BASIC at 600 gives zero-data BREAKs only. */
#define DY_MIN_EVENTS 6
#define DY_Q_MS       8   /* DETECT: quiet that ends a binary burst (the test library retries a query ~31 ms later) */
#define DY_GRACE_MS   300 /* DY: framing errors this soon after entering are leftovers, not another speed */
#define FR_GAP_MS     100 /* DY frame: a longer gap between bytes drops the partial frame */
#define DY_BAUD       9600

/* ------------------------------------------------------------------ BASIC text */
enum { K_HELLO, K_RESET, K_STOPSONG, K_STOPSFX, K_STOP, K_PAUSE, K_RESUME, K_SONG, K_LOOP, K_SFX, K_VOL,
       K_PAN, K_OUTVOL, K_OUT, K_ROUTE, K_SPKVOL, K_SPK, K_ROOM, K_ANGLE,
       K_BUSFRONT, K_BUSFILL, K_BUSROOM, K_BUSSPK, K_MUSIC, K_STOPMUSIC, K_SEEK, K_CHIP, K_STOPCHIP,
       K_BUSPAN, K_VOICEVOL, K_WAITSFX, K_BAUD, K_MODEM };
/* argument limits: O = output 0-8 or 255 (all), or BT (= 5, Bluetooth); D = degrees 0-360 */
#define A_O 1000
#define A_D 1001
#define A_P 1002                       /* 1.4 position: seconds (45, 12.5), m:ss / h:mm:ss (2:30, 1:02:03.5) or percent (50%, 12.5%) */
#define A_LP 1003                      /* 1.4 MUSIC's 2nd argument: loop 0/1, or already the position (MUSIC 5,2:30) */
#define A_BAUD 1004                    /* REV-17b: MODEM n, 6-digit rate not stored in uint16 lim */
#define A_MAX 10                       /* most arguments (ROUTE bus + 9 outputs) */
static const struct { const char *kw; uint8_t k, amin, amax; uint16_t lim[A_MAX]; } kws[] = {
    { "BASICMODE", K_HELLO, 0, 0, { 0 } }, { "STOPSONG", K_STOPSONG, 0, 0, { 0 } },
    /* 1.4: music-folder track on the stream (bus 1): MUSIC n[,loop], STOP MUSIC (before "M" and "STOP") */
    { "STOPMUSIC", K_STOPMUSIC, 0, 0, { 0 } },
    /* 1.4: chip-folder tune on bus 4: CHIP n[,loop], STOP CHIP / CHIP 0 (before "STOP") */
    { "STOPCHIP", K_STOPCHIP, 0, 0, { 0 } }, { "CHIP", K_CHIP, 1, 2, { 255, 1 } }, { "MUSIC", K_MUSIC, 1, 3, { 9999, A_LP, A_P } }, { "STOPSFX", K_STOPSFX, 0, 0, { 0 } },
    { "RESUME", K_RESUME, 0, 0, { 0 } }, { "RESET", K_RESET, 0, 0, { 0 } }, { "PAUSE", K_PAUSE, 0, 0, { 0 } },
    { "SONG", K_SONG, 1, 2, { 255, A_P } }, { "LOOP", K_LOOP, 1, 2, { 255, A_P } }, { "STOP", K_STOP, 0, 0, { 0 } },
    { "SEEK", K_SEEK, 2, 2, { 5, A_P } },                               /* 1.4 SEEK bus,pos (before "S") */
    /* 1.4 bus placement on surround outputs (before the 1.3 words) */
    /* 1.4 sound (CAPS2 0800): bus balance (frame 14), voice volume, WAIT SFX (frame 15) */
    { "BUSPAN", K_BUSPAN, 2, 2, { 6, 255 } }, { "VOICEVOL", K_VOICEVOL, 2, 2, { 15, 255 } }, { "WAITSFX", K_WAITSFX, 0, 1, { 255 } },
    { "BUSFRONT", K_BUSFRONT, 1, 1, { 5 } }, { "BUSFILL", K_BUSFILL, 1, 2, { 5, 1 } },
    { "BUSROOM", K_BUSROOM, 2, 2, { 5, A_D } }, { "BUSSPK", K_BUSSPK, 2, 9, { 5, 7, 7, 7, 7, 7, 7, 7, 7 } },
    /* 1.3 outputs (longest keyword first) */
    { "SPKVOL", K_SPKVOL, 3, 3, { A_O, 7, 255 } }, { "SPK", K_SPK, 3, 4, { 255, 255, 7, A_O } },
    { "OUTVOL", K_OUTVOL, 3, 3, { A_O, 255, 255 } }, { "BAL", K_OUTVOL, 3, 3, { A_O, 255, 255 } },
    /* REV-16: BAUD 600 / BAUD 9600 - the program is about to change its speed (the Pi switches after this line) */
    { "BAUD", K_BAUD, 1, 1, { 9600 } }, { "MODEM", K_MODEM, 0, 1, { A_BAUD } },
    { "OUT", K_OUT, 2, 2, { 255, A_O } }, { "ROUTE", K_ROUTE, 2, A_MAX, { 5, A_O, A_O, A_O, A_O, A_O, A_O, A_O, A_O, A_O } }, { "ROOM", K_ROOM, 3, 4, { 255, 255, A_D, A_O } },
    { "ANGLE", K_ANGLE, 2, 2, { 255, A_D } }, { "PAN", K_PAN, 2, 2, { 255, 255 } },
    { "SFX", K_SFX, 1, 4, { 255, 255, 255, A_O } },
    { "VOL", K_VOL, 1, 2, { 15, 15 } }, { "M", K_SONG, 1, 2, { 255, A_P } }, { "S", K_SFX, 1, 4, { 255, 255, 255, A_O } },
    { "V", K_VOL, 1, 2, { 15, 15 } }, { "L", K_LOOP, 1, 2, { 255, A_P } },
};
/* Parsed outside kws[] / video_words, but still useful as a first typed line. Without this,
 * a USB speed-detect that spends the leading "P" turns "PAIR FORGET 1" into "AIR FORGET 1"
 * and the restore pass finds no keyword, so the line is dropped and the forget never runs. */
static const char *const first_line_extra[] = {
    "PAIR", "KEY", "MOUSE", "REMOTE", "CLOCK", "DATE", "TIME",
    "PRINTER", "LP",
    "GET", "PUT", "PAINT", "DRAW", "PSET", "PRESET", "KILPIC", "IMAGES",
    "SOUNDFONT", "SOUNDFONTS", "MIDI", "PLAY", "STOPPLAY", "SOUND", "STOPSOUND",
    "REBOOT", "POWEROFF",  /* subject to the separate power_loss bound */
};
static int is_sep(char c) { return c == ':' || c == ';' || c == ','; }
static int is_dig(char c) { return c >= '0' && c <= '9'; }
#define BT_OUTPUT 5                     /* 1.3: "BT" in an output argument = output 5 (Bluetooth, -a) */
static int is_bt(const char *s, unsigned i, unsigned n) { return i + 1 < n && s[i] == 'B' && s[i + 1] == 'T'; }
/* 1.4 position: -> 1 with *val in ms (mode 0, at most FFFFFF) or hundredths of a percent (mode 1, at
 * most 10000), *plain = only digits (no : . %) */
static int parse_pos(const char *s, unsigned *i, unsigned n, unsigned *val, int *mode, int *plain)
{
    unsigned j = *i, d = 0; uint64_t tot = 0;
    while (j < n && is_dig(s[j]) && d < 6) { tot = tot * 10 + (unsigned)(s[j] - '0'); j++; d++; }
    if (!d || (j < n && is_dig(s[j]))) return 0;
    int colon = 0;
    while (colon < 2 && j + 2 < n && s[j] == ':' && is_dig(s[j + 1]) && is_dig(s[j + 2]) && !(j + 3 < n && is_dig(s[j + 3]))) {
        unsigned x = (unsigned)(s[j + 1] - '0') * 10 + (unsigned)(s[j + 2] - '0');
        if (x > 59) return 0;
        tot = tot * 60 + x; j += 3; colon++;
    }
    if (j + 1 < n && s[j] == ':' && is_dig(s[j + 1])) return 0;   /* 1:5, 1:60, 1:2:3:4 (no command starts with a digit) */
    unsigned frac = 0, fd = 0;
    if (j + 1 < n && s[j] == '.' && is_dig(s[j + 1])) {
        j++;
        while (j < n && is_dig(s[j])) { if (fd < 3) { frac = frac * 10 + (unsigned)(s[j] - '0'); fd++; } j++; }
    }
    *plain = !colon && !fd;
    if (j < n && s[j] == '%') {
        if (colon) return 0;
        j++; *plain = 0;
        if (fd == 3) frac /= 10; else while (fd < 2) { frac *= 10; fd++; }
        uint64_t v = tot * 100 + frac; *val = (unsigned)(v > 10000 ? 10000 : v); *mode = 1;
    } else {
        while (fd < 3) { frac *= 10; fd++; }
        uint64_t v = tot * 1000 + frac; *val = (unsigned)(v > 0xFFFFFF ? 0xFFFFFF : v); *mode = 0;
    }
    *i = j;
    return 1;
}
static uint8_t deg_byte(unsigned d) { return (uint8_t)(((d % 360) * 256 + 180) / 360); }   /* 0 front, 90 right */

#include "basic_video.inc"

/* 1.4 short words (CAPS2 0800). A letter run outside quotes that is exactly one of these is replaced by
 * the long form before parsing, so "SP 0,10,20,0:MV 0,90,20,30" = "SPRITE 0,10,20,0:MOVE 0,90,20,30".
 * Rules: one or two letters, never a whole long word and never a letter run that a long form already
 * uses as an argument (BT); X? = STOP ? (plain STOP stays STOP); M S V L (SONG SFX VOL LOOP) stay as they were. */
static const struct { const char *a, *w; } aliases[] = {
    /* sprites */
    { "SP", "SPRITE" }, { "FR", "FRAME" }, { "MV", "MOVE" }, { "HD", "HIDE" }, { "SH", "SHOW" }, { "FL", "FLIP" },
    { "PR", "PRIORITY" }, { "AN", "ANIM" }, { "PH", "PATH" }, { "XP", "STOPPATH" },
    /* questions */
    { "WH", "WHERE" }, { "HT", "HIT" }, { "TH", "HITTILE" }, { "TA", "TILEAT" },
    /* map */
    { "MP", "MAP" }, { "SC", "SCROLL" }, { "SV", "SCROLLV" }, { "TL", "TILE" }, { "CA", "CAMERA" },
    /* screen, drawing, text */
    { "RG", "RGB" }, { "PX", "PIXEL" },
    { "MD", "MODE" }, { "BK", "BANK" }, { "IM", "IMAGE" }, { "VR", "VRESET" }, { "CO", "COLOR" }, { "IK", "INK" },
    { "TX", "TEXT" }, { "PT", "PRINT" }, { "NM", "NUM" }, { "NA", "NUMADD" }, { "BR", "BAR" }, { "BG", "BEGIN" },
    { "CM", "COMMIT" }, { "FI", "FADEIN" }, { "FO", "FADEOUT" }, { "TI", "TINT" }, { "TO", "TINTOFF" },
    /* sound */
    { "MU", "MUSIC" }, { "CH", "CHIP" }, { "PN", "PAN" }, { "BP", "BUSPAN" }, { "VC", "VOICEVOL" }, { "WS", "WAITSFX" },
    { "XS", "STOPSFX" }, { "XM", "STOPMUSIC" }, { "XC", "STOPCHIP" }, { "XG", "STOPSONG" },
    /* 1.4 save / speech (CAPS2 1000 / 2000) */
    { "SA", "SAVE" }, { "LD", "LOAD" }, { "SY", "SAY" },
    /* file cabinet (CAPS3 0004): DR / KL / LS are two letters, so they expand here */
    { "DR", "DIR" }, { "KL", "KILL" }, { "LS", "LOADS" },
    /* 1.4 big / turned sprites (CAPS2 4000) */
    { "SZ", "SCALE" }, { "RT", "ROTATE" },
    /* 1.4 gamepads (CAPS2 8000) */
    { "JY", "JOY" },
    /* REV-16 link speed */
    { "BD", "BAUD" },
    { "GB", "GRAB" },
    /* REV-8 game folder and high scores (CAPS3 0001) */
    { "GM", "GAME" }, { "HS", "HISCORE" },
    /* wall clock (CAPS3 0002); TI is already TINT, so TIME uses TM */
    { "DT", "DATE" }, { "TM", "TIME" }, { "CK", "CLOCK" },
    /* named sound-effect library (CAPS3 0010); S / SFX / WS already exist */
    { "SN", "SOUNDS" },
    /* Bluetooth HID (CAPS3 0020): KEY / MOUSE. IK is already INK. */
    { "KY", "KEY" }, { "MS", "MOUSE" },
    /* BLE remote buttons (CAPS3 0040); RM is not a long word (ROOM is). */
    { "RM", "REMOTE" },
    /* Line Printer VII (CAPS3 0080); L is already LOOP, so LP expands here. */
    { "LP", "PRINTER" },
    /* GET/PUT pictures (CAPS3 0100); DR is DIR, PT is PRINT, IM is IMAGE, PR is PRIORITY. */
    { "GT", "GET" }, { "PU", "PUT" }, { "DW", "DRAW" }, { "PI", "PAINT" },
    { "KP", "KILPIC" }, { "PS", "PSET" }, { "RS", "PRESET" },
    /* song / live-MIDI bank (CAPS3 0200); BK is already the video BANK */
    { "SF", "SOUNDFONT" },
};

static int is_up(char c) { return c >= 'A' && c <= 'Z'; }
/* s (normalised: no spaces, upper case outside quotes) -> d with the short words spelled out */
static unsigned expand_aliases(const char *s, unsigned n, char *d, unsigned dmax)
{
    unsigned i = 0, o = 0; int quoted = 0;
    while (i < n && o + 1 < dmax) {
        if (s[i] == 39) quoted = !quoted;
        if (quoted || !is_up(s[i])) { d[o++] = s[i++]; continue; }
        unsigned j = i; while (j < n && is_up(s[j])) j++;
        const char *w = NULL;
        if (j - i <= 2)
            for (unsigned k = 0; k < sizeof aliases / sizeof aliases[0]; k++)
                if (strlen(aliases[k].a) == j - i && !strncmp(s + i, aliases[k].a, j - i)) { w = aliases[k].w; break; }
        if (w) { size_t L = strlen(w); if (o + L >= dmax) break; memcpy(d + o, w, L); o += (unsigned)L; i = j; }
        else while (i < j && o + 1 < dmax) d[o++] = s[i++];
    }
    d[o] = 0;
    return o;
}

/* 1.4 SAVE 'NAME',n,... / LOAD 'NAME'[,i] / SAY 'text' (CAPS2 1000 / 2000): words with a quoted string.
 * File cabinet (CAPS3 0004): SAVE 'NAME','text', SAVE 'NAME',@off,... / LOADS 'NAME'[,i] / KILL 'NAME'.
 * -> bytes written (a protocol frame), -1 = bad (skip it), 0 = not one of these. NAME = 1-8 letters/digits;
 * numbers -32768..65535 (stored as 16-bit words, high byte first); SAY's text may run to the end of the
 * line without its closing quote, so "SAY '";S$ works. */
#define SAVE_WORDS_MAX 120
#define FILES_OFF_MAX  4096
static int frame_out(uint8_t *out, unsigned outmax, uint8_t cmd, const uint8_t *d, unsigned n)
{
    if (n > 255 || n + 4 > outmax) return -1;
    unsigned sum = n + cmd;
    out[0] = 0x7E; out[1] = (uint8_t)n; out[2] = cmd;
    for (unsigned k = 0; k < n; k++) { out[3 + k] = d[k]; sum += d[k]; }
    out[3 + n] = (uint8_t)(-sum);
    return (int)n + 4;
}
static int str_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor; int k;
    if (!strncmp(s + i, "LOADS", 5)) { k = 3; i += 5; }
    else if (!strncmp(s + i, "KILL", 4)) { k = 4; i += 4; }
    else if (!strncmp(s + i, "SAVE", 4)) { k = 0; i += 4; }
    else if (!strncmp(s + i, "LOAD", 4)) { k = 1; i += 4; }
    else if (!strncmp(s + i, "SAY", 3)) { k = 2; i += 3; }
    else return 0;
    uint8_t d[260]; unsigned dn = 0;
    if (i >= n || s[i] != 39) goto bad;
    i++;
    if (k == 2) {                                                   /* SAY 'text' */
        while (i < n && s[i] != 39 && dn < 200) d[dn++] = (uint8_t)s[i++];
        if (i < n && s[i] != 39) goto bad;                          /* longer than 200 */
        if (i < n) i++;
        if (i < n && !is_sep(s[i])) goto bad;
        int any = 0; for (unsigned j = 0; j < dn; j++) any |= d[j] != ' ';
        if (!any) goto bad;
        *cursor = i;
        return frame_out(out, outmax, 0x19, d, dn);
    }
    unsigned ns = i;
    while (i < n && s[i] != 39) i++;
    unsigned nl = i - ns;
    if (i >= n || nl < 1 || nl > 8) goto bad;
    uint8_t name[8];
    for (unsigned j = 0; j < nl; j++) {
        char c = s[ns + j]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!((c >= 'A' && c <= 'Z') || is_dig(c))) goto bad;
        name[j] = (uint8_t)c;
    }
    i++;
    if (k == 4) {                                                   /* KILL 'NAME' */
        if (i < n && !is_sep(s[i])) goto bad;
        if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) goto bad;
        *cursor = i;
        d[0] = 2; d[1] = (uint8_t)nl; memcpy(d + 2, name, nl);
        return frame_out(out, outmax, 0x29, d, 2 + nl);
    }
    if (k == 3) {                                                   /* LOADS 'NAME'[,i] */
        unsigned off = 0;
        if (i + 1 < n && s[i] == ',' && is_dig(s[i + 1])) {
            i++; unsigned v = 0, digits = 0;
            while (i < n && is_dig(s[i]) && digits < 5) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
            if ((i < n && is_dig(s[i])) || v > FILES_OFF_MAX) goto bad;
            off = v;
        }
        if (i < n && !is_sep(s[i])) goto bad;
        if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) goto bad;
        *cursor = i;
        d[0] = 1; d[1] = (uint8_t)nl; memcpy(d + 2, name, nl);
        d[2 + nl] = (uint8_t)(off >> 8); d[3 + nl] = (uint8_t)off;
        return frame_out(out, outmax, 0x29, d, 4 + nl);
    }
    /* SAVE / LOAD */
    unsigned off16 = 0; int at_off = 0;
    if (k == 0 && i + 1 < n && s[i] == ',' && s[i + 1] == '@') {
        i += 2;
        if (i >= n || !is_dig(s[i])) goto bad;
        unsigned v = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 5) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if ((i < n && is_dig(s[i])) || v > FILES_OFF_MAX) goto bad;
        off16 = v; at_off = 1;
    }
    if (k == 0 && i + 1 < n && s[i] == ',' && s[i + 1] == 39) {     /* SAVE 'NAME'[,@off],'text' */
        i += 2;
        uint8_t text[240]; unsigned tn = 0;
        while (i < n && s[i] != 39 && tn < sizeof text) text[tn++] = (uint8_t)s[i++];
        if (i < n && s[i] != 39) goto bad;                          /* text longer than the buffer */
        if (!tn) goto bad;                                          /* empty text: use KILL */
        if (i < n) i++;
        if (i < n && !is_sep(s[i])) goto bad;
        *cursor = i;
        if (at_off) {
            d[0] = 3; d[1] = (uint8_t)(off16 >> 8); d[2] = (uint8_t)off16; d[3] = (uint8_t)nl;
            memcpy(d + 4, name, nl); memcpy(d + 4 + nl, text, tn);
            return frame_out(out, outmax, 0x29, d, 4 + nl + tn);
        }
        d[0] = 0; d[1] = (uint8_t)nl; memcpy(d + 2, name, nl); memcpy(d + 2 + nl, text, tn);
        return frame_out(out, outmax, 0x16, d, 2 + nl + tn);
    }
    d[0] = (uint8_t)(at_off ? 0 : 0); d[1] = (uint8_t)nl; memcpy(d + 2, name, nl);
    if (!at_off) d[0] = 0;
    dn = 2 + nl; unsigned words = 0;
    while (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || (s[i + 1] == '-' && i + 2 < n && is_dig(s[i + 2])))) {
        i++;
        int neg = s[i] == '-'; if (neg) i++;
        unsigned v = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 6) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if ((i < n && is_dig(s[i])) || (neg ? v > 32768 : v > 65535)) goto bad;
        if (neg) v = (unsigned)(65536 - v) & 0xFFFF;
        if (k == 1) {                                               /* LOAD 'NAME',i */
            if (at_off || words || neg || v >= SAVE_WORDS_MAX) goto bad;
            words = 1; d[0] = (uint8_t)v; continue;
        }
        if (words >= SAVE_WORDS_MAX) goto bad;
        d[dn++] = (uint8_t)(v >> 8); d[dn++] = (uint8_t)v; words++;
    }
    if (i < n && !is_sep(s[i])) goto bad;
    *cursor = i;
    if (k == 1) { uint8_t w[10]; w[0] = d[0]; memcpy(w + 1, d + 1, 1 + nl); return frame_out(out, outmax, 0x18, w, 2 + nl); }
    if (at_off) {
        if (!words) goto bad;                                       /* SAVE 'NAME',@off with no data */
        uint8_t e[260];
        e[0] = 3; e[1] = (uint8_t)(off16 >> 8); e[2] = (uint8_t)off16; e[3] = (uint8_t)nl;
        memcpy(e + 4, name, nl); memcpy(e + 4 + nl, d + 2 + nl, (size_t)(dn - 2 - nl));
        return frame_out(out, outmax, 0x29, e, 4 + nl + (dn - 2 - nl));
    }
    return frame_out(out, outmax, 0x16, d, dn);
bad:
    {   int quoted = 0; i = *cursor;                                /* skip the whole word, quotes included */
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}

/* File cabinet (CAPS3 0004): DIR / DIR i -> frame 29 kind 00 (summary i=0 or entry 1-64). */
static int dir_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor;
    if (n - i < 3 || strncmp(s + i, "DIR", 3)) return 0;
    i += 3;
    if (i < n && is_up(s[i])) return 0;                             /* a longer word, not DIR */
    uint8_t d[2] = { 0, 0 }; unsigned dn = 1;
    if (i < n && is_dig(s[i])) {
        unsigned v = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 3) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if ((i < n && is_dig(s[i])) || v > 64) goto bad;
        d[1] = (uint8_t)v; dn = 2;
    }
    if (i < n && !is_sep(s[i])) goto bad;
    if (i + 1 < n && s[i] == ',' && is_dig(s[i + 1])) goto bad;
    *cursor = i;
    return frame_out(out, outmax, 0x29, d, dn);
bad:
    {   int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}

/* 1.4 JOY n[,part[,speed]] (CAPS2 8000; part 3 + speed: REV-13): a question, frame 1A n part [speed]; the answer comes back like WHERE's (AVBRX). */
static int joy_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor;
    if (strncmp(s + i, "JOY", 3)) return 0;
    i += 3;
    unsigned v[3] = { 0, 0, 0 }, nv = 0;
    for (;;) {
        unsigned x = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 4) { x = x * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if (!digits || (i < n && is_dig(s[i]))) goto bad;
        v[nv++] = x;
        if (nv == 3 || !(i + 1 < n && s[i] == ',' && is_dig(s[i + 1]))) break;
        i++;
    }
    if (v[0] > 3 || v[1] > 3 || (nv == 3 && (v[1] != 3 || v[2] < 1 || v[2] > 127)) || (i < n && !is_sep(s[i])) || (i + 1 < n && s[i] == ',' && is_dig(s[i + 1]))) goto bad;
    *cursor = i;
    { uint8_t d[3] = { (uint8_t)v[0], (uint8_t)v[1], (uint8_t)v[2] }; return frame_out(out, outmax, 0x1A, d, nv == 3 ? 3 : 2); }
bad:
    {   int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}

/* REV-7: GRAB (no numbers) -> frame 1B; answered after the line like WHERE (status number files free) */
static int grab_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor;
    if (n - i < 4 || strncmp(s + i, "GRAB", 4)) return 0;
    i += 4;
    if (i < n && s[i] >= 'A' && s[i] <= 'Z') return 0;          /* a longer word, not GRAB */
    if (i < n && (!is_sep(s[i]) || s[i] == ',')) {                /* GRAB takes no numbers */
        while (i < n && !is_sep(s[i])) i++;
        *cursor = i; return -1;
    }
    *cursor = i;
    return frame_out(out, outmax, 0x1B, NULL, 0);
}

/* REV-8 (CAPS3 0001): GAME 'NAME' / GAME -> frame 1C (answer: status names free hiscores);
 * HISCORE 'NAME',score -> 1D 01 (answer: place entries status 0); HISCORE i -> 1D 00 i (answer: 16 words,
 * score/10000 score MOD 10000 length ch1..ch10 i entries status); HISCORE CLEAR -> 1D 02. NAME of a game:
 * 1-8 letters/digits; a high-score name: 1-40 characters (the Pi keeps 10), no apostrophe; score 0-99999999. */
static int game_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor; uint8_t d[48]; unsigned dn = 0;
    if (n - i >= 4 && !strncmp(s + i, "GAME", 4)) {
        i += 4;
        if (i < n && s[i] == 39) {
            unsigned ns = ++i;
            while (i < n && s[i] != 39) i++;
            if (i >= n || i - ns > 8) goto bad;
            for (unsigned j = ns; j < i; j++) {
                char c = s[j]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
                if (!(is_up(c) || is_dig(c))) goto bad;
                d[dn++] = (uint8_t)c;
            }
            i++;
        } else if (i < n && is_up(s[i])) return 0;                 /* a longer word */
        if (i < n && !is_sep(s[i])) goto bad;
        *cursor = i;
        return frame_out(out, outmax, 0x1C, d, dn);
    }
    if (n - i >= 7 && !strncmp(s + i, "HSCLEAR", 7)) { i += 7; d[0] = 2; dn = 1; goto done; }   /* "HS CLEAR": one word for the alias step */
    if (n - i < 7 || strncmp(s + i, "HISCORE", 7)) return 0;
    i += 7;
    if (i < n && s[i] == 39) {                                      /* HISCORE 'NAME',score */
        unsigned ns = ++i;
        while (i < n && s[i] != 39) i++;
        if (i >= n || i == ns || i - ns > 40) goto bad;
        int any = 0;
        d[0] = 1; dn = 5;
        for (unsigned j = ns; j < i; j++) {
            if ((uint8_t)s[j] < 32 || (uint8_t)s[j] > 126) goto bad;
            any |= s[j] != ' '; d[dn++] = (uint8_t)s[j];
        }
        if (!any) goto bad;
        i++;
        if (!(i + 1 < n && s[i] == ',' && is_dig(s[i + 1]))) goto bad;
        i++;
        unsigned long v = 0; unsigned digits = 0;
        while (i < n && is_dig(s[i]) && digits < 9) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if ((i < n && is_dig(s[i])) || v > 99999999ul) goto bad;
        d[1] = (uint8_t)(v >> 24); d[2] = (uint8_t)(v >> 16); d[3] = (uint8_t)(v >> 8); d[4] = (uint8_t)v;
    } else if (n - i >= 5 && !strncmp(s + i, "CLEAR", 5)) {        /* HISCORE CLEAR */
        i += 5; d[0] = 2; dn = 1;
    } else if (i < n && is_dig(s[i])) {                             /* HISCORE i (1-10) */
        unsigned v = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 3) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if ((i < n && is_dig(s[i])) || v < 1 || v > 10) goto bad;
        d[0] = 0; d[1] = (uint8_t)v; dn = 2;
    } else goto bad;
done:
    if (i < n && !is_sep(s[i])) goto bad;
    if (i + 1 < n && s[i] == ',' && is_dig(s[i + 1])) goto bad;     /* a number too many */
    *cursor = i;
    return frame_out(out, outmax, 0x1D, d, dn);
bad:
    {   int quoted = 0; i = *cursor;                                /* skip the whole word, quotes included */
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}

/* Wall clock (CAPS3 0002): CLOCK / DATE / TIME -> frame 1F kind (00 / 01 / 02). No arguments.
 * Answers come back like WHERE / HISCORE (AVBRX). TI is TINT; the short form of TIME is TM. */
static int clock_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor, L = 0; uint8_t kind = 0;
    if (n - i >= 5 && !strncmp(s + i, "CLOCK", 5)) { L = 5; kind = 0; }
    else if (n - i >= 4 && !strncmp(s + i, "DATE", 4)) { L = 4; kind = 1; }
    else if (n - i >= 4 && !strncmp(s + i, "TIME", 4)) { L = 4; kind = 2; }
    else return 0;
    i += L;
    if (i < n && is_up(s[i])) return 0;            /* a longer word */
    if (i < n && (!is_sep(s[i]) || s[i] == ',')) { /* no numbers or other arguments */
        int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; return -1;
    }
    *cursor = i;
    return frame_out(out, outmax, 0x1F, &kind, 1);
}

/* Bluetooth PAIR (CAPS3 0008, frame 2A): PAIR opens or reports the 60 s window;
 * PAIR KEYBOARD / KB, PAIR MOUSE / MS, PAIR PAD / PD, PAIR KEYS / KM filter
 * the offered type (plain PAIR = any HID); PAIR i lists; PAIR FORGET i forgets;
 * PAIR YES / PAIR NO confirm a found device (status 10) or a passkey (status 7);
 * PAIR PIN n (0-999999) answers a host PIN. No two-letter short for PAIR itself
 * (PR is PRIORITY, BP is BUSPAN). Spaces are stripped, so PAIR MS is matched as the letters MS after PAIR. */
static int pair_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor;
    if (n - i < 4 || strncmp(s + i, "PAIR", 4)) return 0;
    i += 4;
    uint8_t d[5]; unsigned dn = 1;
    if (i < n && n - i >= 8 && !strncmp(s + i, "KEYBOARD", 8) && (i + 8 >= n || !is_up(s[i + 8]))) {
        i += 8; d[0] = 0; d[1] = 1; dn = 2;                  /* PAIR KEYBOARD */
    } else if (i < n && n - i >= 4 && !strncmp(s + i, "KEYS", 4) && (i + 4 >= n || !is_up(s[i + 4]))) {
        i += 4; d[0] = 0; d[1] = 3; dn = 2;                  /* keyboard or mouse, not pad */
    } else if (i < n && n - i >= 5 && !strncmp(s + i, "MOUSE", 5) && (i + 5 >= n || !is_up(s[i + 5]))) {
        i += 5; d[0] = 0; d[1] = 2; dn = 2;                  /* PAIR MOUSE */
    } else if (i < n && n - i >= 3 && !strncmp(s + i, "PAD", 3) && (i + 3 >= n || !is_up(s[i + 3]))) {
        i += 3; d[0] = 0; d[1] = 4; dn = 2;
    } else if (i < n && n - i >= 2 && !strncmp(s + i, "MS", 2) && (i + 2 >= n || !is_up(s[i + 2]))) {
        i += 2; d[0] = 0; d[1] = 2; dn = 2;                  /* PAIR MS: spaces are stripped, so no alias */
    } else if (i < n && n - i >= 2 && !strncmp(s + i, "KB", 2) && (i + 2 >= n || !is_up(s[i + 2]))) {
        i += 2; d[0] = 0; d[1] = 1; dn = 2;
    } else if (i < n && n - i >= 2 && !strncmp(s + i, "KM", 2) && (i + 2 >= n || !is_up(s[i + 2]))) {
        i += 2; d[0] = 0; d[1] = 3; dn = 2;
    } else if (i < n && n - i >= 2 && !strncmp(s + i, "PD", 2) && (i + 2 >= n || !is_up(s[i + 2]))) {
        i += 2; d[0] = 0; d[1] = 4; dn = 2;
    } else if (i < n && n - i >= 6 && !strncmp(s + i, "FORGET", 6)) {
        i += 6;
        if (i >= n || !is_dig(s[i])) goto bad;
        unsigned v = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 3) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if ((i < n && is_dig(s[i])) || v < 1 || v > 64) goto bad;
        d[0] = 2; d[1] = (uint8_t)v; dn = 2;
    } else if (i < n && n - i >= 3 && !strncmp(s + i, "YES", 3) && (i + 3 >= n || !is_up(s[i + 3]))) {
        i += 3; d[0] = 3; dn = 1;
    } else if (i < n && n - i >= 2 && !strncmp(s + i, "NO", 2) && (i + 2 >= n || !is_up(s[i + 2]))) {
        i += 2; d[0] = 4; dn = 1;
    } else if (i < n && n - i >= 3 && !strncmp(s + i, "PIN", 3) && (i + 3 >= n || !is_up(s[i + 3]) || s[i + 3] == 0)) {
        i += 3;
        if (i >= n || !is_dig(s[i])) goto bad;
        unsigned long v = 0; unsigned digits = 0;
        while (i < n && is_dig(s[i]) && digits < 6) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if (i < n && is_dig(s[i])) goto bad;                 /* more than 6 digits */
        d[0] = 5;
        d[1] = (uint8_t)((v >> 24) & 0xFF);
        d[2] = (uint8_t)((v >> 16) & 0xFF);
        d[3] = (uint8_t)((v >> 8) & 0xFF);
        d[4] = (uint8_t)(v & 0xFF);
        dn = 5;
    } else if (i < n && is_dig(s[i])) {
        unsigned v = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 3) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if ((i < n && is_dig(s[i])) || v > 64) goto bad;
        d[0] = 1; d[1] = (uint8_t)v; dn = 2;
    } else if (i < n && is_up(s[i])) return 0;          /* a longer word, not PAIR */
    else { d[0] = 0; dn = 1; }
    if (i < n && !is_sep(s[i])) goto bad;
    if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) goto bad;
    *cursor = i;
    return frame_out(out, outmax, 0x2A, d, dn);
bad:
    {   int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}


/* BLE remote buttons (CAPS3 0040, frame 2F): REMOTE (short RM) returns one queued
 * linux KEY_* code from a remote-style pad. No arguments. ROOM is a different word. */
static int remote_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor;
    if (n - i < 6 || strncmp(s + i, "REMOTE", 6) || (i + 6 < n && is_up(s[i + 6]))) return 0;
    i += 6;
    if (i < n && !is_sep(s[i])) {
        int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i;
        return -1;
    }
    *cursor = i;
    return frame_out(out, outmax, 0x2F, NULL, 0);
}

/* Bluetooth HID (CAPS3 0020, frame 2E): KEY (short KY) returns one queued CoCo-ASCII
 * key. MOUSE (short MS), 1 Dec 2026 layout: bare = position 0-255 + buttons (kind 01), MOUSE 0 = position 0-63
 * (kind 02), MOUSE 1 = recenter to 128,128 / 32,32 and read 0-255 (kind 03), MOUSE 2 = raw deltas since the
 * last read (kind 04). Only bare, 0, 1 and 2 are accepted.
 * A mouse is not a JOY pad. IK is INK, so KEY's short form is KY. */
static int hidin_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor; int kind = -1;
    if (n - i >= 3 && !strncmp(s + i, "KEY", 3) && (i + 3 >= n || !is_up(s[i + 3]))) { kind = 0; i += 3; }
    else if (n - i >= 5 && !strncmp(s + i, "MOUSE", 5) && (i + 5 >= n || !is_up(s[i + 5]))) { kind = 1; i += 5; }
    else return 0;
    uint8_t d[2]; unsigned dn = 1;
    if (kind == 0) {
        if (i < n && (is_dig(s[i]) || is_up(s[i]))) {
            if (is_up(s[i])) return 0;
            goto bad;
        }
        d[0] = 0; dn = 1;
    } else {
        unsigned v = 0;
        if (i < n && is_dig(s[i])) {
            unsigned digits = 0;
            while (i < n && is_dig(s[i]) && digits < 2) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
            if ((i < n && is_dig(s[i])) || v > 2) goto bad;   /* only MOUSE, MOUSE 0, MOUSE 1, MOUSE 2 */
            d[0] = (uint8_t)(v + 2); dn = 1;                 /* MOUSE 0 -> 2 (0-63), 1 -> 3 (recenter), 2 -> 4 (deltas) */
        } else { d[0] = 1; dn = 1; }                         /* bare MOUSE: 0-255 position */
    }
    if (i < n && !is_sep(s[i])) goto bad;
    if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) goto bad;
    *cursor = i;
    return frame_out(out, outmax, 0x2E, d, dn);
bad:
    {   int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}

/* Named sound-effect library (CAPS3 0010, frame 2B): SFX 'NAME'[,vol[,pan[,out]]] / S 'NAME'...,
 * WAIT SFX 'NAME' (WAITSFX after the alias step), SOUNDS / SOUNDS i (short SN).
 * Play and wait carry the name in the frame; the daemon looks it up in the in-memory table. */
static int sfxlib_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor; int kind = -1;
    if (n - i >= 7 && !strncmp(s + i, "WAITSFX", 7) && (i + 7 >= n || !is_up(s[i + 7]))) { kind = 3; i += 7; }
    else if (n - i >= 6 && !strncmp(s + i, "SOUNDS", 6) && (i + 6 >= n || !is_up(s[i + 6]))) { kind = 0; i += 6; }
    else if (n - i >= 3 && !strncmp(s + i, "SFX", 3) && (i + 3 >= n || !is_up(s[i + 3]))) { kind = 2; i += 3; }
    else if (n - i >= 1 && s[i] == 'S' && (i + 1 >= n || !is_up(s[i + 1]))) { kind = 2; i += 1; }
    else return 0;
    uint8_t d[16]; unsigned dn = 0;
    if (kind == 0) {                                                          /* SOUNDS / SOUNDS i */
        unsigned v = 0;
        if (i < n && is_dig(s[i])) {
            unsigned digits = 0;
            while (i < n && is_dig(s[i]) && digits < 3) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
            if ((i < n && is_dig(s[i])) || v > 64) goto bad;
            d[0] = 1; d[1] = (uint8_t)v; dn = 2;                              /* SOUNDS 0 is the summary */
            if (v == 0) { d[0] = 0; }
        } else { d[0] = 0; dn = 1; }
        if (i < n && !is_sep(s[i])) goto bad;
        if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) goto bad;
        *cursor = i;
        return frame_out(out, outmax, 0x2B, d, dn);
    }
    if (i >= n || s[i] != 39) {
        if (kind == 3 || kind == 2) return 0;                                 /* WAITSFX n / SFX n: numeric parser */
        goto bad;
    }
    i++;
    unsigned ns = i;
    while (i < n && s[i] != 39) i++;
    unsigned nl = i - ns;
    if (i >= n || nl < 1 || nl > 8) goto bad;
    uint8_t name[8];
    for (unsigned j = 0; j < nl; j++) {
        char c = s[ns + j]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!((c >= 'A' && c <= 'Z') || is_dig(c))) goto bad;
        name[j] = (uint8_t)c;
    }
    i++;
    if (kind == 3) {                                                          /* WAIT SFX 'NAME' */
        if (i < n && !is_sep(s[i])) goto bad;
        if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) goto bad;
        *cursor = i;
        d[0] = 3; d[1] = (uint8_t)nl; memcpy(d + 2, name, nl);
        return frame_out(out, outmax, 0x2B, d, 2 + nl);
    }
    /* SFX 'NAME'[,vol[,pan[,out]]] */
    unsigned a[3] = { 0 }, na = 0;
    while (i + 1 < n && s[i] == ',' && na < 3) {
        i++;
        unsigned v = 0, digits = 0;
        if (na == 2 && is_bt(s, i, n)) { v = 5; i += 2; digits = 1; }
        else while (i < n && is_dig(s[i]) && digits < 4) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        int okv = digits && !(i < n && is_dig(s[i])) && (na < 2 ? v <= 255 : (v <= 8 || v == 255));
        if (!okv) goto bad;
        a[na++] = v;
    }
    if (i < n && !is_sep(s[i])) goto bad;
    if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-' || is_bt(s, i + 1, n))) goto bad;
    *cursor = i;
    d[0] = 2; d[1] = (uint8_t)nl; memcpy(d + 2, name, nl); dn = 2 + nl;
    for (unsigned k = 0; k < na; k++) d[dn++] = (uint8_t)a[k];
    return frame_out(out, outmax, 0x2B, d, dn);
bad:
    {   int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}


/* Line Printer VII (CAPS3 0080): PRINTER / LP [ 'NAME' ] enters capture (AVBT_PRINTER);
 * PRINTER DEBUG ON|OFF sets the .prn-kept flag; PRINTER JOB -> frame 30 (last job). */
static int printer_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax, unsigned *flags)
{
    unsigned i = *cursor;
    if (n - i >= 7 && !strncmp(s + i, "PRINTER", 7)) i += 7;
    else if (n - i >= 2 && s[i] == 'L' && s[i + 1] == 'P'
             && (i + 2 >= n || !is_up(s[i + 2]) || !strncmp(s + i + 2, "DEBUG", 5) || !strncmp(s + i + 2, "JOB", 3)))
        i += 2;
    else return 0;
    if (n - i >= 7 && !strncmp(s + i, "DEBUGON", 7) && (i + 7 >= n || !is_up(s[i + 7]))) {
        i += 7;
        if (i < n && !is_sep(s[i])) goto bad;
        *cursor = i; *flags |= AVBT_PRN_DBG_ON; return -2;
    }
    if (n - i >= 8 && !strncmp(s + i, "DEBUGOFF", 8) && (i + 8 >= n || !is_up(s[i + 8]))) {
        i += 8;
        if (i < n && !is_sep(s[i])) goto bad;
        *cursor = i; *flags |= AVBT_PRN_DBG_OFF; return -2;
    }
    if (n - i >= 3 && !strncmp(s + i, "JOB", 3) && (i + 3 >= n || !is_up(s[i + 3]))) {
        i += 3;
        if (i < n && !is_sep(s[i])) goto bad;
        *cursor = i;
        return frame_out(out, outmax, 0x30, NULL, 0);
    }
    if (i < n && s[i] == 39) {
        unsigned ns = ++i;
        while (i < n && s[i] != 39) i++;
        if (i >= n || i - ns < 1 || i - ns > 8) goto bad;
        for (unsigned j = ns; j < i; j++) {
            char c = s[j]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if (!(is_up(c) || is_dig(c))) goto bad;
        }
        i++;
        if (i < n && !is_sep(s[i])) goto bad;
        *cursor = i; *flags |= AVBT_PRINTER; return -2;
    }
    if (i < n && (is_up(s[i]) || is_dig(s[i]))) {
        unsigned ns = i, nl;
        while (i < n && (is_up(s[i]) || is_dig(s[i]))) i++;
        nl = i - ns;
        if (nl < 1 || nl > 8) goto bad;
        if (i < n && !is_sep(s[i])) goto bad;
        *cursor = i; *flags |= AVBT_PRINTER; return -2;
    }
    if (i < n && !is_sep(s[i])) goto bad;
    *cursor = i; *flags |= AVBT_PRINTER; return -2;
bad:
    {   int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}


/* GET/IMAGES/KILPIC (CAPS3 0100) -> frame 31. PUT/PAINT/DRAW/PSET/PRESET are video bytes in video_pic(). */
static int pic_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor;
    if (n - i >= 6 && !strncmp(s + i, "IMAGES", 6) && !(i + 6 < n && s[i + 6] >= 'A' && s[i + 6] <= 'Z')) {
        i += 6;
        if (i < n && is_dig(s[i])) {
            int idx;
            if (!video_num(s, &i, &idx, 0, 0) || idx < 1 || idx > 32 || (i < n && !is_sep(s[i]))) goto bad;
            uint8_t d[2] = { 1, (uint8_t)idx };
            int r = frame_out(out, outmax, 0x31, d, 2);
            if (r < 0) goto bad;
            *cursor = i; return r;
        }
        if (i < n && !is_sep(s[i])) goto bad;
        uint8_t d[1] = { 0 };
        int r = frame_out(out, outmax, 0x31, d, 1);
        if (r < 0) goto bad;
        *cursor = i; return r;
    }
    if (n - i >= 6 && !strncmp(s + i, "KILPIC", 6) && !(i + 6 < n && s[i + 6] >= 'A' && s[i + 6] <= 'Z')) {
        char name[9]; unsigned nlen = 0;
        i += 6;
        if (!video_qname(s, &i, name, &nlen) || (i < n && !is_sep(s[i]))) goto bad;
        uint8_t d[10]; d[0] = 3; d[1] = (uint8_t)nlen; memcpy(d + 2, name, nlen);
        int r = frame_out(out, outmax, 0x31, d, 2 + nlen);
        if (r < 0) goto bad;
        *cursor = i; return r;
    }
    if (n - i >= 3 && !strncmp(s + i, "GET", 3) && !(i + 3 < n && s[i + 3] >= 'A' && s[i + 3] <= 'Z')) {
        char name[9]; unsigned nlen = 0; int x1, y1, x2, y2;
        i += 3;
        if (i < n && s[i] == 39) {
            if (!video_qname(s, &i, name, &nlen)) goto bad;
            if (s[i++] != ',') goto bad;
            if (!video_xy_pair(s, &i, &x1, &y1)) goto bad;
            if (s[i] == '-') ++i;
            else if (s[i] == ',') ++i;
            else goto bad;
            if (!video_xy_pair(s, &i, &x2, &y2)) goto bad;
        } else {
            if (!video_xy_pair(s, &i, &x1, &y1)) goto bad;
            if (s[i] == '-') ++i;
            else if (s[i] == ',') ++i;
            else goto bad;
            if (!video_xy_pair(s, &i, &x2, &y2)) goto bad;
            if (s[i++] != ',') goto bad;
            if (!video_qname(s, &i, name, &nlen)) goto bad;
        }
        if (i < n && !is_sep(s[i])) goto bad;
        uint8_t d[20]; unsigned dn = 0;
        d[dn++] = 2; d[dn++] = (uint8_t)nlen;
        memcpy(d + dn, name, nlen); dn += nlen;
        d[dn++] = (unsigned)x1 >> 8; d[dn++] = (uint8_t)x1;
        d[dn++] = (unsigned)y1 >> 8; d[dn++] = (uint8_t)y1;
        d[dn++] = (unsigned)x2 >> 8; d[dn++] = (uint8_t)x2;
        d[dn++] = (unsigned)y2 >> 8; d[dn++] = (uint8_t)y2;
        int r = frame_out(out, outmax, 0x31, d, dn);
        if (r < 0) goto bad;
        *cursor = i; return r;
    }
    return 0;
bad:
    {   int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}

/* Song / live-MIDI bank (CAPS3 0200, frame 32): SOUNDFONT (status), SOUNDFONT n (0-16, 0 = start-up bank),
 * SOUNDFONT 'NAME', SOUNDFONTS (status) / SOUNDFONTS i (entry 1-16), SOUNDFONT DEFAULT n (start-up bank
 * after the next restart: banks.txt line n, 0 = back to the -G bank). Short SF = SOUNDFONT.
 * MIDI b1,b2,... (1-16 bytes 0-255): raw MIDI to the live synth, short command 28 n bytes. */
static int sf_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor;
    if (n - i >= 4 && !strncmp(s + i, "MIDI", 4) && (i + 4 >= n || !is_up(s[i + 4]))) {
        uint8_t b[2 + 16]; unsigned nb = 0;
        i += 4;
        for (;;) {
            unsigned v = 0, digits = 0;
            while (i < n && is_dig(s[i]) && digits < 4) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
            if (!digits || (i < n && is_dig(s[i])) || v > 255 || nb == 16) goto bad;
            b[2 + nb++] = (uint8_t)v;
            if (i + 1 < n && s[i] == ',' && is_dig(s[i + 1])) { i++; continue; }
            break;
        }
        if (i < n && !is_sep(s[i])) goto bad;
        if (nb + 2 > outmax) goto bad;
        b[0] = 0x28; b[1] = (uint8_t)nb;
        memcpy(out, b, nb + 2);
        *cursor = i; return (int)nb + 2;
    }
    if (n - i < 9 || strncmp(s + i, "SOUNDFONT", 9)) return 0;
    i += 9;
    int list = i < n && s[i] == 'S';
    if (list) i++;
    uint8_t d[12]; unsigned dn;
    if (!list && n - i >= 7 && !strncmp(s + i, "DEFAULT", 7)) {              /* SOUNDFONT DEFAULT n */
        i += 7;
        unsigned v = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 3) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if (!digits || (i < n && is_dig(s[i])) || v > 16) goto bad;
        d[0] = 4; d[1] = (uint8_t)v; dn = 2;
    } else if (i < n && is_up(s[i])) return 0;                                /* some other word */
    else if (i < n && is_dig(s[i])) {
        unsigned v = 0, digits = 0;
        while (i < n && is_dig(s[i]) && digits < 3) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
        if ((i < n && is_dig(s[i])) || v > 16) goto bad;
        if (list) { if (v) { d[0] = 1; d[1] = (uint8_t)v; dn = 2; } else { d[0] = 0; dn = 1; } }   /* SOUNDFONTS 0 = status */
        else { d[0] = 2; d[1] = (uint8_t)v; dn = 2; }
    } else if (!list && i < n && s[i] == 39) {
        unsigned ns = ++i;
        while (i < n && s[i] != 39) i++;
        unsigned nl = i - ns;
        if (i >= n || nl < 1 || nl > 8) goto bad;
        d[0] = 3; d[1] = (uint8_t)nl;
        for (unsigned j = 0; j < nl; j++) {
            char c = s[ns + j]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if (!(is_up(c) || is_dig(c))) goto bad;
            d[2 + j] = (uint8_t)c;
        }
        i++; dn = 2 + nl;
    } else { d[0] = 0; dn = 1; }
    if (i < n && !is_sep(s[i])) goto bad;
    if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == 39)) goto bad;
    {   int r = frame_out(out, outmax, 0x32, d, dn);
        if (r < 0) goto bad;
        *cursor = i; return r; }
bad:
    {   int quoted = 0; i = *cursor;
        while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
        *cursor = i; }
    return -1;
}

/* Movie playback (frame 35): MOVIE n[,loop[,pos]] / MOVIE 0 / STOP MOVIE / PAUSE MOVIE /
 * RESUME MOVIE / SEEK MOVIE,pos / SKIP MOVIE,delta / MOVIE VOL,v / MOVIE SPEED,pct / MOVIE STAT. */
static int movie_bad(const char *s, unsigned *cursor, unsigned n)
{
    int quoted = 0; unsigned i = *cursor;
    while (i < n) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; }
    *cursor = i;
    return -1;
}

static int movie_end_ok(const char *s, unsigned i, unsigned n)
{
    return i >= n || is_sep(s[i]);
}

static int movie_u32(const char *s, unsigned *i, unsigned n, unsigned maxv, unsigned *out)
{
    unsigned j = *i, d = 0, v = 0;
    while (j < n && is_dig(s[j]) && d < 5) { v = v * 10 + (unsigned)(s[j] - '0'); j++; d++; }
    if (!d || (j < n && is_dig(s[j])) || v > maxv) return 0;
    *i = j; *out = v; return 1;
}

static int movie_word(const char *s, unsigned *cursor, unsigned n, uint8_t *out, unsigned outmax)
{
    unsigned i = *cursor;
    uint8_t b[12];
    if (n - i >= 9 && !strncmp(s + i, "STOPMOVIE", 9)) {
        i += 9;
        if (!movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
        b[0] = 1; *cursor = i;
        return frame_out(out, outmax, 0x35, b, 1);
    }
    if (n - i >= 10 && !strncmp(s + i, "PAUSEMOVIE", 10)) {
        i += 10;
        if (!movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
        b[0] = 2; *cursor = i;
        return frame_out(out, outmax, 0x35, b, 1);
    }
    if (n - i >= 11 && !strncmp(s + i, "RESUMEMOVIE", 11)) {
        i += 11;
        if (!movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
        b[0] = 3; *cursor = i;
        return frame_out(out, outmax, 0x35, b, 1);
    }
    if (n - i >= 9 && !strncmp(s + i, "SEEKMOVIE", 9)) {
        i += 9;
        if (i < n && s[i] == ',') i++;
        unsigned pv = 0; int pm = 0, plain = 0;
        if (!parse_pos(s, &i, n, &pv, &pm, &plain) || !movie_end_ok(s, i, n))
            return movie_bad(s, cursor, n);
        b[0] = 4; b[1] = (uint8_t)pm;
        b[2] = (uint8_t)(pv >> 16); b[3] = (uint8_t)(pv >> 8); b[4] = (uint8_t)pv;
        *cursor = i;
        return frame_out(out, outmax, 0x35, b, 5);
    }
    if (n - i >= 9 && !strncmp(s + i, "SKIPMOVIE", 9)) {
        i += 9;
        if (i < n && s[i] == ',') i++;
        int neg = 0;
        if (i < n && (s[i] == '+' || s[i] == '-')) { neg = (s[i] == '-'); i++; }
        unsigned pv = 0; int pm = 0, plain = 0;
        if (!parse_pos(s, &i, n, &pv, &pm, &plain) || pm != 0 || pv > 0x7FFFFFu || !movie_end_ok(s, i, n))
            return movie_bad(s, cursor, n);
        int32_t delta = neg ? -(int32_t)pv : (int32_t)pv;
        uint32_t u = (uint32_t)delta & 0xFFFFFFu;
        b[0] = 5; b[1] = (uint8_t)(u >> 16); b[2] = (uint8_t)(u >> 8); b[3] = (uint8_t)u;
        *cursor = i;
        return frame_out(out, outmax, 0x35, b, 4);
    }
    if (n - i >= 6 && !strncmp(s + i, "MOVIES", 6) && (i + 6 >= n || !is_up(s[i + 6]))) {
        i += 6;
        unsigned idx = 0;
        if (!movie_end_ok(s, i, n)) {
            if (s[i] == ',') i++;
            if (!movie_u32(s, &i, n, 256, &idx) || !movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
        }
        b[0] = 9; b[1] = 0; b[2] = (uint8_t)(idx >> 8); b[3] = (uint8_t)idx;
        *cursor = i;
        return frame_out(out, outmax, 0x35, b, 4);
    }
    if (n - i >= 6 && !strncmp(s + i, "MUSICS", 6) && (i + 6 >= n || !is_up(s[i + 6]))) {
        i += 6;
        unsigned idx = 0;
        if (!movie_end_ok(s, i, n)) {
            if (s[i] == ',') i++;
            if (!movie_u32(s, &i, n, 256, &idx) || !movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
        }
        b[0] = 9; b[1] = 1; b[2] = (uint8_t)(idx >> 8); b[3] = (uint8_t)idx;
        *cursor = i;
        return frame_out(out, outmax, 0x35, b, 4);
    }
    if (n - i >= 5 && !strncmp(s + i, "SONGS", 5) && (i + 5 >= n || !is_up(s[i + 5]))) {
        i += 5;
        unsigned idx = 0;
        if (!movie_end_ok(s, i, n)) {
            if (s[i] == ',') i++;
            if (!movie_u32(s, &i, n, 256, &idx) || !movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
        }
        b[0] = 9; b[1] = 2; b[2] = (uint8_t)(idx >> 8); b[3] = (uint8_t)idx;
        *cursor = i;
        return frame_out(out, outmax, 0x35, b, 4);
    }
    if (n - i < 5 || strncmp(s + i, "MOVIE", 5)) return 0;
    i += 5;
    if (n - i >= 4 && !strncmp(s + i, "STAT", 4)) {
        i += 4;
        if (!movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
        b[0] = 8; *cursor = i;
        return frame_out(out, outmax, 0x35, b, 1);
    }
    if (n - i >= 3 && !strncmp(s + i, "VOL", 3)) {
        i += 3;
        if (i < n && s[i] == ',') i++;
        unsigned v = 0;
        if (!movie_u32(s, &i, n, 15, &v) || !movie_end_ok(s, i, n))
            return movie_bad(s, cursor, n);
        b[0] = 6; b[1] = (uint8_t)(v * 17u); /* 0..15 -> 0..255 */
        *cursor = i;
        return frame_out(out, outmax, 0x35, b, 2);
    }
    if (n - i >= 5 && !strncmp(s + i, "SPEED", 5)) {
        i += 5;
        if (i < n && s[i] == ',') i++;
        unsigned pct = 0;
        if (!movie_u32(s, &i, n, 200, &pct) || pct < 25 || !movie_end_ok(s, i, n))
            return movie_bad(s, cursor, n);
        b[0] = 7; b[1] = (uint8_t)pct;
        *cursor = i;
        return frame_out(out, outmax, 0x35, b, 2);
    }
    if (n - i >= 7 && !strncmp(s + i, "OVERLAY", 7)) {
        i += 7;
        if (i < n && s[i] == ',') i++;
        unsigned on = 0;
        if (!movie_u32(s, &i, n, 1, &on) || !movie_end_ok(s, i, n))
            return movie_bad(s, cursor, n);
        b[0] = 10; b[1] = (uint8_t)on;
        *cursor = i;
        return frame_out(out, outmax, 0x35, b, 2);
    }
    /* MOVIE n[,loop[,pos]] or MOVIE 0 (stop) */
    if (i < n && s[i] == ',') i++;
    unsigned num = 0;
    if (!movie_u32(s, &i, n, 9999, &num)) return movie_bad(s, cursor, n);
    if (num == 0) {
        if (!movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
        b[0] = 1; *cursor = i;
        return frame_out(out, outmax, 0x35, b, 1);
    }
    unsigned lp = 0, pv = 0; int pm = 0, has_pos = 0;
    if (i + 1 < n && s[i] == ',' && is_dig(s[i + 1])) {
        i++;
        unsigned j = i, v1 = 0; int m1 = 0, pl1 = 0;
        if (!parse_pos(s, &j, n, &v1, &m1, &pl1)) return movie_bad(s, cursor, n);
        i = j;
        if (pl1 && v1 <= 1000) {
            lp = v1 / 1000;
            if (i + 1 < n && s[i] == ',' && is_dig(s[i + 1])) {
                i++;
                if (!parse_pos(s, &i, n, &pv, &pm, &pl1)) return movie_bad(s, cursor, n);
                has_pos = 1;
            }
        } else {
            pv = v1; pm = m1; has_pos = 1;
        }
    }
    if (!movie_end_ok(s, i, n)) return movie_bad(s, cursor, n);
    b[0] = 0; b[1] = (uint8_t)(num >> 8); b[2] = (uint8_t)num; b[3] = (uint8_t)lp;
    b[4] = (uint8_t)(has_pos ? pm : 0);
    b[5] = (uint8_t)(has_pos ? (pv >> 16) : 0);
    b[6] = (uint8_t)(has_pos ? (pv >> 8) : 0);
    b[7] = (uint8_t)(has_pos ? pv : 0);
    *cursor = i;
    return frame_out(out, outmax, 0x35, b, 8);
}

static unsigned match_power_line(const char *line)
{
    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    unsigned fl = 0;
    if (!strncasecmp(p, "POWEROFF", 8)) { fl = AVBT_POWEROFF; p += 8; }
    else if (!strncasecmp(p, "REBOOT", 6)) { fl = AVBT_REBOOT; p += 6; }
    else return 0;
    if (*p != ' ' && *p != '\t') return 0;
    while (*p == ' ' || *p == '\t') p++;
    if (strncasecmp(p, "NOW", 3)) return 0;
    p += 3;
    while (*p == ' ' || *p == '\t') p++;
    return *p == 0 ? fl : 0;
}

int avbtext_parse(const char *line, uint8_t *out, unsigned outmax, unsigned *nout, unsigned *flags)
{
    char r[AVBM_LINE_MAX + 2], s[4 * AVBM_LINE_MAX + 8]; unsigned n = 0, o = 0; int cmds = 0;
    *flags = 0;
    {
        unsigned pf = match_power_line(line);
        if (pf) { *nout = 0; *flags = pf; return 1; }
    }
    int quoted = 0;
    for (const char *p = line; *p && n < sizeof r - 1; p++) {       /* spaces optional, any case */
        char c = *p;
        if (c == 39) quoted = !quoted;
        if (!quoted && (c == ' ' || c == '\t')) continue;
        if (!quoted && c >= 'a' && c <= 'z') c = (char)(c - 32);
        r[n++] = c;
    }
    r[n] = 0;
    /* SOUND pitch,duration[,volume[,pan[,voice]]] or STOP SOUND [voice].
     * Reject partial fields and overflow before sending any bytes. */
    if ((!strncmp(r,"SOUND",5) && !is_up(r[5])) || !strncmp(r,"STOPSOUND",9)) {
        int stop = r[0]=='S' && r[1]=='T';
        const char *p = r + (stop ? 9 : 5);
        uint8_t args[5]={0,0,255,128,1};
        unsigned fields=0;
        *nout=0;
        if (strlen(line)>AVBM_LINE_MAX) goto sound_bad;
        if (!stop || *p) for (;;) {
            unsigned v=0;
            if (*p<'0' || *p>'9' || fields==(stop ? 1u : 5u)) goto sound_bad;
            do {
                v=10*v+(*p++-'0');
                if (v>255) goto sound_bad;
            } while (*p>='0' && *p<='9');
            args[fields++]=(uint8_t)v;
            if (!*p) break;
            if (*p++!=',') goto sound_bad;
        }
        if (stop ? (fields && (!args[0] || args[0]>8)) :
            (fields<2 || !args[0] || !args[1] || !args[4] || args[4]>8)) goto sound_bad;
        int size=frame_out(out,outmax,0x37,args,stop ? 1 : 5);
        if (size<0) goto sound_bad;
        *nout=(unsigned)size;
        return 1;
sound_bad:
        *flags=AVBT_BAD;
        return 0;
    }
    /* PLAY owns its entire line. Semicolons separate notes and two-letter
     * sequences such as "PA" must never expand into other BASIC commands. */
    if (!strncmp(r,"PLAY",4) || !strncmp(r,"STOPPLAY",8)) {
        if (!strncmp(r,"STOPPLAY",8)) memcpy(r,"PLAYSTOP",8);
        play_command cmd;
        play_score check={.settings=PLAY_DEFAULTS};
        *nout=0;
        if (strlen(line)>AVBM_LINE_MAX || !play_decode(r+4,&cmd) ||
            (cmd.music && !play_parse(&check,cmd.music,NULL,0)) ||
            frame_out(out,outmax,PLAY_FRAME,(const uint8_t *)r+4,n-4)<0) {
            *flags=AVBT_BAD;
            return 0;
        }
        *nout=n;
        return 1;
    }
    n = expand_aliases(r, n, s, sizeof s);
    unsigned i = 0;
    while (i < n) {
        if (is_sep(s[i])) { i++; continue; }
        int sw = dir_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = sf_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = str_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = joy_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = grab_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = pic_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = game_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = clock_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = pair_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = hidin_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = remote_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = sfxlib_word(s, &i, n, out + o, outmax - o);
        if (!sw) sw = movie_word(s, &i, n, out + o, outmax - o);
        if (!sw) {
            int pr = printer_word(s, &i, n, out + o, outmax - o, flags);
            if (pr) { if (pr == -2) { ++cmds; continue; } sw = pr; }
        }
        if (sw) { if (sw < 0) *flags |= AVBT_BAD; else { o += (unsigned)sw; ++cmds; } continue; }
        int video = video_word(s, &i, out+o, outmax-o);
        if (video) {
            if (video<0) *flags |= AVBT_BAD;
            else { o+=(unsigned)video; ++cmds; }
            continue;
        }
        int hit = -1;
        for (unsigned k = 0; k < sizeof kws / sizeof kws[0]; k++) {
            size_t L = strlen(kws[k].kw);
            if (!strncmp(s + i, kws[k].kw, L)) { hit = (int)k; i += (unsigned)L; break; }
        }
        unsigned a[A_MAX] = { 0 }, na = 0; int pmode = -1;
        if (hit >= 0 && !kws[hit].amin && (i >= n || (is_sep(s[i]) && !(s[i] == ',' && i + 1 < n && is_dig(s[i + 1]))))) ;  /* WAIT SFX: no number */
        else if (hit >= 0 && kws[hit].amax) {
            /* numbers; a comma followed by a digit separates arguments (S 5,200,0,1), otherwise commands */
            for (;;) {
                unsigned v = 0, digits = 0;
                unsigned lim = kws[hit].lim[na];
                if (lim == A_P || lim == A_LP) {                /* 1.4 position */
                    unsigned j = i, pv = 0; int pm = 0, plain = 0;
                    if (!parse_pos(s, &j, n, &pv, &pm, &plain)) { hit = -1; break; }
                    if (lim == A_LP && plain && pv <= 1000) a[na++] = pv / 1000;        /* MUSIC n,0 / n,1: loop */
                    else {
                        if (lim == A_LP) a[na++] = 0;                                  /* MUSIC n,pos: once */
                        a[na++] = pv; pmode = pm;
                    }
                    i = j;
                    if (i + 1 < n && s[i] == ',' && is_dig(s[i + 1])) {
                        if (na >= kws[hit].amax) { hit = -1; break; }
                        i++; continue;
                    }
                    break;
                }
                if (lim == A_O && is_bt(s, i, n)) { v = BT_OUTPUT; i += 2; digits = 1; }
                else while (i < n && is_dig(s[i]) && digits < (lim == A_BAUD ? 7 : 4)) { v = v * 10 + (unsigned)(s[i] - '0'); i++; digits++; }
                int okv = digits && !(i < n && is_dig(s[i])) &&
                          (lim == A_O ? (v <= 8 || v == 255) : lim == A_D ? v <= 360 : lim == A_BAUD ? 1 : v <= lim);
                if (!okv) { hit = -1; break; }
                a[na++] = v;
                if (i + 1 < n && s[i] == ',' && (is_dig(s[i + 1]) || (na < A_MAX && kws[hit].lim[na] == A_O && is_bt(s, i + 1, n)))) {
                    if (na == kws[hit].amax) { hit = -1; break; }             /* too many arguments */
                    i++; continue;
                }
                break;
            }
            if (hit >= 0 && na < kws[hit].amin) hit = -1;
        }
        if (hit < 0) {                                  /* not understood: skip to the next : ; or command comma */
            *flags |= AVBT_BAD;
            while (i < n && !(s[i] == ':' || s[i] == ';' || (s[i] == ',' && !(i + 1 < n && is_dig(s[i + 1]))))) i++;
            continue;
        }
        uint8_t b[12]; unsigned bl = 0, v = a[0];
        switch (kws[hit].k) {
        case K_HELLO: *flags |= AVBT_HELLO; break;
        case K_RESET: *flags |= AVBT_RESET; break;
        case K_MODEM:                                                          /* REV-17b: optional n */
            *flags |= AVBT_MODEM;
            if (na && !modem_is_rate((int)v)) *flags |= AVBT_BAD;
            break;
        case K_BAUD:                                                              /* REV-16: link only, no bytes */
            if (v != 600 && v != 9600) { *flags |= AVBT_BAD; continue; }
            *flags = (*flags & ~(unsigned)(AVBT_B600 | AVBT_B9600)) | (v == 600 ? AVBT_B600 : AVBT_B9600); break;
        case K_STOP: b[0] = 0x0A; bl = 1; break;                                  /* stop everything */
        case K_STOPSONG: b[0] = 0x19; b[1] = 0; bl = 2; break;                    /* song stop, no fade */
        case K_STOPSFX: b[0] = 0x03; b[1] = 0xFF; bl = 2; break;                  /* all sfx voices */
        case K_PAUSE: b[0] = 0x0B; bl = 1; break;
        case K_RESUME: b[0] = 0x0C; bl = 1; break;
        case K_SONG: case K_LOOP:
            if (pmode >= 0 && (pmode || a[1])) {                                  /* 1.4: 27 02 00 n f mode pos */
                b[0] = 0x27; b[1] = 2; b[2] = 0; b[3] = (uint8_t)v; b[4] = kws[hit].k == K_LOOP; b[5] = (uint8_t)pmode;
                b[6] = (uint8_t)(a[1] >> 16); b[7] = (uint8_t)(a[1] >> 8); b[8] = (uint8_t)a[1]; bl = 9; break;
            }
            b[0] = 0x18; b[1] = (uint8_t)v; b[2] = kws[hit].k == K_LOOP; bl = 3; break;   /* once / repeat */
        case K_SEEK: b[0] = 0x26; b[1] = (uint8_t)v; b[2] = (uint8_t)pmode; b[3] = (uint8_t)(a[1] >> 16); b[4] = (uint8_t)(a[1] >> 8); b[5] = (uint8_t)a[1]; bl = 6; break;
        case K_STOPCHIP: b[0] = 0x12; b[1] = 0; bl = 2; break;                   /* chip stop, no fade */
        case K_CHIP:                                                              /* chip/NNN-name.* */
            if (!v) { b[0] = 0x12; b[1] = 0; bl = 2; break; }                     /* CHIP 0 = stop */
            b[0] = 0x10; b[1] = (uint8_t)v; b[2] = (uint8_t)(na > 1 ? a[1] : 0); bl = 3; break;
        case K_STOPMUSIC: b[0] = 0x21; bl = 1; break;                             /* stream stop */
        case K_MUSIC:                                                             /* music/NNN.* on the stream */
            if (!v) { b[0] = 0x21; bl = 1; break; }                               /* MUSIC 0 = stop */
            if (pmode >= 0 && (pmode || a[2])) {                                  /* 1.4: 27 01 nH nL f mode pos */
                b[0] = 0x27; b[1] = 1; b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v; b[4] = (uint8_t)(a[1] & 1); b[5] = (uint8_t)pmode;
                b[6] = (uint8_t)(a[2] >> 16); b[7] = (uint8_t)(a[2] >> 8); b[8] = (uint8_t)a[2]; bl = 9; break;
            }
            if (v <= 255) { b[0] = 0x20; b[1] = (uint8_t)v; b[2] = (uint8_t)(na > 1 ? a[1] : 0); bl = 3; break; }
            {   /* 256-9999: frame 28 STREAM16 tH tL flags */
                uint8_t f[] = { 3, 0x28, (uint8_t)(v >> 8), (uint8_t)v, (uint8_t)(na > 1 ? a[1] : 0) };
                unsigned sum = 0; for (unsigned j = 0; j < 5; j++) sum += f[j];
                b[0] = 0x7E; memcpy(b + 1, f, 5); b[6] = (uint8_t)(-sum); bl = 7;
            }
            break;
        case K_SFX:
            if (na == 1) { b[0] = 0x01; b[1] = (uint8_t)v; bl = 2; }              /* S n */
            else if (na == 2) { b[0] = 0x07; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; bl = 3; }   /* S n,vol */
            else { b[0] = 0x0E; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; b[3] = (uint8_t)a[2]; b[4] = (uint8_t)(na > 3 ? a[3] : 254); bl = 5; }
            break;
        case K_VOL:                                                               /* 0-15 -> 0-255 */
            if (na == 1) { b[0] = 0x08; b[1] = 0; b[2] = (uint8_t)(v * 17); bl = 3; break; }       /* master */
            if (v > 6) { *flags |= AVBT_BAD; continue; }                          /* 1.4: VOL bus,v (6 = SFX) */
            b[0] = 0x08; b[1] = (uint8_t)v; b[2] = (uint8_t)(a[1] * 17); bl = 3; break;
        case K_VOICEVOL: b[0] = 0x04; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; bl = 3; break;   /* voice 0-15, 0-255 */
        case K_BUSPAN: b[0] = 0x7E; b[1] = 2; b[2] = 0x14; b[3] = (uint8_t)v; b[4] = (uint8_t)a[1];   /* frame 14 */
            b[5] = (uint8_t)(-(2 + 0x14 + b[3] + b[4])); bl = 6; break;
        case K_WAITSFX:                                                           /* frame 15 [s]: the line waits */
            if (na) { b[0] = 0x7E; b[1] = 1; b[2] = 0x15; b[3] = (uint8_t)v; b[4] = (uint8_t)(-(1 + 0x15 + b[3])); bl = 5; }
            else { b[0] = 0x7E; b[1] = 0; b[2] = 0x15; b[3] = (uint8_t)(-0x15); bl = 4; }
            break;
        /* 1.3 */
        case K_PAN: b[0] = 0x0D; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; bl = 3; break;
        case K_OUTVOL: b[0] = 0x0F; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; b[3] = (uint8_t)a[2]; bl = 4; break;
        case K_OUT: b[0] = 0x3A; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; bl = 3; break;
        case K_ROUTE:
            if (na == 2) { b[0] = 0x3B; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; bl = 3; break; }   /* one output, as 1.3 */
            {   /* 1.4: several outputs -> 24 bus mask (255 = all wired outputs, 8000) */
                unsigned m = 0;
                for (unsigned j = 1; j < na; j++) m |= a[j] == 255 ? 0x8000u : 1u << a[j];
                b[0] = 0x24; b[1] = (uint8_t)v; b[2] = (uint8_t)(m >> 8); b[3] = (uint8_t)m; bl = 4;
            }
            break;
        case K_SPK: b[0] = 0x3C; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; b[3] = (uint8_t)a[2]; b[4] = (uint8_t)(na > 3 ? a[3] : 8); bl = 5; break;
        case K_ROOM: b[0] = 0x3D; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; b[3] = deg_byte(a[2]); b[4] = (uint8_t)(na > 3 ? a[3] : 8); bl = 5; break;
        case K_SPKVOL: b[0] = 0x3E; b[1] = (uint8_t)v; b[2] = (uint8_t)a[1]; b[3] = (uint8_t)a[2]; bl = 4; break;
        case K_ANGLE: b[0] = 0x3F; b[1] = (uint8_t)v; b[2] = deg_byte(a[1]); bl = 3; break;
        /* 1.4 bus placement: 25 bus mode pos */
        case K_BUSFRONT: b[0] = 0x25; b[1] = (uint8_t)v; b[2] = 0; b[3] = 0; bl = 4; break;
        case K_BUSFILL: b[0] = 0x25; b[1] = (uint8_t)v; b[2] = 3; b[3] = na > 1 && a[1] ? 0xFF : 0xFB; bl = 4; break;
        case K_BUSROOM: b[0] = 0x25; b[1] = (uint8_t)v; b[2] = 1; b[3] = deg_byte(a[1]); bl = 4; break;
        case K_BUSSPK:
            b[0] = 0x25; b[1] = (uint8_t)v; bl = 4;
            if (na == 2) { b[2] = 2; b[3] = (uint8_t)a[1]; break; }                  /* one speaker */
            b[2] = 3; b[3] = 0; for (unsigned j = 1; j < na; j++) b[3] |= (uint8_t)(1u << a[j]);   /* a set */
            break;
        }
        if (o + bl > outmax) { *flags |= AVBT_BAD; break; }
        memcpy(out + o, b, bl); o += bl; cmds++;
    }
    *nout = o;
    return cmds;
}

int avbtext_low_runs(uint8_t c)
{
    int bits[10], runs = 0;
    bits[0] = 0; for (int i = 0; i < 8; i++) bits[1 + i] = (c >> i) & 1; bits[9] = 1;
    for (int i = 0; i < 10; i++) if (!bits[i] && (i == 0 || bits[i - 1])) runs++;
    return runs;
}

/* ------------------------------------------------------------------ modes */
const char *avbmode_name(int mode)
{
    static const char *n[] = { "AUTO", "DETECT", "FAST", "BASIC", "COCOMP3", "MODEM", "PRINTER" };
    return mode >= 0 && mode <= 6 ? n[mode] : "?";
}
static void say(avbmode_t *m, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void say(avbmode_t *m, const char *fmt, ...)
{
    if (!m->ops.log) return;
    char b[200]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    m->ops.log(m->ctx, b);
}
/* BASIC RX line log: off by default (AVB_LOG_BASIC=1/on/yes turns it on). */
static int basic_rx_trace(void)
{
    const char *e = getenv("AVB_LOG_BASIC");
    if (e && (e[0] == '1' || !strcasecmp(e, "on") || !strcasecmp(e, "yes"))) return 1;
    return 0;
}
/* When pair.c is linked, close an open PAIR window on a RESET line (does not
 * forget or disconnect devices). Weak so avbmode tests without pair still link. */
#if defined(__GNUC__)
void pair_on_reset(void) __attribute__((weak));
#else
void pair_on_reset(void);
#endif

static int since(avbmode_t *m, uint32_t t) { return (int)(m->now - t); }

static void set_baud(avbmode_t *m, int b) { if (m->baud != b) { m->baud = b; if (m->ops.set_baud) m->ops.set_baud(m->ctx, b); } }
static void set_brk(avbmode_t *m, int on)
{
    m->brk = on;                      /* always re-applied: a baud change can clear a held break */
    if (m->ops.set_break) m->ops.set_break(m->ctx, on);
}
static int proto(avbmode_t *m, const uint8_t *b, unsigned n) { return n && m->ops.proto ? m->ops.proto(m->ctx, b, n) : 0; }

/* ------------------------------------------------------------------ 1.3 CoCoMp3 frames */
/* DY-SV5W command set with its data lengths (-1 = variable: device + path, at least 2) */
static int dy_len(uint8_t c)
{
    static const signed char L[0x20] = {
        /*00*/ -2, 0, 0, 0, 0, 0, 0, 2, -1, 0, 0, 1, 0, 0, 0, 0,
        /*10*/ 0, 0, 0, 1, 0, 0, 3, -1, 1, 2, 1, -3, 0, -2, -2, 2 };
    return c < 0x20 ? L[c] : -2;     /* -2 = not a command, -3 = combination: 2..254 bytes */
}
int avbdy_frame_ok(const uint8_t *f, unsigned n, int strict)
{
    if (n < 4 || f[0] != 0xAA || n != (unsigned)f[2] + 4u) return 0;
    uint8_t s = 0;
    for (unsigned i = 0; i + 1 < n; i++) s = (uint8_t)(s + f[i]);
    if (s != f[n - 1]) return 0;
    if (!strict) return 1;
    int L = dy_len(f[1]);
    return L >= 0 ? f[2] == L : L == -1 ? f[2] >= 2 : L == -3 ? f[2] >= 2 : 0;
}
int avbdfp_frame_ok(const uint8_t *f, unsigned n)
{
    if ((n != 10 && n != 8) || f[0] != 0x7E || f[1] != 0xFF || f[2] != 0x06 || f[4] > 1 || f[n - 1] != 0xEF) return 0;
    if (n == 8) return 1;
    unsigned s = 0;
    for (int i = 1; i <= 6; i++) s += f[i];
    return (uint16_t)(0x10000u - s) == (uint16_t)(f[7] << 8 | f[8]);
}
/* one byte of a frame being collected in m->fr: 1 = DY frame complete, 2 = DFPlayer frame complete,
 * 0 = need more, -1 = not a frame (the bytes are still in m->fr for the caller) */
static int fr_feed(avbmode_t *m, uint8_t d, int strict)
{
    if (m->nfr >= sizeof m->fr) return -1;
    m->fr[m->nfr++] = d; m->fr_t = m->now;
    unsigned n = m->nfr; const uint8_t *f = m->fr;
    if (f[0] == 0xAA) {
        if (n >= 2 && strict && dy_len(f[1]) == -2) return -1;
        if (n >= 3) {
            if (strict) {
                int L = dy_len(f[1]);
                if ((L >= 0 && f[2] != L) || (L < 0 && f[2] < 2)) return -1;
            }
            if (n == (unsigned)f[2] + 4u) return avbdy_frame_ok(f, n, strict) ? 1 : -1;
        }
        return 0;
    }
    if (f[0] == 0x7E) {
        if ((n >= 2 && f[1] != 0xFF) || (n >= 3 && f[2] != 0x06) || (n >= 5 && f[4] > 1)) return -1;
        if (n == 8 && f[7] == 0xEF) return !strict && avbdfp_frame_ok(f, 8) ? 2 : -1;  /* no-checksum form: only once locked */
        if (n == 10) return avbdfp_frame_ok(f, 10) ? 2 : -1;
        return 0;
    }
    return -1;
}

static void leave_dy(avbmode_t *m)
{
    if (m->mode == AVBM_DY) { m->nfr = 0; if (m->dy_ops.mode) m->dy_ops.mode(m->ctx, 0); }
}
static void leave_modem(avbmode_t *m);
static void leave_printer(avbmode_t *m);
static void enter_auto(avbmode_t *m, const char *why);
static void enter_basic(avbmode_t *m, int baud, int first_lost, const char *why);
static void enter_dy(avbmode_t *m, const char *why)
{
    leave_printer(m); leave_modem(m);
    int was = m->mode == AVBM_DY;
    set_baud(m, DY_BAUD); set_brk(m, m->dy_hold);
    m->mode = AVBM_DY; m->mode_t = m->dy_t = m->now; m->last_rx = m->now;
    m->sticky_baud = 0; m->bad_bursts = 0;
    m->det_t0 = 0; m->det_dy = 0; m->det_err = m->det_nz = m->det_clean = 0; m->origin = -1;
    m->nline = 0; m->line_bad = 0; m->line_first = 0; m->nfr = 0; m->nhold = 0;
    if (!was) { m->n_dy++; if (m->dy_ops.mode) m->dy_ops.mode(m->ctx, 1); }
    say(m, "link: COCOMP3 %d (%s)", DY_BAUD, why);
}


static void modem_ev(avbmode_t *m, int ev, const void *d, unsigned n)
{
    if (m->ops.modem) m->ops.modem(m->ctx, ev, (const uint8_t *)d, n);
}
static void leave_modem(avbmode_t *m)
{
    if (m->mode != AVBM_MODEM) return;
    m->mode = AVBM_AUTO;
    modem_ev(m, AVBM_MEV_LEAVE, 0, 0);
}
static void printer_ev(avbmode_t *m, int ev, const void *d, unsigned n)
{
    if (m->ops.printer) m->ops.printer(m->ctx, ev, (const uint8_t *)d, n);
}
static void leave_printer(avbmode_t *m)
{
    if (m->mode != AVBM_PRINTER) return;
    m->mode = AVBM_AUTO;
    printer_ev(m, AVBM_MEV_LEAVE, 0, 0);
}
static void enter_printer(avbmode_t *m, const char *line); /* after enter_basic */
static void enter_modem(avbmode_t *m, const char *line)
{
    int rate = modem_line_rate(line);
    if (rate == -2) rate = 0;                  /* AT line or plain text: keep the current speed */
    leave_dy(m);
    set_brk(m, 0);
    if (m->mode != AVBM_FAST && m->mode != AVBM_AUTO && m->ops.pulse) m->ops.pulse(m->ctx); /* finish PRINT #-2 */
    if (rate < 0) {
        /* invalid MODEM n: ERROR at the old speed, READY held again, stay in BASIC */
        modem_ev(m, AVBM_MEV_ENTER, line, line ? (unsigned)strlen(line) : 0);
        set_brk(m, 1);
        say(m, "link: MODEM rejected (not a standard rate); still BASIC at %d", m->baud);
        return;
    }
    if (m->mode != AVBM_MODEM) { m->modem_from = m->mode; m->modem_baud = m->baud; }
    m->mode = AVBM_MODEM; m->mode_t = m->now; m->last_rx = m->now;
    m->listening = 0; m->pulse_soon = 0; m->lprobe = 0; m->lamb = 0; m->lis_try = 0; m->tentative = 0;
    m->nline = 0; m->line_bad = 0; m->det_t0 = 0;
    m->modem_brk_t = m->modem_brk_last = 0;
    m->modem_brk_err = m->modem_brk_nz = m->modem_brk_clean = 0;
    m->modem_rx_t = 0;
    /* OK is sent at the old speed (MEV_ENTER), then the UART switches to n if given */
    modem_ev(m, AVBM_MEV_ENTER, line, line ? (unsigned)strlen(line) : 0);
    if (rate > 0 && rate != m->baud) set_baud(m, rate);
    say(m, "link: MODEM at %d", m->baud);
}
static void modem_hang_restore(avbmode_t *m, int to_auto)
{
    int from = m->modem_from, baud = m->modem_baud ? m->modem_baud : m->baud;
    leave_modem(m);
    if (!to_auto && from == AVBM_BASIC) enter_basic(m, baud, 0, "modem AT+EXIT");
    else enter_auto(m, to_auto ? "modem RESET" : "modem exit");
}
static void enter_auto(avbmode_t *m, const char *why)
{
    if (m->dy_home) { enter_dy(m, why); return; }
    leave_printer(m); leave_modem(m); leave_dy(m);
    set_baud(m, m->fast_baud); set_brk(m, 0);
    m->sticky_baud = 0; m->bad_bursts = 0;
    m->mode = AVBM_AUTO; m->lwin = 0; m->lalt = 0; m->nhold = 0; m->mode_t = m->now; m->ready_ok = 0; m->tentative = 0; m->listening = 0; m->pulse_soon = 0; m->lprobe = 0; m->lamb = 0; m->lis_try = 0;
    m->last_pulse = m->now - (m->pulse_ms > 30 ? m->pulse_ms - 30 : 0);   /* first pulse in ~30 ms */
    say(m, "link: AUTO (%s)", why);
}
static void enter_fast(avbmode_t *m, const char *why)
{
    leave_printer(m); leave_modem(m); leave_dy(m);
    set_baud(m, m->fast_baud); set_brk(m, 0);
    m->mode = AVBM_FAST; m->mode_t = m->now; m->last_rx = m->now; m->tentative = 0;
    m->listening = 0; m->listen_baud = 0; m->lprobe = 0; m->lamb = 0; m->lis_try = 0; m->lost_pre = 0;   /* a machine-code program: no more BASIC listening */
    m->sticky_baud = 0; m->bad_bursts = 0; m->redetect_until = 0;
    say(m, "link: FAST %d (%s)", m->fast_baud, why);
}
static void session_start(avbmode_t *m)
{
    if (m->ev_fn) m->ev_fn(m->ev_ctx, AVBM_EV_SESSION);
}
static void enter_basic(avbmode_t *m, int baud, int first_lost, const char *why)
{
    /* Power requests may only recover bytes spent detecting a fresh
     * READY-synchronised BASIC transmission, never a later noisy line.
     * One 600-baud character spans a USB pulse, two can fit at 9600. */
    unsigned samples = m->power_samples;
    m->power_loss = 0;
    if (first_lost && m->ready_ok && !m->listening && !m->lost_pre &&
        ((m->mode == AVBM_DETECT && m->origin == AVBM_AUTO) || m->mode == AVBM_AUTO)
        && since(m, m->ready_t) <= AVBM_9600_SYNC_USB)
        m->power_loss = (baud == 9600 && m->weak && samples >= 4) ? 2 : 1;
    int fresh = m->mode != AVBM_BASIC;                  /* a program started: not a re-detection inside one */
    leave_printer(m); leave_modem(m); leave_dy(m);
    set_baud(m, baud); set_brk(m, 1);
    m->mode = AVBM_BASIC; m->mode_t = m->now; m->last_rx = m->now;
    m->sticky_baud = 0; m->bad_bursts = 0; m->redetect_until = 0; m->det_gb = 0;   /* REV-16: sticky after the first good line */
    m->nline = 0; m->line_bad = 0; m->line_first = first_lost; m->first_baud = baud; m->tentative = 0;
    m->first_runs = m->weak ? 0 : (int)m->det_err;      /* USB: the event count says nothing about the letter */
    /* USB: letters lost while detecting = characters inside the detect window. One BASIC character lasts
     * 10 bits (16.7 ms at 600), so a 13 ms burst of breaks is one letter; 6 ms of slack for ms rounding. */
    {
        int span = m->det_t0 ? (int)(m->det_last - m->det_t0) : 0;
        if (span < 0) span = 0;
        int mx = 1 + (span + 6) * baud / 10000;
        if (m->lost_pre && since(m, m->lost_t) < 1500) mx += (int)m->lost_pre;    /* REV-11: letters spent on a failed probe */
        m->first_max = mx > AVBM_FIRST_MAX ? AVBM_FIRST_MAX : mx;
    }
    m->lost_pre = 0; m->lis_try = 0; m->lprobe = 0; m->sw_bad = 0;
    m->det_t0 = 0; m->det_err = m->det_nz = m->det_clean = 0; m->origin = -1;
    m->n_detect++;
    say(m, "link: BASIC %d (%s)", baud, why);
    if (fresh) session_start(m);
}
static void enter_printer(avbmode_t *m, const char *line)
{
    leave_dy(m);
    leave_modem(m);
    /* Only the BASIC printer transport needs continuous READY. */
    if (m->mode != AVBM_PRINTER) { m->printer_from = m->mode; m->printer_baud = m->baud; }
    set_brk(m, m->printer_from == AVBM_BASIC);
    m->mode = AVBM_PRINTER; m->mode_t = m->now; m->last_rx = m->now;
    m->listening = 0; m->pulse_soon = 0; m->lprobe = 0; m->lamb = 0; m->lis_try = 0; m->tentative = 0;
    m->nline = 0; m->line_bad = 0; m->det_t0 = 0;
    printer_ev(m, AVBM_MEV_ENTER, line, line ? (unsigned)strlen(line) : 0);
    say(m, "link: PRINTER at %d", m->baud);
}
static void printer_restore(avbmode_t *m)
{
    int baud = m->printer_baud ? m->printer_baud : m->baud;
    int from = m->printer_from;
    leave_printer(m);
    if (from == AVBM_BASIC) enter_basic(m, baud, 0, "printer AT+EXIT");
    else enter_auto(m, "printer exit");
}
/* Called after the parser lock is released. The existing event handlers
 * retain ownership of device access, power policy and cleanup. */
static void reset_session(avbmode_t *m)
{
    m->listen_baud = 0;
    m->redetect_until = 0;
    enter_auto(m, "RESET");
    if (m->ev_fn) m->ev_fn(m->ev_ctx, AVBM_EV_RESET);
    if (pair_on_reset) pair_on_reset();
}

static int apply_control(avbmode_t *m, const uint8_t *d, unsigned n)
{
    char line[32];
    if (!n || (m->mode != AVBM_FAST && m->mode != AVBM_AUTO) || m->baud != 38400)
        return 0;
    switch (d[0]) {
    case 1:
        if (n != 1) return 0;
        reset_session(m);
        return AVBM_PROTO_SWITCH;
    case 2: case 3:
        /* Distinct confirmations prevent a changed selector from turning
         * a reboot into a shutdown. Neither bypasses AVB_ALLOW_POWER. */
        if (d[0] == 2 ? (n != 8 || memcmp(d+1, "OFF NOW", 7))
                      : (n != 11 || memcmp(d+1, "REBOOT NOW", 10))) return 0;
        if (m->ev_fn) m->ev_fn(m->ev_ctx, d[0] == 2 ? AVBM_EV_POWEROFF : AVBM_EV_REBOOT);
        return 0;
    case 4: {
        if (!m->ops.modem || (n != 1 && n != 4)) return 0;
        int rate = n == 1 ? m->baud : ((int)d[1]<<16) | ((int)d[2]<<8) | d[3];
        if (!modem_is_rate(rate)) return 0;
        snprintf(line, sizeof line, "MODEM %d", rate);
        enter_modem(m, line);
        return AVBM_PROTO_SWITCH;
    }
    case 5:
        if (!m->ops.printer || n > 9) return 0;
        for (unsigned i = 1; i < n; ++i) {
            unsigned c = d[i];
            if (!(('A' <= c && c <= 'Z') || ('a' <= c && c <= 'z') ||
                  ('0' <= c && c <= '9'))) return 0;
        }
        if (n == 1) enter_printer(m, "PRINTER");
        else {
            snprintf(line, sizeof line, "PRINTER '%.*s'", (int)n-1, (const char *)d+1);
            enter_printer(m, line);
        }
        return AVBM_PROTO_SWITCH;
    case 6:
        if (n != 2 || d[1] > 1) return 0;
        printer_ev(m, AVBM_MEV_TICK, d[1] ? "ON" : "OFF", d[1] ? 2 : 3);
        return 0;
    default: return 0;
    }
}

static void enter_detect(avbmode_t *m, int origin)
{
    m->origin = origin; m->mode = AVBM_DETECT; m->det_dy = 0;
    m->det_t0 = m->det_last = m->now; m->det_err = m->det_nz = m->det_clean = 0; m->det_nbuf = 0;
    m->det_sync_ms = origin == AVBM_AUTO && m->ready_ok ? since(m, m->ready_t) : -1;
    m->det_sync = m->weak && m->det_sync_ms >= 0 && m->det_sync_ms <= AVBM_SYNC_MS;
    if (origin == AVBM_AUTO) { memcpy(m->det_buf, m->hold, m->nhold); m->det_nbuf = m->nhold; m->nhold = 0; }
    else if (origin == AVBM_FAST && m->ops.proto_reset) m->ops.proto_reset(m->ctx);
}
static void det_add(avbmode_t *m, uint8_t d, int kind)
{
    m->det_last = m->now;
    if (m->weak && m->det_sync && !kind && !d) kind = 2;   /* USB, right after READY: a 600-baud low run whose break flag got lost */
    if (kind) { m->det_err++; if (kind == 1 && d) m->det_nz++; }
    else { m->det_clean++; if (m->det_nbuf < sizeof m->det_buf) m->det_buf[m->det_nbuf++] = d; }
    /* 1.3: longer than one BASIC character and not 600-baud BREAKs = a CoCoMp3 program bit-banging at
     * 9600 (600-baud BASIC gives only zero BREAKs, FAST gives no errors). It waits for its reply right after the frame and reads a mark line as zero bytes ("not
     * connected", no retry), so hold BREAK now: it then times out and retries the query. */
    if (m->dy_on && !m->det_dy && (m->det_nz || m->det_clean >= 2) && m->det_err >= 2 && m->det_err + m->det_clean >= DY_MIN_EVENTS) {
        m->det_dy = 1;
        if (m->dy_hold) set_brk(m, 1);
    }
}


/* When AUTO runs a protocol 1.x command, the FAST reason line names the opcode and, for an SFX
 * short, the sample number, so a 9600 BASIC MODE line misread at 38400 is visible (one line per
 * AUTO-to-FAST entry, not per byte). Compact shorts are 80-FF (SFX n = opcode & 7F); 01 n is SFX n;
 * a 7E frame is logged as "frame XX". */
static void proto_cmd_why(const uint8_t *b, unsigned n, char *o, unsigned om)
{
    if (n && (b[0] & 0x80))
        snprintf(o, om, "protocol 1.x command, opcode %02X (SFX %u)", b[0], (unsigned)(b[0] & 0x7F));
    else if (n >= 3 && b[0] == 0x7E)
        snprintf(o, om, "protocol 1.x command, frame %02X", b[2]);
    else if (n >= 2 && b[0] == 0x01)
        snprintf(o, om, "protocol 1.x command, opcode 01 (SFX %u)", b[1]);
    else if (n)
        snprintf(o, om, "protocol 1.x command, opcode %02X", b[0]);
    else
        snprintf(o, om, "protocol 1.x command");
}


/* 9600-baud text read at 38400 arrives as 0x80/0xF8-family bytes: >= 0x78 with the low 3 bits clear.
 * A whole "BASIC MODE" line, flags dropped by a USB adapter, is a dozen-plus of these in one batch. */
static int is_9600_alias_byte(uint8_t d) { return d >= 0x78 && (d & 7) == 0; }

static int all_9600_alias(const uint8_t *b, unsigned n)
{
    unsigned i;
    if (!n) return 0;
    for (i = 0; i < n; i++) if (!is_9600_alias_byte(b[i])) return 0;
    return 1;
}

static int after_ready(avbmode_t *m, uint32_t burst_t)
{
    int win = m->weak ? AVBM_9600_SYNC_USB : AVBM_9600_SYNC_GPIO;
    return since(m, m->last_pulse) >= 0 && (int)(burst_t - m->last_pulse) <= win;
}

static unsigned find_7e(const uint8_t *b, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++) if (b[i] == 0x7E) return i;
    return n;
}

static int is_unframed_short(const uint8_t *b, unsigned n)
{
    if (!n) return 0;
    if (b[0] & 0x80) return 1;          /* compact SFX 80-FF */
    if (b[0] == 0x01) return 1;         /* 01 n SFX */
    if (b[0] != 0x7E && b[0] != 0) return 1;
    return 0;
}

/* Rate-limited: at most once every 2 s, so a 9600 line misread as many shorts does not flood the journal. */
static void log_ignored_auto_short(avbmode_t *m, const uint8_t *b, unsigned n)
{
    if (m->auto_short_t && since(m, m->auto_short_t) < 2000) return;
    m->auto_short_t = m->now ? m->now : 1;
    if (n && (b[0] & 0x80))
        say(m, "link: AUTO ignored protocol 1.x short, opcode %02X (SFX %u)", b[0], (unsigned)(b[0] & 0x7F));
    else if (n >= 2 && b[0] == 0x01)
        say(m, "link: AUTO ignored protocol 1.x short, opcode 01 (SFX %u)", b[1]);
    else if (n)
        say(m, "link: AUTO ignored protocol 1.x short, opcode %02X", b[0]);
    else
        say(m, "link: AUTO ignored protocol 1.x short");
}

/* AUTO: a 7E frame is taken (and enters FAST). Unframed shorts are not executed; they are logged. */
static int auto_take_frame(avbmode_t *m, const uint8_t *b, unsigned n)
{
    unsigned i = find_7e(b, n);
    char why[72];
    int r;
    if (i >= n) {
        if (is_unframed_short(b, n)) log_ignored_auto_short(m, b, n);
        return 0;
    }
    r = proto(m, b + i, n - i);
    if (r & AVBM_PROTO_SWITCH) return 1;
    if (r & AVBM_PROTO_RAN) {
        proto_cmd_why(b + i, n - i, why, sizeof why);
        enter_fast(m, why);
        return 1;
    }
    return 0;
}

static void flush_hold(avbmode_t *m)
{
    /* A 9600-baud character (or a whole line, USB-batched) read at 38400 arrives as clean
     * 0x80/0xF8-family bytes, often with no framing flag on a PL2303. If that burst starts after a
     * READY pulse it is BASIC (1.2 ROM sends as soon as it sees READY), not a machine-code program.
     * No 4-byte cap: "BASIC MODE" is a dozen-plus bytes in one URB. Window is 100 ms on USB, 10 ms
     * on GPIO (was 50 / 3). */
    if (all_9600_alias(m->hold, m->nhold) && after_ready(m, m->hold_t)) {
        m->det_err = 0; m->nhold = 0;
        enter_basic(m, 9600, 1, "9600 character after READY pulse");
        return;
    }
    /* AUTO: do not execute unframed shorts (80-FF, 01 n, other bare opcodes). Only a 7E frame is
     * honoured (CoCoWar sends those from AUTO too, then the 2C/2D handshake; compact SFX come after
     * the ML hello, in FAST). */
    /* A USB packet boundary or a short quiet gap can split a frame. Keep
     * the sync byte, length and payload together until the checksum arrives.
     * Otherwise the next flush would discard the tail as unframed shorts. */
    unsigned start = find_7e(m->hold, m->nhold);
    unsigned have = m->nhold - start;
    if (have && (have < 2 || have < 4u + m->hold[start + 1])) {
        if (since(m, m->hold_last) > FRAME_GAP_MS) { m->nhold = 0; return; }
        if (start) memmove(m->hold, m->hold + start, have);
        m->nhold = have;
        return;
    }
    auto_take_frame(m, m->hold, m->nhold);
    m->nhold = 0;
}

static void classify(avbmode_t *m)
{
    int span = (int)(m->det_last - m->det_t0);
    unsigned total = m->det_err + m->det_clean;
    if (m->weak) say(m, "link: USB detect: %u breaks, %u framing errors, %u bytes, %d ms, first %d ms after READY",
                     m->det_err - m->det_nz, m->det_nz, m->det_clean, span, m->det_sync_ms);
    /* A READY-synced burst whose clean bytes are 80/F8-family is 9600 BASIC, even if it is longer
     * than one character (USB can batch a whole line) or looked like a CoCoMp3 stream. CoCoMp3 does
     * not wait for READY. Lone-BREAK hello / 600-baud "breaks only" are handled below. */
    if (m->origin == AVBM_AUTO && after_ready(m, m->det_t0)
        && (m->det_nbuf == 0 || all_9600_alias(m->det_buf, m->det_nbuf))
        && !(m->det_err >= 1 && !m->det_nz && !m->det_clean)
        && (m->det_nz || m->det_clean || m->det_nbuf)) {
        m->det_nbuf = 0;
        enter_basic(m, 9600, 1, "9600 character after READY pulse");
        return;
    }
    if (m->det_dy) {
        say(m, "link: 9600 binary burst (%u errors, %u bytes, %d ms)", m->det_err, m->det_clean, span);
        m->det_nbuf = 0;
        enter_dy(m, "CoCoMp3 / DFPlayer program at 9600");
    } else if (m->det_err == 1 && !m->det_nz && !m->det_clean && m->det_sync) {
        /* USB: BASIC sends only right after READY; the adapter showed just one of its low runs */
        m->n_sync_basic++;
        enter_basic(m, 600, 1, "BASIC character right after READY (USB adapter)"); m->tentative = 1;
    } else if (m->det_err == 1 && !m->det_nz && !m->det_clean) {
        m->n_hello++;
        enter_fast(m, "ML hello (one long BREAK)");
    } else if (m->det_err >= 2 && !m->det_nz && !m->det_clean && span >= 2) {
        enter_basic(m, 600, 1, "breaks only, slow");
    } else if (m->det_err >= 1 && total <= 6 && span <= 2 && !(m->weak && m->origin == AVBM_FAST)) {
        /* (USB: not from FAST - there it is a 38400 frame with a misplaced break flag) */
        enter_basic(m, 9600, 1, "short burst with framing errors");
    } else {                                           /* line noise: carry on as before */
        int origin = m->origin;
        say(m, "link: noise (%u errors, %u bytes) ignored", m->det_err, m->det_clean);
        if (origin == AVBM_FAST) { m->mode = AVBM_FAST; m->last_rx = m->now; }
        else { m->mode = AVBM_AUTO; }
        /* AUTO: honour a 7E frame only (never unframed SFX shorts). USB still skips a replay of
         * random bytes around a late break flag; a clean 7E in the buffer is safe to take. */
        if (origin == AVBM_AUTO) auto_take_frame(m, m->det_buf, m->det_nbuf);
        else if (!m->weak) proto(m, m->det_buf, m->det_nbuf);
        m->det_nbuf = 0;
    }
}
/* REV-16: the sticky speed is lost: look again (USB: the alternating windows, old speed first, for at most
 * AVBM_REDETECT_MS; then plain detection) */
static void sticky_lost(avbmode_t *m, const char *why)
{
    int old = m->sticky_baud;
    m->n_escape++; m->n_sticky_lost++;
    say(m, "link: speed lost (was BASIC %d: %s): looking again", old, why);
    m->listen_baud = old; m->redetect_until = m->now + AVBM_REDETECT_MS;
    m->nline = 0; m->line_bad = 0; m->line_first = 0;
    enter_auto(m, "other speed");
}
static void classify_basic(avbmode_t *m)
{
    unsigned bad = m->det_err + m->det_gb;
    if (m->weak && m->tentative && (m->det_err >= 2 || m->det_nz)) { m->n_hello++; enter_fast(m, "garbage before the first BASIC line: ML program after its hello"); }
    else if (m->det_err == 1 && !m->det_nz && !m->det_clean && !m->det_gb) { m->n_hello++; enter_fast(m, "ML hello (one long BREAK)"); }
    else if (m->sticky_baud) {
        /* REV-16: one or two bad bytes are line noise (the line they hit is dropped, quietly); 3+ in one burst (R1),
         * or a second small bad burst within 10 s with no good line between (R2), is another speed */
        if (bad >= AVBM_R1_BAD) sticky_lost(m, "bad bytes in a burst");
        else if (bad && m->bad_bursts && since(m, m->bad_t) <= AVBM_R2_MS) sticky_lost(m, "two bad bursts within 10 s");
        else if (bad) { m->bad_bursts = 1; m->bad_t = m->now; }
        if (m->mode == AVBM_BASIC && !m->nline) m->line_bad = 0;   /* noise alone (no text before it): the next line is clean */
    }
    else if (m->det_err >= 2) { m->n_escape++; m->listen_baud = 0; enter_auto(m, "framing errors: different speed"); }
    else say(m, "link: BASIC line noise ignored");
    m->det_t0 = 0; m->det_gb = 0;
}
static void classify_dy(avbmode_t *m)
{
    if (m->dy_home) say(m, "link: COCOMP3 line noise ignored (%u errors)", m->det_err);
    else if (m->det_err == 1 && !m->det_nz && !m->det_clean) { m->n_hello++; enter_fast(m, "ML hello (one long BREAK)"); }
    else if (m->det_err >= 2 && since(m, m->dy_t) >= DY_GRACE_MS) { m->n_escape++; enter_auto(m, "framing errors: different speed"); }
    else say(m, "link: COCOMP3 line noise ignored");
    m->det_t0 = 0;
}

static int line_is_at(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char a = *s, t = s[1];
    if (a >= 'a' && a <= 'z') a = (char)(a - 32);
    if (t >= 'a' && t <= 'z') t = (char)(t - 32);
    return a == 'A' && t == 'T';
}
static void run_line(avbmode_t *m)
{
    uint8_t out[AVBM_OUT_MAX]; unsigned no = 0, fl = 0;
    m->line[m->nline] = 0;
    if (line_is_at(m->line)) { enter_modem(m, m->line); return; }
    int c = avbtext_parse(m->line, out, sizeof out, &no, &fl);
    if (m->line_first && m->weak) {
        /* USB: up to first_max letters may be gone (or none). Every reading - the line as it is, or with
         * the start of one keyword put back so that the line then begins with that whole keyword (audio or
         * video) - that parses is a candidate; run it only if they all mean the same ("L 9" could be
         * LOOP 9 or, with "VO" lost, VOL 9: dropped when two letters could be gone, never played wrong).
         * A whole keyword glued in front ("STOP" + "MODE 2") is not a reading. */
        char t[AVBM_LINE_MAX + 2], u[AVBM_LINE_MAX + 2], restored[AVBM_LINE_MAX + 2]; int hits = 0, cb = 0, asis = 0; uint8_t o2[AVBM_OUT_MAX], best[AVBM_OUT_MAX]; unsigned n2 = 0, f2 = 0, nb = 0, fb = 0;
        unsigned nu = 0; int quoted = 0;
        for (unsigned i = 0; i < m->nline && nu < sizeof u - 1; i++) {   /* as the parser sees it */
            char ch = m->line[i];
            if (ch == 39) quoted = !quoted;
            if (!quoted && (ch == ' ' || ch == '\t')) continue;
            if (!quoted && ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
            u[nu++] = ch;
        }
        u[nu] = 0;
        if (c && !(fl & AVBT_BAD)) { hits = 1; asis = 1; memcpy(best, out, no); nb = no; fb = fl; cb = c; }
        unsigned nkw = sizeof kws / sizeof kws[0], nvw = sizeof video_words / sizeof video_words[0];
        unsigned nextra = (unsigned)(sizeof first_line_extra / sizeof first_line_extra[0]);
        for (unsigned k = 0; k < nkw + nvw + nextra && hits < 2; k++) {
            const char *kw;
            if (k < nkw) {
                kw = kws[k].kw;
                /* 1.4 sound words are never a useful first line, and "WAITS" + "FX 1" would make a lost-"S"
                 * "FX 1" mean SFX 1 or WAIT SFX 1 */
                if (kws[k].k == K_WAITSFX || kws[k].k == K_BUSPAN || kws[k].k == K_VOICEVOL) continue;
            } else if (k < nkw + nvw) {
                kw = video_words[k - nkw].word;
                /* Every truncated PMODE is also MODE or a suffix of MODE.
                 * Preserve legacy detection. Send BASIC MODE before PMODE on a cold link. */
                if (!strcmp(kw,"PMODE")) continue;
                /* Avoid reconstructing ambiguous suffixes (e.g. RGB from INKRGB). */
                if (video_words[k - nkw].op == 0x41 && video_words[k - nkw].sub >= 0x93
                    && video_words[k - nkw].sub <= 0x97) continue;
                /* SAVE / LOAD / SAY are not keywords of this table, so a lost "S" never makes "AVE" a SAVE */
                /* Sprite words and questions are never a useful first line (MODE / BASIC MODE is), and HIDE's
                 * "DE" suffix would make "DE 2:CLS..." equally MODE 2 or HIDE 2. */
                if (video_words[k - nkw].op == 0x44 || video_words[k - nkw].op == 0x48 || video_words[k - nkw].op == 0x7E
                    || video_words[k - nkw].sub == 0x10 || video_words[k - nkw].sub == 0x13
                    || video_words[k - nkw].sub == 0x15 || video_words[k - nkw].sub == 0x19
                    || video_words[k - nkw].sub == 0x1A) continue;
            } else {
                kw = first_line_extra[k - nkw - nvw];
            }
            size_t L = strlen(kw);
            for (size_t j = 1; j < L && j <= (size_t)m->first_max && hits < 2; j++) {
                if (strncmp(u, kw + j, L - j)) continue;                 /* line must go on with the rest of kw */
                if (j + m->nline + 1 > sizeof t) break;
                memcpy(t, kw, j); memcpy(t + j, m->line, m->nline + 1);
                int c2 = avbtext_parse(t, o2, sizeof o2, &n2, &f2);
                if (!c2 || (f2 & AVBT_BAD)) continue;
                /* The raw parser still requires whitespace and NOW in full.
                 * Never extrapolate these requests using the wider text limit. */
                if (f2 & (AVBT_POWEROFF | AVBT_REBOOT)) {
                    if (j != m->power_loss) continue;
                    if (m->first_baud == 9600 && f2 != m->power_hint) continue;
                }
                if (hits && n2 == nb && f2 == fb && !memcmp(o2, best, n2)) continue;   /* same meaning */
                hits++; asis = 0; memcpy(best, o2, n2); nb = n2; fb = f2; cb = c2;
                memcpy(restored, t, strlen(t) + 1);
            }
        }
        m->line_first = 0;
        if (hits != 1) {
            say(m, "link: BASIC first line \"%s\" dropped (%s)", m->line, hits ? "letters lost while detecting: more than one meaning" : "letters lost while detecting");
            return;
        }
        if (!asis) {
            memcpy(out, best, nb); no = nb; fl = fb; c = cb;
            /* REV-17c: honour arguments (MODEM n) from the restored text, not the cropped line */
            { unsigned L = (unsigned)strlen(restored); if (L > AVBM_LINE_MAX) L = AVBM_LINE_MAX;
              memcpy(m->line, restored, L); m->line[L] = 0; m->nline = L; }
            say(m, "link: BASIC first line \"%s\" restored", m->line);
        }
    } else if (m->line_first && (!c || (fl & AVBT_BAD))) {
        /* the first character of the first line was spent on speed detection: try to put it back */
        static const char cand[] = "SMVLBRPOA";   /* 1.3: OUT/OUTVOL, ANGLE */
        char t[AVBM_LINE_MAX + 2], restored[AVBM_LINE_MAX + 2]; int hits = 0, cb = 0; uint8_t o2[AVBM_OUT_MAX], best[AVBM_OUT_MAX]; unsigned n2 = 0, f2 = 0, nb = 0, fb = 0;
        for (const char *p = cand; *p; p++) {
            if (m->first_baud == 600 && m->first_runs &&      /* at 600 the lost letter's low-run count is known */
                avbtext_low_runs((uint8_t)*p) != m->first_runs && avbtext_low_runs((uint8_t)(*p + 32)) != m->first_runs) continue;
            t[0] = *p; memcpy(t + 1, m->line, m->nline + 1);
            int c2 = avbtext_parse(t, o2, sizeof o2, &n2, &f2);
            if (c2 && !(f2 & AVBT_BAD)) { hits++; memcpy(best, o2, n2); nb = n2; fb = f2; cb = c2; memcpy(restored, t, strlen(t) + 1); }
        }
        m->line_first = 0;
        if (hits != 1) { say(m, "link: BASIC first line \"%s\" dropped (first letter lost while detecting)", m->line); return; }
        memcpy(out, best, nb); no = nb; fl = fb; c = cb;
        { unsigned L = (unsigned)strlen(restored); if (L > AVBM_LINE_MAX) L = AVBM_LINE_MAX;
          memcpy(m->line, restored, L); m->line[L] = 0; m->nline = L; }
        say(m, "link: BASIC first line \"%s\" restored", m->line);
    }
    m->line_first = 0; m->tentative = 0; m->lis_try = 0;
    m->n_lines++;
    if (basic_rx_trace()) {
        const char *shown = m->line;
        char buf[88];
        if (!strncasecmp(m->line, "PAIR PIN", 8) || !strncasecmp(m->line, "PAIRPIN", 7))
            shown = "PAIR PIN *";
        else if (m->nline > 80) {
            snprintf(buf, sizeof buf, "%.77s...", m->line);
            shown = buf;
        }
        say(m, "BASIC: rx \"%s\" (%u bytes at %d baud)", shown, m->nline, m->baud);
    }
    if (no) { proto(m, out, no); m->n_cmds += (unsigned)c; }
    if (fl & AVBT_HELLO) say(m, "link: BASIC MODE at %d", m->baud);
    if ((c && !(fl & AVBT_BAD)) || (fl & AVBT_HELLO)) {
        /* REV-16: a good line confirms the speed: sticky from now on (no idle drop unless -I) */
        if (m->sticky_baud != m->baud && !m->basic_idle_ms) say(m, "link: speed %d confirmed: kept until BAUD, RESET, a hello or another speed", m->baud);
        m->sticky_baud = m->baud; m->bad_bursts = 0; m->redetect_until = 0; m->listen_baud = 0;
    }
    if (fl & (AVBT_B600 | AVBT_B9600)) {
        int nb = (fl & AVBT_B600) ? 600 : 9600;
        if (nb != m->baud) {
            set_baud(m, nb); set_brk(m, 1);           /* a baud change can clear a held break: READY again */
            m->det_t0 = 0; m->det_err = m->det_nz = m->det_clean = 0; m->det_gb = 0; m->sw_bad = 0;
            say(m, "link: BASIC %d (BAUD)", nb);
        }
        m->sticky_baud = nb; m->bad_bursts = 0; m->first_baud = nb;
    }
    if (fl & AVBT_PRN_DBG_ON)  printer_ev(m, AVBM_MEV_TICK, (const uint8_t *)"ON", 2);
    if (fl & AVBT_PRN_DBG_OFF) printer_ev(m, AVBM_MEV_TICK, (const uint8_t *)"OFF", 3);
    if (fl & AVBT_POWEROFF) {
        say(m, "link: BASIC POWEROFF NOW");
        if (m->ev_fn) m->ev_fn(m->ev_ctx, AVBM_EV_POWEROFF);
        return;
    }
    if (fl & AVBT_REBOOT) {
        say(m, "link: BASIC REBOOT NOW");
        if (m->ev_fn) m->ev_fn(m->ev_ctx, AVBM_EV_REBOOT);
        return;
    }
    if (fl & AVBT_RESET) {
        reset_session(m);
    }
    else if ((fl & AVBT_MODEM) && !(fl & AVBT_RESET)) enter_modem(m, m->line);
    else if ((fl & AVBT_PRINTER) && !(fl & AVBT_RESET)) enter_printer(m, m->line);
}

static void dy_text_char(avbmode_t *m, uint8_t d)
{
    /* text between frames in DY mode: a whole valid BASIC line switches to BASIC (BREAK = READY) */
    if (d == 13 || d == 10) {
        if (m->nline && !m->line_bad) {
            uint8_t out[AVBM_OUT_MAX]; unsigned no = 0, fl = 0;
            m->line[m->nline] = 0;
            int c = avbtext_parse(m->line, out, sizeof out, &no, &fl);
            if (c && !(fl & AVBT_BAD)) {
                char keep[AVBM_LINE_MAX + 1]; unsigned kn = m->nline;
                memcpy(keep, m->line, kn + 1);
                enter_basic(m, m->baud, 0, "BASIC text line");
                memcpy(m->line, keep, kn + 1); m->nline = kn;
                run_line(m);
                m->nline = 0; m->line_bad = 0;
                return;
            }
            say(m, "link: COCOMP3: text \"%s\" ignored", m->line);
        }
        m->nline = 0; m->line_bad = 0;
    } else if (d >= 0x20 && d < 0x7F && m->nline < AVBM_LINE_MAX) m->line[m->nline++] = (char)d;
    else m->line_bad = 1;
}
static void line_char(avbmode_t *m, uint8_t d);
static void listen_basic_off(avbmode_t *m, const char *why);
/* a clean byte in BASIC or DY mode: binary frames (only when CoCoMp3 is on) or text */
static void rx_clean(avbmode_t *m, uint8_t d)
{
    uint8_t q[2 * AVBM_DY_FRAME_MAX]; unsigned qn = 1, qi = 0;
    q[0] = d;
    while (qi < qn) {
        uint8_t b = q[qi++];
        int dy = m->mode == AVBM_DY;
        if (m->dy_on && (m->nfr || b == 0xAA || (b == 0x7E && m->dy_dfp))) {
            int r = fr_feed(m, b, !dy);
            if (r == 0) continue;
            uint8_t f[AVBM_DY_FRAME_MAX]; unsigned n = m->nfr;
            memcpy(f, m->fr, n); m->nfr = 0;
            if (r > 0) {
                if (!dy) enter_dy(m, r == 1 ? "valid CoCoMp3 frame at 9600" : "valid DFPlayer frame at 9600");
                m->nline = 0; m->line_bad = 0;
                if (r == 1) { m->n_dy_frames++; if (m->dy_ops.frame) m->dy_ops.frame(m->ctx, f, n); }
                else { m->n_dfp_frames++; if (m->dy_ops.dfplayer) m->dy_ops.dfplayer(m->ctx, f, n); }
                continue;
            }
            /* not a frame: the first byte is text, the others are looked at again (in order) */
            if (dy && f[0] == 0xAA) m->n_dy_bad++;
            unsigned rest = qn - qi;
            if (n - 1 + rest > sizeof q) rest = (unsigned)sizeof q - (n - 1);
            memmove(q + n - 1, q + qi, rest); memcpy(q, f + 1, n - 1); qi = 0; qn = n - 1 + rest;
            b = f[0];
        }
        if (m->mode == AVBM_BASIC && m->lis_try && b != 13 && b != 10 && (b < 0x20 || b >= 0x7F)) {
            listen_basic_off(m, "binary byte before the first line: other speed");
            return;
        }
        if (m->mode == AVBM_BASIC && m->weak && m->tentative && b != 13 && b != 10 && (b < 0x20 || b >= 0x7F)) {
            m->nline = 0; m->line_bad = 0; m->n_hello++;
            enter_fast(m, "binary byte before the first BASIC line: ML program after its hello");
            return;
        }
        if (m->mode == AVBM_DY) dy_text_char(m, b);
        else if (m->dy_on && m->baud == 600 && b >= 0x80) {
            /* BASIC never sends bytes >= 0x80; a 9600 CoCoMp3 frame read at 600 looks like FE/FF */
            /* REV-12: inside a live BASIC session this is most likely the next line at 9600 (AVBJOY after a 600 ROUTE
             * line, no idle between): go straight to BASIC 9600 (the first letters were spent; the usual first-line
             * restore applies). A real CoCoMp3 frame is still recognised at 9600 by rx_clean() (enter_dy on the
             * next valid frame; its retry comes at once). */
            m->det_t0 = 0;
            enter_basic(m, 9600, 0, "binary byte at 600: 9600 text (same BASIC session)");
            session_start(m);     /* a different program is talking now (the speed changed under a stale 600 session) */
            m->line_bad = 1; m->sw_bad = 1;   /* the line it began in is gone (or partial): drop it up to its CR, or after 30 ms of quiet */
            return;                       /* the rest of this burst is 9600 garbage */
        }
        else line_char(m, b);
    }
}
static void line_char(avbmode_t *m, uint8_t d)
{
    if (d == 13 || d == 10) {
        m->sw_bad = 0;
        if (m->nline && !m->line_bad) run_line(m);
        else if (m->nline) { say(m, "link: BASIC line dropped (framing error)"); m->line_first = 0; }
        m->power_loss = 0;
        m->nline = 0; m->line_bad = 0;
    } else if (d >= 0x20 && d < 0x7F && m->nline < AVBM_LINE_MAX) m->line[m->nline++] = (char)d;
    else {
        m->line_bad = 1;
        if (m->sticky_baud && m->mode == AVBM_BASIC && (d < 0x20 || d >= 0x7F)) {   /* REV-16: a non-text byte is a bad byte */
            if (!m->det_t0) { m->det_t0 = m->now ? m->now : 1; m->det_err = m->det_nz = m->det_clean = 0; m->det_gb = 0; }
            m->det_last = m->now; m->det_gb++;
        }
    }
}

/* AUTO after a BASIC session on a USB adapter: the port is at the old BASIC speed around a READY pulse.
 * REV-11: the next line may come at the other speed, so a character here is only a probe. */
static void listen_stop(avbmode_t *m, unsigned lost, const char *why)
{
    /* give up the old speed: normal detection from the next READY pulse (soon), the letters spent count as lost */
    m->listening = 0; m->lprobe = 0; m->lamb = 0; m->listen_baud = 0; m->n_listen_off++;
    if (lost) { m->lost_pre = lost; m->lost_t = m->now; }
    set_baud(m, m->fast_baud);
    /* the character the CoCo has in flight may still arrive (as 38400 garbage): the last READY pulse stays
     * where it was, so the 9600-garbage rule of flush_hold() still sees it as BASIC, not as SFX bytes */
    m->pulse_at = m->now + AVBM_PULSE_SOON_MS; m->pulse_soon = 1;
    say(m, "link: BASIC listening off (%s)", why);
}
static void listen_event(avbmode_t *m, uint8_t d, int kind)
{
    if (m->lamb) { listen_stop(m, 2, "BREAK, then more at the old speed: BASIC at another speed"); return; }
    int text = !kind && ((d >= 0x20 && d < 0x7F) || d == 13 || d == 10);
    if (text) {
        m->lbuf[m->lprobe++] = d;
        if (m->lprobe >= AVBM_PROBE_N || ((d == 13 || d == 10) && m->lprobe >= 2)) {
            uint8_t keep[sizeof m->lbuf]; unsigned n = m->lprobe;
            memcpy(keep, m->lbuf, n);
            m->listening = 0; m->lprobe = 0; m->lost_pre = 0;
            m->n_listen++;
            m->det_err = 0;
            /* REV-12b: after the first window the line's first letter may have gone in a window that showed nothing (or only noise):
             * the first-line rules (up to first_max letters) put it back, or drop an ambiguous line, as after speed detection */
            enter_basic(m, m->win_baud, m->lwin >= 2 || m->lalt, "BASIC text in the READY window (USB adapter)");
            m->lis_try = 1;
            for (unsigned i = 0; i < n; i++) line_char(m, keep[i]);
            return;
        }
        /* not sure yet: let the next character out at once and keep listening a little longer */
        m->listen_until = m->now + AVBM_PROBE_MS;
        if (m->ops.pulse) m->ops.pulse(m->ctx);
        m->last_pulse = m->now; m->ready_t = m->now; m->ready_ok = 1;
        return;
    }
    if (kind == 2 && !m->lprobe) {
        if (m->win_baud <= 600) { m->listening = 0; m->n_hello++; enter_fast(m, "ML hello (BREAK in the READY window)"); return; }
        /* listening at 9600 or more: a 600-baud BASIC character looks like a BREAK, so it may be the other speed or the
         * ML hello. Let one more character out with a READY pulse: more events = BASIC at another speed, quiet = hello */
        m->lamb = 1; m->lamb_t = m->now; m->listen_until = m->now + AVBM_LAMB_MS + AVBM_PROBE_MS;   /* the pulse follows in the tick */
        return;
    }
    /* REV-12b: garbage in the window at the OTHER speed is what a BASIC line at the old speed or at the other speed looks like
     * (this very window cannot read it): ignore it (a few times), the next pulse's window at the old speed or at this speed reads it */
    if (m->win_baud != m->listen_baud && !m->lprobe && m->lalt < 3) { if (!m->lalt_w) { m->lalt++; m->lalt_w = 1; } return; }
    listen_stop(m, m->lprobe + 1, m->lprobe ? "not clean text at the old speed" : "38400 traffic or other speed");
}
/* BASIC entered from the listening window turned out to be the wrong speed: back to AUTO, normal detection */
static void listen_basic_off(avbmode_t *m, const char *why)
{
    unsigned lost = m->nline + 1;
    m->nline = 0; m->line_bad = 0; m->lis_try = 0; m->det_t0 = 0; m->det_err = m->det_nz = m->det_clean = 0;
    m->listen_baud = 0; m->n_listen_off++;
    enter_auto(m, why);
    m->last_pulse = m->now;                    /* in-flight characters arrive as garbage right after this: BASIC, not SFX bytes */
    m->pulse_at = m->now + AVBM_PULSE_SOON_MS; m->pulse_soon = 1;
    m->lost_pre = lost; m->lost_t = m->now;
}
static void modem_wrong_speed(avbmode_t *m, const char *why)
{
    if (!m->modem_ferr_t || since(m, m->modem_ferr_t) >= 2000) {
        say(m, "modem: bytes at wrong speed? (%s)", why);
        m->modem_ferr_t = m->now ? m->now : 1;
    }
}
static void modem_burst_reset(avbmode_t *m)
{
    m->modem_brk_t = m->modem_brk_last = 0;
    m->modem_brk_err = m->modem_brk_nz = m->modem_brk_clean = 0;
}
static void modem_burst_add(avbmode_t *m, uint8_t d, int kind)
{
    if (!m->modem_brk_t) m->modem_brk_t = m->now ? m->now : 1;
    m->modem_brk_last = m->now ? m->now : 1;
    if (kind) { m->modem_brk_err++; if (kind == 1 && d) m->modem_brk_nz++; }
    else m->modem_brk_clean++;
}
/* A BREAK (or framing / following bytes) is watched in modem mode: only a lone long
 * ML-hello BREAK leaves. USB detect and protocol 1.x are never started from here. */
static void modem_burst_classify(avbmode_t *m)
{
    int span = (int)(m->modem_brk_last - m->modem_brk_t);
    if (span < 0) span = 0;
    int no_data = !m->modem_brk_nz && !m->modem_brk_clean;
    int held = since(m, m->modem_brk_t) >= MODEM_HELLO_BREAK_MS;
    /* 1 event + 40 ms quiet (USB often reports a 60 ms hello as one flag), or
     * a stream of BREAK events whose span itself is >= 40 ms (GPIO / some adapters).
     * A short multi-break burst (a 600-baud character is ~13–17 ms) stays. */
    if (no_data && m->modem_brk_err >= 1 && held &&
        (m->modem_brk_err == 1 || span >= MODEM_HELLO_BREAK_MS)) {
        modem_burst_reset(m);
        m->n_hello++;
        leave_modem(m);
        enter_fast(m, "ML hello (long BREAK)");
        return;
    }
    if (m->modem_brk_err >= 2 && !m->modem_brk_nz && !m->modem_brk_clean && span >= 2 && m->baud != 600)
        { char why[80];
          snprintf(why, sizeof why, "looks like 600 baud; modem is at %d", m->baud);
          modem_wrong_speed(m, why); }
    else if (m->modem_brk_clean)
        modem_wrong_speed(m, "short break or garbage");
    else if (m->modem_brk_err)
        modem_wrong_speed(m, "framing errors");
    modem_burst_reset(m);
}

static void on_event(avbmode_t *m, uint8_t d, int kind)
{
    /* Even a CR can be lost to detection. Don't attach a guessed prefix
     * to a later line. Allow one 10-bit character plus USB scheduling. */
    if (m->mode == AVBM_BASIC && m->power_loss &&
        since(m, m->last_rx) > (m->first_baud == 600 ? 28 : 12))
        m->power_loss = 0;
    m->last_rx = m->now;
    switch (m->mode) {
    case AVBM_AUTO:
        if (m->listening) { listen_event(m, d, kind); break; }
        if (m->nhold && since(m, m->hold_last) > FRAME_GAP_MS) {
            flush_hold(m);
            if (m->mode != AVBM_AUTO) { on_event(m, d, kind); break; }
        }
        /* At 4x, R starts with an 80 alias and P with a zero run.
         * Reject a mismatched (or missing) prefix, e.g. a short READY
         * pulse spent on E in EBOOT must not authorize BOOT NOW. */
        m->power_samples = m->nhold + 1;
        if (!m->nhold)
            m->power_hint = d == 0x80 ? AVBT_REBOOT : !d ? AVBT_POWEROFF : 0;
        /* USB: a zero byte on its own is a BREAK whose flag got lost (a 600-baud low run, or the hello);
         * if 38400 bytes follow at once, DETECT hands them to the protocol as before */
        if (m->weak && !kind && !d && !m->nhold) kind = 2;
        if (kind) { enter_detect(m, AVBM_AUTO); det_add(m, d, kind); break; }
        if (!m->nhold) m->hold_t = m->now;
        m->hold_last = m->now;
        m->hold[m->nhold++] = d;
        if (m->nhold == sizeof m->hold) flush_hold(m);
        break;
    case AVBM_DETECT: m->power_samples++; det_add(m, d, kind); break;
    case AVBM_FAST:
        if (kind) { enter_detect(m, AVBM_FAST); det_add(m, d, kind); break; }
        if (proto(m, &d, 1) & AVBM_PROTO_STOPALL) enter_auto(m, "stop-all");
        break;
    case AVBM_BASIC:
        if (m->tentative == 1) m->tentative = 2;  /* received follow-up traffic */
        if (m->weak && !kind && !d) kind = 2;            /* USB: BASIC text has no NUL: a BREAK whose flag got lost */
        if (kind && m->lis_try) { listen_basic_off(m, "framing error before the first line: other speed"); break; }
        if (kind) {
            if (!m->det_t0) { m->det_t0 = m->now ? m->now : 1; m->det_err = m->det_nz = m->det_clean = 0; m->det_gb = 0; }
            m->det_last = m->now; m->det_err++; if (kind == 1 && d) m->det_nz++;
            /* USB: a break flag that arrives late lands on the next byte (n_tty then drops the byte);
             * at the start of a line treat it as one more lost first letter, not a bad line */
            if (m->weak && kind == 2 && !m->nline && !m->line_bad) {
                /* A delayed USB BREAK flag can replace the second letter. */
                if (m->power_loss)
                    m->power_loss = m->first_baud == 600 && m->power_loss == 1 ? 2 : 0;
                int mx = (m->line_first ? m->first_max : 0) + 1;
                m->first_max = mx > AVBM_FIRST_MAX ? AVBM_FIRST_MAX : mx;
                m->line_first = 1; break;
            }
            m->line_bad = 1;
            break;
        }
        if (m->det_t0) { m->det_clean++; m->det_last = m->now; }
        rx_clean(m, d);
        break;
    case AVBM_DY:
        if (kind) {
            if (!m->det_t0) { m->det_t0 = m->now ? m->now : 1; m->det_err = m->det_nz = m->det_clean = 0; }
            m->det_last = m->now; m->det_err++; if (kind == 1 && d) m->det_nz++;
            m->nfr = 0; m->line_bad = 1;
            break;
        }
        if (m->det_t0) { m->det_clean++; m->det_last = m->now; }
        rx_clean(m, d);
        break;
    case AVBM_PRINTER:
        /* A serial BREAK ends the job and returns to BASIC at the same speed. */
        if (kind == 2) { printer_ev(m, AVBM_MEV_BREAK, 0, 0); printer_restore(m); break; }
        if (kind) break;                                          /* stray framing: stay capturing */
        { uint8_t b = d; printer_ev(m, AVBM_MEV_RX, &b, 1); }
        break;
    case AVBM_MODEM:
        /* REV-17d: stay in modem. A short break, a speed-mismatch burst (e.g. a terminal's
         * init strings at 600 while the UART is at 9600), or anything that looks like a
         * protocol 1.x frame must not start USB detect or leave for FAST. Only a lone
         * long ML-hello BREAK (CoCoWar, ~60 ms) leaves; see modem_burst_classify(). */
        if (kind == 2) { modem_burst_add(m, d, 2); break; }
        if (kind) { modem_burst_add(m, d, kind); modem_wrong_speed(m, "framing errors"); break; }
        if (m->modem_brk_t) { modem_burst_add(m, d, 0); modem_wrong_speed(m, "short break or garbage"); break; }
        { uint8_t b = d;
          /* REV-17e: a clean byte at the current UART speed (command or online).
           * Rate-limited so AT typing is visible in the journal without a flood. */
          if (!m->modem_rx_t || since(m, m->modem_rx_t) >= 2000) {
              say(m, "modem: rx at %d", m->baud);
              m->modem_rx_t = m->now ? m->now : 1;
          }
          modem_ev(m, AVBM_MEV_RX, &b, 1); }
        break;
    }
}

/* AUTO can batch a frame with the first bytes of the new stream.
 * These bytes have already passed PARMRK decoding. Never replay bytes
 * sampled at a different baud or after the callback exited the mode. */
int avbmode_control(avbmode_t *m, const uint8_t *d, unsigned n,
                    const uint8_t *tail, unsigned count)
{
    int baud = m->baud;
    int result = apply_control(m, d, n);
    int mode = m->mode;
    if (result && (mode == AVBM_PRINTER || mode == AVBM_MODEM))
        for (unsigned i = 0; i < count && m->baud == baud && m->mode == mode; ++i)
            on_event(m, tail[i], 0);
    return result;
}

void avbmode_init(avbmode_t *m, const avbmode_ops_t *ops, void *ctx, uint32_t now)
{
    memset(m, 0, sizeof *m);
    if (ops) m->ops = *ops;
    m->ctx = ctx; m->fast_baud = 38400; m->baud = 38400;
    m->pulse_ms = 250; m->fast_idle_ms = 5000; m->basic_idle_ms = 0;      /* REV-16: sticky BASIC speed */
    m->now = m->last_rx = m->mode_t = now; m->mode = AVBM_AUTO; m->origin = -1;
    m->last_pulse = now;
}

void avbmode_rx(avbmode_t *m, const uint8_t *raw, unsigned n, uint32_t now)
{
    m->now = now;
    for (unsigned i = 0; i < n; i++) {
        int received_baud = m->baud;
        uint8_t b = raw[i];
        switch (m->pm) {
        case 0: if (b == 0xFF) m->pm = 1; else on_event(m, b, 0); break;
        case 1: if (b == 0xFF) { m->pm = 0; on_event(m, 0xFF, 0); } else if (b == 0) m->pm = 2; else { m->pm = 0; on_event(m, b, 0); } break;
        case 2: m->pm = 0; on_event(m, b, b ? 1 : 2); break;
        }
        /* The rest of this read was sampled at the OLD baud. tcflush cannot
         * remove bytes already copied into raw: never reinterpret them as
         * FAST commands (in particular compact SFX) after a recovery. */
        if (m->baud != received_baud) {
            m->pm = 0;
            if (m->ops.proto_reset) m->ops.proto_reset(m->ctx);
            return;
        }
    }
}

/* REV-20: the AUTO READY pulse period in force: pulse_ms, or pulse_idle_ms after a long silence */
static unsigned pulse_period(const avbmode_t *m)
{
    if (m->pulse_idle_ms > m->pulse_ms && m->pulse_ms && (int)(m->now - m->last_rx) >= (int)m->pulse_idle_after_ms)
        return m->pulse_idle_ms;
    return m->pulse_ms;
}
unsigned avbmode_pulse_period(const avbmode_t *m) { return pulse_period(m); }
void avbmode_pulse_idle(avbmode_t *m, unsigned idle_ms, unsigned after_ms)
{
    m->pulse_idle_ms = idle_ms; m->pulse_idle_after_ms = after_ms;
}

unsigned avbmode_tick(avbmode_t *m, uint32_t now)
{
    m->now = now;
    switch (m->mode) {
    case AVBM_AUTO:
        if (m->nhold && (since(m, m->hold_last) >= HOLD_QUIET || since(m, m->hold_t) >= HOLD_MAX)) flush_hold(m);
        if (m->mode != AVBM_AUTO) return 2;
        if (m->nhold) return 1;
        if (m->redetect_until && !m->listening && (int)(m->now - m->redetect_until) >= 0) {
            m->redetect_until = 0; m->listen_baud = 0;      /* REV-16: windows did not find it: plain detection */
        }
        if (m->pulse_ms) {
            if (m->listening && m->lamb == 1 && since(m, m->lamb_t) >= AVBM_LAMB_MS) {   /* the 600-baud character is over: READY for the next */
                m->lamb = 2;
                if (m->ops.pulse) m->ops.pulse(m->ctx);
                m->last_pulse = m->now; m->ready_t = m->now; m->ready_ok = 1;
            }
            if (m->listening && (int)(m->now - m->listen_until) >= 0) {
                if (m->lamb) { m->lamb = 0; m->listening = 0; m->n_hello++; enter_fast(m, "ML hello (lone BREAK in the READY window)"); }
                else if (m->lprobe) listen_stop(m, m->lprobe, "no more text after the first characters");
                else { m->listening = 0; set_baud(m, m->fast_baud); }
            }
            int soon = m->pulse_soon && (int)(m->now - m->pulse_at) >= 0;
            unsigned per = pulse_period(m);              /* REV-20: 1000 ms after 30 s without RX (daemon default) */
            if ((since(m, m->last_pulse) >= (int)per || soon) && since(m, m->last_rx) >= PULSE_QUIET) {
                m->pulse_soon = 0;
                /* listen at a BASIC speed while READY lets one character out. REV-12b: the window alternates between the old
                 * speed and the other common one (600 <-> 9600): an adapter may show NO event at all for a character at another
                 * speed (the test CoCo 3: 9600 text at a 600 window), so a window at the old speed on every pulse would hide a
                 * speed change for ever; the next pulse's window is at the other speed, where the text is read properly. */
                if (m->weak && m->listen_baud) {
                    m->win_baud = (m->lwin++ & 1) ? (m->listen_baud <= 600 ? 9600 : 600) : m->listen_baud;
                    set_baud(m, m->win_baud); m->listening = 1; m->lalt_w = 0; m->listen_until = m->now + AVBM_LISTEN_MS;
                }
                if (m->ops.pulse) m->ops.pulse(m->ctx);
                m->last_pulse = m->now; m->ready_t = m->now; m->ready_ok = 1;
            }
            int left = (int)per - since(m, m->last_pulse);
            if (m->pulse_soon && (int)(m->pulse_at - m->now) < left) left = (int)(m->pulse_at - m->now);
            if (m->listening && (int)(m->listen_until - m->now) < left) left = (int)(m->listen_until - m->now);
            if (m->listening && m->lamb == 1 && AVBM_LAMB_MS - since(m, m->lamb_t) < left) left = AVBM_LAMB_MS - since(m, m->lamb_t);
            return left < 1 ? 1 : left > 50 ? 50 : (unsigned)left;
        }
        return 50;
    case AVBM_DETECT: {
        int lone = m->det_err == 1 && !m->det_nz && !m->det_clean;
        int q = m->weak && lone && !m->det_sync ? AVBM_HELLO_Q_MS : Q_MS;    /* USB: a hello is followed by >= 100 ms quiet */
        if ((m->det_dy && since(m, m->det_last) >= DY_Q_MS) || since(m, m->det_last) >= q || since(m, m->det_t0) >= DET_MAX_MS) classify(m);
        return 2;
    }
    case AVBM_FAST:
        if (m->fast_idle_ms && since(m, m->last_rx) >= (int)m->fast_idle_ms) enter_auto(m, "idle");
        return 50;
    case AVBM_BASIC:
        /* A single READY-adjacent USB BREAK is ambiguous. Releasing READY
         * gives real 600 baud text time to send the next character (17 ms).
         * A silent ML HELLO needs 38400 restored before its first query. */
        if (m->tentative == 1) {
            if (since(m, m->mode_t) < 50) return 2;
            m->n_hello++;
            enter_fast(m, "silent USB HELLO after READY");
            return 2;
        }
        if (m->det_t0 && (since(m, m->det_last) >= Q_MS || since(m, m->det_t0) >= DET_MAX_MS)) classify_basic(m);
        if (m->mode == AVBM_BASIC && m->sw_bad && since(m, m->last_rx) >= 30) { m->sw_bad = 0; m->nline = 0; m->line_bad = 0; }
        if (m->mode == AVBM_BASIC && m->lis_try && since(m, m->last_rx) >= AVBM_PROBE_MS * 8) listen_basic_off(m, "line did not finish: other speed");
        if (m->mode == AVBM_BASIC && m->basic_idle_ms && since(m, m->last_rx) >= (int)m->basic_idle_ms) {
            if (m->weak) m->listen_baud = m->baud;     /* USB: catch the next BASIC line whole */
            enter_auto(m, m->weak ? "BASIC idle; listening for BASIC at each READY pulse" : "BASIC idle");
        }
        return m->det_t0 || m->sw_bad ? 2 : 50;
    case AVBM_MODEM:
        if (m->modem_brk_t) {
            int quiet = since(m, m->modem_brk_last) >= Q_MS || since(m, m->modem_brk_t) >= DET_MAX_MS;
            int maybe_hello = !m->modem_brk_nz && !m->modem_brk_clean && m->modem_brk_err >= 1;
            /* a candidate hello must be watched for MODEM_HELLO_BREAK_MS; do not
             * classify at Q_MS or a 60 ms CoCoWar BREAK is discarded at 25 ms. */
            if (maybe_hello && since(m, m->modem_brk_t) < MODEM_HELLO_BREAK_MS && since(m, m->modem_brk_t) < DET_MAX_MS)
                ;
            else if (quiet)
                modem_burst_classify(m);
        }
        if (m->mode == AVBM_MODEM && m->ops.modem) m->ops.modem(m->ctx, AVBM_MEV_TICK, 0, 0);
        return m->mode == AVBM_MODEM && m->modem_brk_t ? 2 : 10;
    case AVBM_PRINTER:
        return 20;
    case AVBM_DY:
        if (m->nfr && since(m, m->fr_t) >= FR_GAP_MS) { m->nfr = 0; m->n_dy_bad++; }
        if (m->det_t0 && (since(m, m->det_last) >= Q_MS || since(m, m->det_t0) >= DET_MAX_MS)) classify_dy(m);
        if (m->mode == AVBM_DY && !m->dy_home && m->dy_idle_ms && since(m, m->last_rx) >= (int)m->dy_idle_ms) enter_auto(m, "CoCoMp3 idle");
        return m->det_t0 || m->nfr ? 2 : 50;
    }
    return 50;
}

void avbmode_force(avbmode_t *m, int mode, int baud)
{
    m->listen_baud = 0; m->listening = 0; m->redetect_until = 0;
    if (mode == AVBM_FAST) enter_fast(m, "forced");
    else if (mode == AVBM_BASIC) { m->det_err = 0; enter_basic(m, baud ? baud : 9600, 0, "forced"); }
    else if (mode == AVBM_DY && m->dy_on) enter_dy(m, "forced");
    else enter_auto(m, "forced");
}

/* An acknowledged high-speed exit is followed immediately by a new ML
 * HELLO during mirror reinstall. Do not emit the usual AUTO READY at30ms:
 * USB adapters cannot distinguish that HELLO from BASIC's READY response.
 * BASIC still gets READY after one normal pulse period (normally250ms). */
void avbmode_reconnect(avbmode_t *m, uint32_t now)
{
    m->now = now;
    avbmode_force(m, AVBM_AUTO, 0);
    m->last_rx = m->last_pulse = now;
    m->pm = 0; m->nhold = 0; m->det_nbuf = 0;
    if (m->ops.proto_reset) m->ops.proto_reset(m->ctx);
}

void avbmode_dy(avbmode_t *m, const avbmode_dy_ops_t *ops, int home, unsigned idle_ms, int hold_break, int dfplayer)
{
    if (ops) m->dy_ops = *ops; else memset(&m->dy_ops, 0, sizeof m->dy_ops);
    m->dy_on = 1; m->dy_home = home; m->dy_idle_ms = idle_ms; m->dy_hold = hold_break; m->dy_dfp = dfplayer;
    if (home) enter_dy(m, "-Y on");
}

void avbmode_touch(avbmode_t *m, uint32_t now) { m->now = m->last_rx = now; }
void avbmode_config(avbmode_t *m, unsigned pulse_ms, unsigned fast_idle_ms, unsigned basic_idle_ms)
{
    m->pulse_ms = pulse_ms; m->fast_idle_ms = fast_idle_ms; m->basic_idle_ms = basic_idle_ms;
}
void avbmode_weak(avbmode_t *m, int on) { m->weak = !!on; }
void avbmode_event_hook(avbmode_t *m, void (*fn)(void *ctx, int ev), void *ctx) { m->ev_fn = fn; m->ev_ctx = ctx; }
unsigned avbmode_sizeof(void) { return (unsigned)sizeof(avbmode_t); }
int avbmode_mode(const avbmode_t *m) { return m->mode; }
int avbmode_baud(const avbmode_t *m) { return m->baud; }
int avbmode_break(const avbmode_t *m) { return m->brk; }
int avbmode_sticky(const avbmode_t *m) { return m->mode == AVBM_BASIC ? m->sticky_baud : 0; }
void avbmode_modem_ended(avbmode_t *m, int to_auto)
{
    if (m->mode == AVBM_MODEM) modem_hang_restore(m, to_auto);
}
void avbmode_printer_ended(avbmode_t *m)
{
    if (m->mode == AVBM_PRINTER) printer_restore(m);
}

/* REV-17f: modem mode entered from BASIC. The Pi TX is the CoCo's RS-232 input, which Disk BASIC's PRINT #-2
 * polls as printer READY (low = READY). Modem mode used to release it (mark idle, like a real modem), so a
 * PRINT #-2 after MODEM waited for ever. While this returns 1 the platform holds the Pi TX in BREAK (READY);
 * before any modem output (echo, result codes) it lifts BREAK, leaves a mark gap, sends, waits for the
 * transmitter to empty and holds BREAK again. A terminal's receiver then reads the bytes and sees the
 * re-held READY only as a BREAK after them. While a call is connected the platform leaves TX at mark. */
int avbmode_modem_basic_ready(const avbmode_t *m)
{
    return m->mode == AVBM_MODEM && m->modem_from == AVBM_BASIC;
}
