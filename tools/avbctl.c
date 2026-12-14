/* avbctl - AV_Banger 1.x control-socket client (protocol 1.0/1.1 daemons, -X 1).
 *   avbctl [-s SOCK] CMD [args]     (numbers decimal unless noted; 'raw'/'frame' take hex)
 * Queries: version status chipstat events [max] songstat streamstat counts midistat livestat
 *          chipinfo N  ping
 * Chip music: chip N [loop=1] [sub=0] | chipstop [t] | chipsw N t [loop=1] [sub=0] | chippause | chipresume
 *             chipsub S | chiptempo PCT | chip16 N [loop] [sub]
 * Mixer: sfx N | vol BUS V (0 master 1 stream 2 song 3 midi 4 chip 5 live) | duck LVL T | unduck T
 *        stopall | pauseall | resumeall | mono 0|1
 * Songs/stream: song N [loop] | songstop [t] | stream T [loop] | streamstop
 * Live chips: attach SLOT TYPE [hz] | regs SLOT R V [R V..] | regs1 SLOT R V.. | data SLOT D [D..]
 *             lvol SLOT VOL PAN | lreset SLOT | tick | tickrate CENTIHZ | latency MS
 * Cues/events: cue ID MS | cuerow ID ORDER ROW | songcue ID MS | cueclear | evmask HEX
 * Outputs (1.3; OUT 0-8, FF = all): outputs | sfxat S VOL PAN OUT | sfxspk S VOL SPK OUT | sfxroom S VOL ANGLE OUT
 *             pan V PAN | vroom V ANGLE | vout V OUT | route BUS OUT | outvol OUT L R | spkvol OUT SPK VOL
 *             1.4 multi-route: route BUS OUT OUT... (OUT 0-8, bt = 5, 255/all = all wired; one OUT = 3B) | routes
 *             1.4 bus placement (BUS 0-5, 0 = all): busfront BUS | busroom BUS ANGLE (00 front 40 right 80 back
 *             C0 left; 0-255, 0x.. ok) | busspk BUS SPK [SPK..] (0-7) | busfill BUS [sub] | places
 * Positions (1.4, CAPS2 0100; bus 1 = stream music, 2 = songs): seek BUS POS | playat BUS N POS [loop] | pos BUS
 *             POS = seconds (12.5), m:ss[.mmm] (2:30), h:mm:ss or a percent of the length (50%, 12.5%)
 * Low level: raw HEX.. | frame CMDHEX [HEX..] */
#include "proto1.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>

static int fd;
static uint8_t out[1024]; static unsigned on;
static void put(uint8_t b) { out[on++] = b; }
static void frame(uint8_t cmd, const uint8_t *d, uint8_t n)
{
    uint8_t s = (uint8_t)(n + cmd); put(P1_SYNC); put(n); put(cmd);
    for (unsigned i = 0; i < n; i++) { put(d[i]); s += d[i]; }
    put((uint8_t)(0x100 - s));
}
static int num(const char *s) { return (int)strtol(s, NULL, 0); }

