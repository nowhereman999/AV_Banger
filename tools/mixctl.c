/* mixctl - send CoCoMixer frames to avbangerd over its UNIX socket */
#include "../src/protocol.h"
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static const struct { const char *name; uint8_t cmd; int nargs; int query; const char *help; } T[] = {
    {"sfx",     MX_PLAY_SFX, -1, 0, "sfx <n> [vol=255] [loop=0] [voice=auto]"},
    {"stop",    MX_STOP_VOICE, 1, 0, "stop <voice>"},
    {"stopall", MX_STOP_ALL_SFX, 0, 0, "stopall"},
    {"vvol",    MX_VOICE_VOL, 2, 0, "vvol <voice> <vol>"},
    {"music",   MX_PLAY_MUSIC, -1, 0, "music <track> [loop=0]"},
    {"mstop",   MX_STOP_MUSIC, 0, 0, "mstop"},
    {"pause",   MX_PAUSE_MUSIC, 0, 0, "pause"},
    {"resume",  MX_RESUME_MUSIC, 0, 0, "resume"},
    {"mvol",    MX_MUSIC_VOL, 1, 0, "mvol <0-255>"},
    {"master",  MX_MASTER_VOL, 1, 0, "master <0-255>"},
    {"status",  MX_QUERY_STATUS, 0, 1, "status"},
    {"version", MX_QUERY_VERSION, 0, 1, "version"},
    {"sfxcount",MX_QUERY_SFXCOUNT, 0, 1, "sfxcount"},
    {"panic",   MX_STOP_EVERYTHING, 0, 0, "panic (stop all sfx + music)"},
    {"midistat",MX_QUERY_MIDI, 0, 1, "midistat (flags voices ev24 peak16 midivol)"},
    {"dystatus",DY_QUERY_STATUS, 0, 1, "dystatus"},
    {"dycount", DY_QUERY_COUNT, 0, 1, "dycount"},
};

static void usage(void)
{
    fprintf(stderr, "mixctl [-s sock] <command>\n");
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) fprintf(stderr, "  %s\n", T[i].help);
    fprintf(stderr, "  frame <cmd> [data..]   build+send any frame (hex bytes)\n"
                    "  raw <bytes..>          send bytes verbatim (hex, no checksum added)\n"
                    "  midi <bytes..>         send raw MIDI bytes (hex) as a 5C n packet, e.g. midi 90 3C 64\n");
    exit(1);
}

int main(int argc, char **argv)
{
    const char *sp = "/tmp/cocomixer.sock";
    int a = 1;
    if (argc > 2 && !strcmp(argv[1], "-s")) { sp = argv[2]; a = 3; }
    if (a >= argc) usage();
    const char *c = argv[a++];
    uint8_t d[255], out[300]; unsigned n = 0, len = 0; int query = 1;
    if (!strcmp(c, "midi")) {
        out[0] = 0x5C; len = 2;
        for (; a < argc && len < 257; a++) out[len++] = (uint8_t)strtoul(argv[a], NULL, 16);
        out[1] = (uint8_t)(len - 2); query = 0;
    } else if (!strcmp(c, "raw")) {
        for (; a < argc; a++) out[len++] = (uint8_t)strtoul(argv[a], NULL, 16);
    } else if (!strcmp(c, "frame")) {
        if (a >= argc) usage();
        uint8_t cmd = (uint8_t)strtoul(argv[a++], NULL, 16);
        for (; a < argc; a++) d[n++] = (uint8_t)strtoul(argv[a], NULL, 16);
        len = proto_build(out, cmd, d, (uint8_t)n);
    } else {
        size_t i;
        for (i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(c, T[i].name)) break;
        if (i == sizeof T / sizeof T[0]) usage();
        query = T[i].query;
        int na = argc - a;
        if (T[i].cmd == MX_PLAY_SFX) {
            if (na < 1) usage();
            d[0] = na > 3 ? (uint8_t)atoi(argv[a + 3]) : 0xFF;
            d[1] = (uint8_t)atoi(argv[a]);
            d[2] = na > 1 ? (uint8_t)atoi(argv[a + 1]) : 255;
            d[3] = na > 2 ? (uint8_t)atoi(argv[a + 2]) : 0; n = 4;
        } else if (T[i].cmd == MX_PLAY_MUSIC) {
            if (na < 1) usage();
            int t = atoi(argv[a]);
            d[0] = (uint8_t)(t >> 8); d[1] = (uint8_t)t; d[2] = na > 1 ? (uint8_t)atoi(argv[a + 1]) : 0; n = 3;
        } else {
            if (na < T[i].nargs) usage();
            for (int k = 0; k < T[i].nargs; k++) d[n++] = (uint8_t)atoi(argv[a + k]);
        }
        len = proto_build(out, T[i].cmd, d, (uint8_t)n);
    }
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un u = { .sun_family = AF_UNIX };
    snprintf(u.sun_path, sizeof u.sun_path, "%s", sp);
    if (connect(s, (struct sockaddr *)&u, sizeof u)) { perror(sp); return 1; }
    printf(">"); for (unsigned i = 0; i < len; i++) printf(" %02X", out[i]); printf("\n");
    if (write(s, out, len) != (ssize_t)len) { perror("write"); return 1; }
    if (query) {
        struct pollfd p = { s, POLLIN, 0 };
        uint8_t r[64]; ssize_t got = 0;
        while (poll(&p, 1, 200) > 0) { ssize_t k = read(s, r + got, sizeof r - (size_t)got); if (k <= 0) break; got += k; }
        if (got) {
            printf("<"); for (ssize_t i = 0; i < got; i++) printf(" %02X", r[i]); printf("\n");
            if (got >= 11 && r[1] == MX_QUERY_STATUS)
                printf("voices=0x%02X%02X music=%s track=%u master=%u musicvol=%u\n", r[3], r[4],
                       r[5] == 1 ? "play" : r[5] == 2 ? "pause" : "stop", r[6] << 8 | r[7], r[8], r[9]);
            if (got >= 12 && r[1] == MX_QUERY_MIDI)
                printf("synth=%s soundfont=%s voices=%u events=%u peak=%u midivol=%u\n", r[3] & 1 ? "on" : "off",
                       r[3] & 2 ? "loaded" : "no", r[4], (unsigned)(r[5] << 16 | r[6] << 8 | r[7]), r[8] << 8 | r[9], r[10]);
        } else printf("(no reply)\n");
    }
    close(s);
    return 0;
}