static const char *evname(int t)
{
    switch (t) { case 1: return "CHIP_END"; case 2: return "CHIP_LOOP"; case 3: return "SONG_END"; case 4: return "SONG_LOOP";
    case 5: return "STREAM_END"; case 6: return "CUE"; case 7: return "VOICE_END"; case 8: return "LOAD_FAIL"; case 0x7F: return "OVERFLOW"; }
    return "?";
}
static void decode(const uint8_t *r, unsigned n)
{
    if (n < 4 || r[0] != P1_SYNC) return;
    uint8_t len = r[1], cmd = r[2]; const uint8_t *d = r + 3;
    static const char *fmt[] = { "-", "SID", "VGM", "tracker", "GME", "AdPlug", "YM", "PMD", "MDX", "Musica", "Orch90", "BWII" };
    static const char *st[] = { "stop", "play", "pause", "loading" };
    switch (cmd) {
    case F1_VERSION: printf("  version %u.%u caps 0x%04X\n", d[0], d[1], d[2] << 8 | d[3]); break;
    case F1_STATUS: printf("  voices 0x%04X stream %u song %u chip %u duck %u events %u flags 0x%02X\n", d[0] << 8 | d[1], d[2], d[3], d[4], d[5], d[6], d[7]); break;
    case F1_CHIPSTAT: printf("  chip %s%s tune %u sub %u/%u fmt %s pos %u ms order %d row %d\n", st[d[0] & 3], d[0] & 0x80 ? " loop" : "",
        d[1] << 8 | d[2], d[3], d[4], d[5] < sizeof fmt / sizeof *fmt ? fmt[d[5]] : "?", d[6] << 16 | d[7] << 8 | d[8], d[9] == 0xFF ? -1 : d[9], d[10] == 0xFF ? -1 : d[10]); break;
    case F1_EVENTS: printf("  %u event(s)\n", d[0]); for (unsigned i = 0; i < d[0]; i++) printf("    %s a=%u b=%u c=%u\n", evname(d[1 + 4 * i]), d[2 + 4 * i], d[3 + 4 * i], d[4 + 4 * i]); break;
    case F1_SONGSTAT: printf("  song %s%s #%u vol %u tempo %u pos %u ms\n", st[d[0] & 3], d[0] & 0x80 ? " loop" : "", d[1], d[2], d[3], d[4] << 16 | d[5] << 8 | d[6]); break;
    case F1_CHIPINFO: printf("  fmt %s subtunes %u title \"%.*s\"\n", d[0] < sizeof fmt / sizeof *fmt ? fmt[d[0]] : "?", d[1], d[2], (const char *)d + 3); break;
    case F1_COUNTS: printf("  sfx %u songs %u chip %u tracks %u\n", d[0] << 8 | d[1], d[2], d[3] << 8 | d[4], d[5] << 8 | d[6]); break;
    case F1_OUTPUTS: for (unsigned i = 0; i < n && i < 9; i++) if (d[i]) printf("  output %u: %u channel%s\n", i, d[i], d[i] == 1 ? "" : "s"); break;
    case F1_ROUTES: {
        static const char *bn[] = { "stream", "songs", "live MIDI", "chip", "live chips" };
        for (unsigned b = 0; b < 5 && 2 * b + 1 < n; b++) {
            unsigned m = d[2 * b] << 8 | d[2 * b + 1]; int first = 1;
            printf("  bus %u (%s): ", b + 1, bn[b]);
            if (m & 0x8000) { printf("all wired"); first = 0; }
            for (unsigned o = 0; o < 9; o++) if (m & (1u << o)) { printf("%s%u%s", first ? "" : ",", o, o == 5 ? " (BT)" : ""); first = 0; }
            printf("%s  [0x%04X]\n", first ? "none" : "", m);
        }
        break; }
    case F1_PLACES: {
        static const char *bn[] = { "stream", "songs", "live MIDI", "chip", "live chips" };
        static const char *sp[] = { "FL", "FR", "sub", "C", "SL", "SR", "BL", "BR" };
        for (unsigned b = 0; b < 5 && 2 * b + 1 < n; b++) {
            unsigned m = d[2 * b], p = d[2 * b + 1];
            printf("  bus %u (%s): ", b + 1, bn[b]);
            if (m == 0) printf("front L/R (default)");
            else if (m == 1) printf("room angle 0x%02X (%u degrees)", p, (p * 360 + 128) / 256);
            else if (m == 2) printf("speaker %u (%s)", p, p < 8 ? sp[p] : "?");
            else if (m == 3) { printf("speakers"); for (unsigned k = 0; k < 8; k++) if (p & (1u << k)) printf(" %s", sp[k]); printf("  [0x%02X]", p); }
            else printf("? %u %u", m, p);
            printf("\n");
        }
        break; }
    case F1_LIVESTAT: printf("  slots %u %u %u %u writes %u overflows %u\n", d[0], d[1], d[2], d[3], d[4] << 16 | d[5] << 8 | d[6], d[7]); break;
    case F1_POSITION: {
        uint32_t p = (uint32_t)d[2] << 24 | d[3] << 16 | d[4] << 8 | d[5], t = (uint32_t)d[6] << 24 | d[7] << 16 | d[8] << 8 | d[9];
        printf("  bus %u %s%s at %u:%02u.%03u", d[0], st[d[1] & 3], d[1] & 0x80 ? " loop" : "", p / 60000, p / 1000 % 60, p % 1000);
        if (t) printf(" of %u:%02u.%03u (%u.%02u%%)\n", t / 60000, t / 1000 % 60, t % 1000, (unsigned)((uint64_t)p * 100 / t), (unsigned)((uint64_t)p * 10000 / t % 100));
        else printf(" (length unknown)\n");
        break; }
    default: (void)len; break;
    }
}

/* POS -> mode (0 ms, 1 hundredths of a percent) and value; -1 if bad */
static int posarg(const char *s, uint32_t *v)
{
    char *e; double x = strtod(s, &e);
    if (e == s || x < 0) return -1;
    if (*e == '%' && !e[1]) { x = x * 100 + 0.5; *v = x > 10000 ? 10000 : (uint32_t)x; return 1; }
    double t = 0; const char *p = s;
    for (;;) {                                      /* h:mm:ss.fff / m:ss.fff / s.fff */
        double part = strtod(p, &e); if (e == p) return -1;
        t = t * 60 + part; if (*e == ':') { p = e + 1; continue; } if (*e) return -1; break;
    }
    t = t * 1000 + 0.5; *v = t > 0xFFFFFF ? 0xFFFFFF : (uint32_t)t; return 0;
}

int main(int argc, char **argv)
{
    const char *sock = "/tmp/cocomixer.sock"; int a = 1;
    if (argc > 2 && !strcmp(argv[1], "-s")) { sock = argv[2]; a = 3; }
    if (a >= argc) { fprintf(stderr, "see header of tools/avbctl.c for commands\n"); return 1; }
    const char *c = argv[a]; char **v = argv + a + 1; int nv = argc - a - 1; int query = 0;
    uint8_t d[256]; unsigned dn = 0;
#define Q(name, code) else if (!strcmp(c, name)) { frame(code, NULL, 0); query = 1; }
    if (0) {}
    Q("version", F1_VERSION) Q("status", F1_STATUS) Q("chipstat", F1_CHIPSTAT) Q("songstat", F1_SONGSTAT)
    Q("streamstat", F1_STREAMSTAT) Q("counts", F1_COUNTS) Q("midistat", F1_MIDISTAT) Q("livestat", F1_LIVESTAT)
    else if (!strcmp(c, "events")) { d[0] = (uint8_t)(nv ? num(v[0]) : 8); frame(F1_EVENTS, d, 1); query = 1; }
    else if (!strcmp(c, "chipinfo") && nv) { int n = num(v[0]); d[0] = (uint8_t)(n >> 8); d[1] = (uint8_t)n; frame(F1_CHIPINFO, d, 2); query = 1; }
    else if (!strcmp(c, "ping")) { d[0] = 0x12; d[1] = 0x7E; d[2] = 0xAA; frame(F1_PING, d, 3); query = 1; }
    else if (!strcmp(c, "chip") && nv) { int lp = nv > 1 ? num(v[1]) : 1, sb = nv > 2 ? num(v[2]) : 0; put(S1_CHIPSUB); put((uint8_t)num(v[0])); put((uint8_t)sb); put((uint8_t)lp); }
    else if (!strcmp(c, "chip16") && nv) { int n = num(v[0]); d[0] = (uint8_t)(n >> 8); d[1] = (uint8_t)n; d[2] = (uint8_t)(nv > 2 ? num(v[2]) : 0); d[3] = (uint8_t)(nv > 1 ? num(v[1]) : 1); frame(F1_CHIP16, d, 4); }
    else if (!strcmp(c, "chipstop")) { put(S1_CHIPSTOP); put((uint8_t)(nv ? num(v[0]) : 0)); }
    else if (!strcmp(c, "chipsw") && nv > 1) { put(S1_CHIPSWITCH); put((uint8_t)num(v[0])); put((uint8_t)(nv > 3 ? num(v[3]) : 0)); put((uint8_t)(nv > 2 ? num(v[2]) : 1)); put((uint8_t)num(v[1])); }
    else if (!strcmp(c, "chippause")) put(S1_CHIPPAUSE);
    else if (!strcmp(c, "chipresume")) put(S1_CHIPRESUME);
    else if (!strcmp(c, "chipsub") && nv) { put(S1_CHIPSELSUB); put((uint8_t)num(v[0])); }
    else if (!strcmp(c, "chiptempo") && nv) { put(S1_CHIPTEMPO); put((uint8_t)num(v[0])); }
    else if (!strcmp(c, "sfx") && nv) { put(S1_SFX); put((uint8_t)num(v[0])); }
    else if (!strcmp(c, "vol") && nv > 1) { put(S1_BUSVOL); put((uint8_t)num(v[0])); put((uint8_t)num(v[1])); }
    else if (!strcmp(c, "duck") && nv > 1) { put(S1_DUCK); put((uint8_t)num(v[0])); put((uint8_t)num(v[1])); }
    else if (!strcmp(c, "unduck")) { put(S1_DUCK); put(0xFF); put((uint8_t)(nv ? num(v[0]) : 0)); }
    else if (!strcmp(c, "stopall")) put(S1_STOPALL);
    else if (!strcmp(c, "pauseall")) put(S1_PAUSEALL);
    else if (!strcmp(c, "resumeall")) put(S1_RESUMEALL);
    else if (!strcmp(c, "mono") && nv) { d[0] = (uint8_t)num(v[0]); frame(F1_MONO, d, 1); }
    else if (!strcmp(c, "song") && nv) { put(S1_SONG); put((uint8_t)num(v[0])); put((uint8_t)(nv > 1 ? num(v[1]) : 0)); }
    else if (!strcmp(c, "songstop")) { put(S1_SONGSTOP); put((uint8_t)(nv ? num(v[0]) : 0)); }
    else if (!strcmp(c, "stream") && nv) { put(S1_STREAM); put((uint8_t)num(v[0])); put((uint8_t)(nv > 1 ? num(v[1]) : 0)); }
    else if (!strcmp(c, "streamstop")) put(S1_STREAMSTOP);
    else if (!strcmp(c, "seek") && nv > 1) {
        uint32_t pv; int m = posarg(v[1], &pv); if (m < 0) { fprintf(stderr, "bad position %s\n", v[1]); return 1; }
        put(S1_SEEK); put((uint8_t)num(v[0])); put((uint8_t)m); put((uint8_t)(pv >> 16)); put((uint8_t)(pv >> 8)); put((uint8_t)pv); }
    else if (!strcmp(c, "playat") && nv > 2) {
        uint32_t pv; int m = posarg(v[2], &pv), n = num(v[1]); if (m < 0) { fprintf(stderr, "bad position %s\n", v[2]); return 1; }
        put(S1_PLAYAT); put((uint8_t)num(v[0])); put((uint8_t)(n >> 8)); put((uint8_t)n); put((uint8_t)(nv > 3 ? num(v[3]) & 1 : 0));
        put((uint8_t)m); put((uint8_t)(pv >> 16)); put((uint8_t)(pv >> 8)); put((uint8_t)pv); }
    else if (!strcmp(c, "pos") && nv) { d[0] = (uint8_t)num(v[0]); frame(F1_POSITION, d, 1); query = 1; }
    else if (!strcmp(c, "attach") && nv > 1) {
        if (nv > 2) { uint32_t hz = (uint32_t)strtoul(v[2], NULL, 0); d[0] = (uint8_t)num(v[0]); d[1] = (uint8_t)num(v[1]);
            d[2] = (uint8_t)(hz >> 24); d[3] = (uint8_t)(hz >> 16); d[4] = (uint8_t)(hz >> 8); d[5] = (uint8_t)hz; frame(F1_LCCLOCK, d, 6); }
        else { put(S1_LCATTACH); put((uint8_t)num(v[0])); put((uint8_t)num(v[1])); }
    }
    else if ((!strcmp(c, "regs") || !strcmp(c, "regs1")) && nv > 2) {
        put(!strcmp(c, "regs") ? S1_LCREGS : S1_LCREGS1); put((uint8_t)num(v[0])); put((uint8_t)((nv - 1) / 2));
        for (int i = 1; i + 1 < nv; i += 2) { put((uint8_t)num(v[i])); put((uint8_t)num(v[i + 1])); }
    }
    else if (!strcmp(c, "data") && nv > 1) { put(S1_LCDATA); put((uint8_t)num(v[0])); put((uint8_t)(nv - 1)); for (int i = 1; i < nv; i++) put((uint8_t)num(v[i])); }
    else if (!strcmp(c, "lvol") && nv > 2) { put(S1_LCVOL); put((uint8_t)num(v[0])); put((uint8_t)num(v[1])); put((uint8_t)num(v[2])); }
    else if (!strcmp(c, "lreset") && nv) { put(S1_LCRESET); put((uint8_t)num(v[0])); }
    else if (!strcmp(c, "tick")) put(S1_LCTICK);
    else if (!strcmp(c, "tickrate") && nv) { int r = num(v[0]); d[0] = (uint8_t)(r >> 8); d[1] = (uint8_t)r; frame(F1_TICKRATE, d, 2); }
    else if (!strcmp(c, "latency") && nv) { int r = num(v[0]); d[0] = (uint8_t)(r >> 8); d[1] = (uint8_t)r; frame(F1_LATENCY, d, 2); }
    else if ((!strcmp(c, "cue") || !strcmp(c, "songcue")) && nv > 1) { uint32_t ms = (uint32_t)num(v[1]); d[0] = (uint8_t)num(v[0]); d[1] = !strcmp(c, "cue") ? 0 : 2;
        d[2] = (uint8_t)(ms >> 16); d[3] = (uint8_t)(ms >> 8); d[4] = (uint8_t)ms; frame(F1_CUE, d, 5); }
    else if (!strcmp(c, "cuerow") && nv > 2) { d[0] = (uint8_t)num(v[0]); d[1] = 1; d[2] = (uint8_t)num(v[1]); d[3] = (uint8_t)num(v[2]); frame(F1_CUE, d, 4); }
    else if (!strcmp(c, "cueclear")) frame(F1_CUECLEAR, NULL, 0);
    else if (!strcmp(c, "evmask") && nv) { int m = (int)strtol(v[0], NULL, 16); d[0] = (uint8_t)(m >> 8); d[1] = (uint8_t)m; frame(F1_EVMASK, d, 2); }
    else if (!strcmp(c, "outputs")) { frame(F1_OUTPUTS, NULL, 0); query = 1; }
    else if ((!strcmp(c, "sfxat") || !strcmp(c, "sfxspk") || !strcmp(c, "sfxroom")) && nv > 3) {
        put(!strcmp(c, "sfxat") ? S1_SFXAT : !strcmp(c, "sfxspk") ? S1_SFXSPK : S1_SFXROOM);
        for (int i = 0; i < 4; i++) put((uint8_t)num(v[i])); }
    else if (!strcmp(c, "pan") && nv > 1) { put(S1_VPAN); put((uint8_t)num(v[0])); put((uint8_t)num(v[1])); }
    else if (!strcmp(c, "vroom") && nv > 1) { put(S1_VROOM); put((uint8_t)num(v[0])); put((uint8_t)num(v[1])); }
    else if (!strcmp(c, "vout") && nv > 1) { put(S1_VOUT); put((uint8_t)num(v[0])); put((uint8_t)num(v[1])); }
    else if (!strcmp(c, "route") && nv == 2 && strcmp(v[1], "all") && strcmp(v[1], "bt")) { put(S1_ROUTE); put((uint8_t)num(v[0])); put((uint8_t)num(v[1])); }
    else if (!strcmp(c, "route") && nv > 1) {          /* 1.4: a set of outputs -> 24 bus mask */
        unsigned m = 0;
        for (int i = 1; i < nv; i++) {
            int o = !strcmp(v[i], "bt") ? 5 : !strcmp(v[i], "all") ? 255 : num(v[i]);
            if (o == 255) m |= 0x8000u; else if (o >= 0 && o < 9) m |= 1u << o; else { fprintf(stderr, "bad output %s\n", v[i]); return 1; }
        }
        put(S1_ROUTEM); put((uint8_t)num(v[0])); put((uint8_t)(m >> 8)); put((uint8_t)m); }
    else if (!strcmp(c, "routes")) { frame(F1_ROUTES, NULL, 0); query = 1; }
    else if (!strcmp(c, "busfront") && nv > 0) { put(S1_BUSPLACE); put((uint8_t)num(v[0])); put(0); put(0); }
    else if (!strcmp(c, "busroom") && nv > 1) { put(S1_BUSPLACE); put((uint8_t)num(v[0])); put(1); put((uint8_t)num(v[1])); }
    else if (!strcmp(c, "busfill") && nv > 0) { put(S1_BUSPLACE); put((uint8_t)num(v[0])); put(3); put(nv > 1 && (!strcmp(v[1], "sub") || num(v[1])) ? 0xFF : 0xFB); }
    else if (!strcmp(c, "busspk") && nv > 1) {
        unsigned m = 0;
        for (int i = 1; i < nv; i++) { int k = num(v[i]); if (k < 0 || k > 7) { fprintf(stderr, "bad speaker %s\n", v[i]); return 1; } m |= 1u << k; }
        put(S1_BUSPLACE); put((uint8_t)num(v[0]));
        if (nv == 2) { put(2); put((uint8_t)num(v[1])); } else { put(3); put((uint8_t)m); } }
    else if (!strcmp(c, "places")) { frame(F1_PLACES, NULL, 0); query = 1; }
    else if (!strcmp(c, "outvol") && nv > 2) { put(S1_OUTVOL); for (int i = 0; i < 3; i++) put((uint8_t)num(v[i])); }
    else if (!strcmp(c, "spkvol") && nv > 2) { put(S1_SPKVOL); for (int i = 0; i < 3; i++) put((uint8_t)num(v[i])); }
    else if (!strcmp(c, "raw")) { for (int i = 0; i < nv; i++) put((uint8_t)strtol(v[i], NULL, 16)); query = 1; }
    else if (!strcmp(c, "frame") && nv) { for (int i = 1; i < nv; i++) d[dn++] = (uint8_t)strtol(v[i], NULL, 16); frame((uint8_t)strtol(v[0], NULL, 16), d, (uint8_t)dn); query = 1; }
    else { fprintf(stderr, "unknown command %s\n", c); return 1; }
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un u = { .sun_family = AF_UNIX }; snprintf(u.sun_path, sizeof u.sun_path, "%s", sock);
    if (connect(fd, (struct sockaddr *)&u, sizeof u)) { perror(sock); return 1; }
    printf(">"); for (unsigned i = 0; i < on; i++) printf(" %02X", out[i]); printf("\n");
    if (write(fd, out, on) != (ssize_t)on) return 1;
    if (query) {
        uint8_t r[512]; unsigned rn = 0; struct pollfd p = { fd, POLLIN, 0 };
        while (poll(&p, 1, 300) > 0) { ssize_t k = read(fd, r + rn, sizeof r - rn); if (k <= 0) break; rn += (unsigned)k; }
        if (rn) { printf("<"); for (unsigned i = 0; i < rn; i++) printf(" %02X", r[i]); printf("\n"); decode(r, rn); }
        else printf("< (no reply)\n");
    } else usleep(20000);
    close(fd);
    return 0;
}
