#include "music.h"
#include "wav.h"
#include "resample.h"
#include "plat.h"
#include "chmap.h"
#include "aac.h"
#include "vendor/minimp3.h"
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_STDIO
#include "vendor/dr_flac.h"
#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_PUSHDATA_API
#include "vendor/stb_vorbis.c"
#include <pthread.h>
#include <stdatomic.h>
#include <strings.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <ctype.h>
#include <dirent.h>

#define RING 32768u                 /* frames, power of two (~0.74 s @44.1k) */
#define TMPF 8192u
/* 1.4: the ring holds up to MUS_MAXCH channels per frame (stride MUS_MAXCH). Mono and stereo files
 * are stereo in the ring exactly as before; 3-8 channel FLAC / WAV / Ogg keep their own channels and
 * the mixer puts each on its speaker. ring_nch / ring_pos describe what is in the ring now. */
static int16_t ring[RING * MUS_MAXCH];
static atomic_uint ring_nch = 2;
static uint8_t ring_pos[MUS_MAXCH];
static atomic_uint rd, wr, flush_req, flush_done;
static atomic_int  state, req, req_track, req_loop;
static atomic_uint cur_track, starves;
static uint32_t out_rate;
static char mdir[256];
/* 1.3 CoCoMp3: play a file by path, start at a position, report position and natural ends */
static pthread_mutex_t req_mx = PTHREAD_MUTEX_INITIALIZER;
static char req_path[512];                 /* "" = numbered track in mdir */
static uint32_t req_start_ms;
static atomic_uint pos_frames, start_ms_cur, ended;
/* 1.4 seek: start position mode (MUS_POS_MS / MUS_POS_PCT) for a play request, and a pending seek */
static int req_start_mode, req_seek_mode;
static uint32_t req_seek_val;
static atomic_int seek_pending;
static atomic_uint total_ms;                /* length of what is playing, 0 = unknown */
static atomic_int cur_loop;

/* decoder-thread-only state */
static FILE *fp;
enum { K_WAV, K_MP3, K_OGG, K_FLAC, K_AAC };
static int kind, loop;
static stb_vorbis *vb;
static atomic_int eof;
static wav_info_t wi;
static mp3dec_t dec;
static uint8_t ibuf[16384];
static size_t ilen;
static resampler_t rs;
static resampler_n_t rsn;
static int rs_rate;
static drflac *fl;
static aac_t *aa;
static int dch = 2;                         /* channels decode_chunk() delivers: 2, or 3-8 */
static uint8_t dpos[MUS_MAXCH];
static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME], st[TMPF * MUS_MAXCH], outb[TMPF * MUS_MAXCH];
static char cur_path[512];                  /* the file that is open (for the MP3 index) */
static uint32_t mp3_skip_frames, mp3_skip_samples;   /* after an MP3 seek: frames, then samples to drop */

/* ---- 1.4 MP3 frame index: the byte offset of every frame, built by walking frame headers (no decoding)
 * in 64 KB blocks, a little at a time while the ring is full, so it is ready before anyone seeks; a seek
 * further than the index so far finishes the walk at once (in the decoder thread, never the audio thread).
 * Gives the exact length and frame-exact seeks (2 frames earlier, decoded and dropped, to refill the bit
 * reservoir). */
typedef struct {
    FILE *f; uint32_t *off; uint32_t n, cap; int done, started;
    unsigned spf, sr;
    long pos;                               /* file offset of the next expected frame header */
} mp3idx_t;
static mp3idx_t mi;
static void mi_close(void) { if (mi.f) fclose(mi.f); free(mi.off); memset(&mi, 0, sizeof mi); }
static int mp3_hdr(const uint8_t *h, unsigned *len, unsigned *spf, unsigned *sr)
{
    static const uint16_t B[2][3][15] = {
        { { 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256 },       /* MPEG 2/2.5 L1 */
          { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 },            /* L2 */
          { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 } },          /* L3 */
        { { 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448 },    /* MPEG 1 L1 */
          { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384 },       /* L2 */
          { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 } } };    /* L3 */
    static const unsigned S[3] = { 44100, 48000, 32000 };
    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return 0;
    unsigned ver = (h[1] >> 3) & 3, lay = (h[1] >> 1) & 3, bri = h[2] >> 4, sri = (h[2] >> 2) & 3, pad = (h[2] >> 1) & 1;
    if (ver == 1 || lay == 0 || bri == 0 || bri == 15 || sri == 3) return 0;     /* free format: not indexed */
    unsigned L = 4 - lay, v1 = ver == 3, kbps = B[v1][L - 1][bri], rate = S[sri] >> (v1 ? 0 : ver == 2 ? 1 : 2);
    if (L == 1) { *spf = 384; *len = (12000u * kbps / rate + pad) * 4; }
    else { *spf = L == 3 && !v1 ? 576 : 1152; *len = *spf / 8 * 1000u * kbps / rate + pad; }
    *sr = rate;
    return *len > 4;
}
static void mi_open(const char *path)
{
    mi_close();
    mi.f = fopen(path, "rb");
    if (!mi.f) { mi.done = 1; return; }
    uint8_t h[10];
    if (fread(h, 1, 10, mi.f) == 10 && !memcmp(h, "ID3", 3))     /* skip an ID3v2 tag */
        mi.pos = 10 + ((long)(h[6] & 127) << 21 | (long)(h[7] & 127) << 14 | (long)(h[8] & 127) << 7 | (h[9] & 127)) + (h[5] & 0x10 ? 10 : 0);
}
static int mi_add(long off)
{
    if (mi.n == mi.cap) {
        if (mi.cap >= (1u << 22)) return -1;                     /* > 4M frames (~30 h): stop */
        uint32_t nc = mi.cap ? mi.cap * 2 : 16384, *o = realloc(mi.off, nc * sizeof *o);
        if (!o) return -1;
        mi.off = o; mi.cap = nc;
    }
    mi.off[mi.n++] = (uint32_t)off;
    return 0;
}
/* one 64 KB block of the walk; 1 = more to do */
static int mi_step(void)
{
    static uint8_t b[65536 + 8];
    if (mi.done || !mi.f) return 0;
    if (fseek(mi.f, mi.pos, SEEK_SET)) { mi.done = 1; return 0; }
    size_t n = fread(b, 1, 65536, mi.f), i = 0;
    if (n < 4) { mi.done = 1; return 0; }
    while (i + 4 <= n) {
        unsigned len, spf, sr;
        if (!memcmp(b + i, "TAG", 3)) { mi.done = 1; break; }    /* ID3v1 at the end */
        if (mp3_hdr(b + i, &len, &spf, &sr) && (!mi.started || (spf == mi.spf && sr == mi.sr))) {
            if (!mi.started) {                                   /* the first frame: its successor must match too */
                unsigned l2, s2, r2;
                if (i + len + 4 > n) { if (n < 65536) mi.done = 1; break; }
                if (!mp3_hdr(b + i + len, &l2, &s2, &r2) || s2 != spf || r2 != sr) { i++; continue; }
                mi.started = 1; mi.spf = spf; mi.sr = sr;
            }
            if (mi_add(mi.pos + (long)i)) { mi.done = 1; break; }
            i += len;
            continue;
        }
        i++;                                                    /* junk: resync byte by byte */
    }
    if (mi.done) return 0;
    mi.pos += (long)i;
    if (n < 65536) { mi.done = 1; return 0; }
    return 1;
}
static uint32_t mi_ms(uint32_t frames) { return mi.sr ? (uint32_t)((uint64_t)frames * mi.spf * 1000u / mi.sr) : 0; }

enum { R_NONE, R_PLAY, R_STOP };

void music_init(uint32_t rate, const char *dir)
{
    out_rate = rate;
    snprintf(mdir, sizeof mdir, "%s", dir);
    mp3dec_init(&dec);
    music_rescan();
}

static void request(const char *path, unsigned t, int lp, uint32_t start_ms, int mode)
{
    pthread_mutex_lock(&req_mx);
    snprintf(req_path, sizeof req_path, "%s", path ? path : "");
    req_start_ms = start_ms; req_start_mode = mode; atomic_store(&seek_pending, 0);
    atomic_store(&state, MUS_STOP); req_track = (int)t; req_loop = lp; cur_track = t;
    atomic_store(&req, R_PLAY);
    pthread_mutex_unlock(&req_mx);
}
void music_play(unsigned t, int lp) { request(NULL, t, lp, 0, MUS_POS_MS); }
void music_play_at(unsigned t, int lp, uint32_t val, int mode) { request(NULL, t, lp, val, mode); }
void music_play_file(const char *path, unsigned tag, int lp, uint32_t start_ms) { request(path, tag, lp, start_ms, MUS_POS_MS); }
int music_seek(uint32_t val, int mode)
{
    int s = music_state();
    if (s != MUS_PLAY && s != MUS_PAUSE) return -1;
    pthread_mutex_lock(&req_mx);
    req_seek_val = val; req_seek_mode = mode; atomic_store(&seek_pending, 1);
    pthread_mutex_unlock(&req_mx);
    return 0;
}
uint32_t music_total_ms(void) { return atomic_load(&total_ms); }
uint32_t music_pos_ms(void)
{
    return atomic_load(&start_ms_cur) + (uint32_t)((uint64_t)atomic_load(&pos_frames) * 1000u / (out_rate ? out_rate : 44100));
}
uint32_t music_ended(void) { return atomic_load(&ended); }
uint32_t music_now_ms(void)
{
    uint32_t p = music_pos_ms(), t = atomic_load(&total_ms);
    return t && p >= t ? (atomic_load(&cur_loop) ? p % t : t) : p;
}
void music_stop(void)   { atomic_store(&state, MUS_STOP); atomic_store(&req, R_STOP); }
void music_pause(void)  { int s = MUS_PLAY; atomic_compare_exchange_strong(&state, &s, MUS_PAUSE); }
void music_resume(void) { int s = MUS_PAUSE; atomic_compare_exchange_strong(&state, &s, MUS_PLAY); }
int  music_state(void)  { return atomic_load(&req) == R_PLAY ? MUS_PLAY : atomic_load(&state); }
unsigned music_track(void) { return cur_track; }
uint32_t music_starves(void) { return starves; }

/* numbered tracks in mdir. Exact names NNN.ext / NNNNN.ext first (in this order, as before 1.4); then
 * 1.4: any NNN-name.ext like the songs and chip folders (006-Solsbury-Hill.flac, 6_intro.mp3, 0006 x.ogg):
 * a number equal to t followed by - _ space or the extension dot, any case extension of the list; the
 * alphabetically first such name wins (deterministic). */
static const char *const mus_ext[] = { "mp3", "wav", "ogg", "flac", "m4a", "aac" };
static const int mus_kind[] = { K_MP3, K_WAV, K_OGG, K_FLAC, K_AAC, K_AAC };
static int ext_kind(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return -1;
    for (int i = 0; i < 6; i++) if (!strcasecmp(dot + 1, mus_ext[i])) return mus_kind[i];
    return -1;
}
/* number at the start of a music file name -> value (0 = not a numbered music file) */
static unsigned name_track(const char *s)
{
    if (!isdigit((unsigned char)s[0]) || ext_kind(s) < 0) return 0;
    unsigned v = 0; const char *q = s;
    while (isdigit((unsigned char)*q)) { v = v * 10 + (unsigned)(*q - '0'); q++; if (v > 99999) return 0; }
    return *q == '.' || *q == '-' || *q == '_' || *q == ' ' ? v : 0;
}
static FILE *open_track_p(unsigned t, int *k, char *pathout, unsigned psz)
{
    char p[300];
    for (int i = 0; i < 12; i++) {
        snprintf(p, sizeof p, "%s/%0*u.%s", mdir, i & 1 ? 5 : 3, t, mus_ext[i / 2]);
        FILE *f = fopen(p, "rb");
        if (f) { *k = mus_kind[i / 2]; if (pathout) snprintf(pathout, psz, "%s", p); return f; }
    }
    DIR *d = opendir(mdir);
    if (!d) return NULL;
    char best[256] = ""; struct dirent *e;
    while ((e = readdir(d))) {
        if (name_track(e->d_name) != t || strlen(e->d_name) >= sizeof best) continue;
        if (!best[0] || strcmp(e->d_name, best) < 0) snprintf(best, sizeof best, "%s", e->d_name);
    }
    closedir(d);
    if (!best[0]) return NULL;
    snprintf(p, sizeof p, "%s/%s", mdir, best);
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    *k = ext_kind(best);
    if (pathout) snprintf(pathout, psz, "%s", p);
    return f;
}
static FILE *open_track(unsigned t, int *k) { return open_track_p(t, k, NULL, 0); }
int music_track_path(unsigned t, char *out, unsigned outsz)
{
    int k; char p[300]; FILE *f = open_track_p(t, &k, p, sizeof p);
    if (!f) return -1;
    fclose(f);
    snprintf(out, outsz, "%s", p);
    return 0;
}
/* by extension; anything else is sniffed (RIFF = WAV, OggS = Ogg Vorbis, fLaC = FLAC, ....ftyp = MP4 AAC,
 * an ADTS header FFF with layer 0 = AAC, else MP3) */
static FILE *open_path(const char *path, int *k)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    const char *dot = strrchr(path, '.');
    if (dot && !strcasecmp(dot, ".mp3")) *k = K_MP3;
    else if (dot && !strcasecmp(dot, ".wav")) *k = K_WAV;
    else if (dot && !strcasecmp(dot, ".ogg")) *k = K_OGG;
    else if (dot && !strcasecmp(dot, ".flac")) *k = K_FLAC;
    else if (dot && (!strcasecmp(dot, ".m4a") || !strcasecmp(dot, ".aac") || !strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".m4b"))) *k = K_AAC;
    else {
        unsigned char m[8] = { 0 };
        size_t n = fread(m, 1, 8, f); fseek(f, 0, SEEK_SET);
        *k = n >= 4 && !memcmp(m, "RIFF", 4) ? K_WAV : n >= 4 && !memcmp(m, "OggS", 4) ? K_OGG :
             n >= 4 && !memcmp(m, "fLaC", 4) ? K_FLAC : n == 8 && !memcmp(m + 4, "ftyp", 4) ? K_AAC :
             n >= 2 && m[0] == 0xFF && (m[1] & 0xF6) == 0xF0 ? K_AAC : K_MP3;
    }
    return f;
}

static unsigned tcount;
unsigned music_track_count(void) { return tcount; }   /* cached: queries must be fast */
unsigned music_rescan(void)
{
    unsigned n = 0; int m;
    for (unsigned t = 1; t <= 999; t++) {
        FILE *f = open_track(t, &m);
        if (!f) break;
        fclose(f); n++;
    }
    return tcount = n;
}

uint32_t music_read_mc(int16_t *out, uint32_t n, unsigned *nch, uint8_t pos[MUS_MAXCH])
{
    unsigned r = atomic_load(&rd), nc = atomic_load(&ring_nch);
    *nch = nc;
    if (pos) memcpy(pos, ring_pos, MUS_MAXCH);
    unsigned fr = atomic_load(&flush_req);
    if (fr != atomic_load(&flush_done)) {           /* consumer-side flush */
        r = atomic_load(&wr); atomic_store(&rd, r); atomic_store(&pos_frames, 0); atomic_store(&flush_done, fr);
    }
    if (atomic_load(&state) != MUS_PLAY) return 0;
    unsigned avail = atomic_load(&wr) - r;
    if (avail < n) {
        if (!eof) starves++;
        else if (!avail) { atomic_store(&state, MUS_STOP); atomic_fetch_add(&ended, 1); return 0; }
        n = avail;
    }
    for (uint32_t i = 0; i < n; i++) {
        unsigned k = (r + i) & (RING - 1);
        for (unsigned c = 0; c < nc; c++) out[nc * i + c] = ring[MUS_MAXCH * k + c];
    }
    atomic_store(&rd, r + n);
    atomic_fetch_add(&pos_frames, n);
    return n;
}
/* stereo view (1.3 API): 3-8 channel music comes out as its stereo downmix */
uint32_t music_read(int16_t *out, uint32_t n)
{
    static int16_t t[1024 * MUS_MAXCH];
    uint32_t done = 0;
    if (!n) { unsigned nc; return music_read_mc(t, 0, &nc, NULL); }   /* n = 0 still answers a flush */
    while (done < n) {
        unsigned nc; uint8_t p[MUS_MAXCH];
        uint32_t want = n - done > 1024 ? 1024 : n - done;
        uint32_t got = music_read_mc(t, want, &nc, p);
        if (nc <= 2) memcpy(out + 2 * done, t, (size_t)got * 4);
        else chmap_to_stereo(t, got, p, nc, out + 2 * done);
        done += got;
        if (got < want) break;
    }
    return done;
}
unsigned music_channels(void) { return atomic_load(&ring_nch); }

static void flush(void)
{
    unsigned f = atomic_fetch_add(&flush_req, 1) + 1;
    for (int i = 0; i < 100 && atomic_load(&flush_done) != f; i++) {
        struct timespec ts = { 0, 1000000 }; nanosleep(&ts, NULL);
    }
}

static void close_cur(void)
{
    mi_close(); mp3_skip_frames = mp3_skip_samples = 0;
    if (vb) stb_vorbis_close(vb);
    vb = NULL;
    if (fl) drflac_close(fl);
    fl = NULL;
    if (aa) aac_close(aa);
    aa = NULL;
    if (fp) fclose(fp);
    fp = NULL;
}

static void push(const int16_t *s, uint32_t n)
{
    unsigned w = atomic_load(&wr);
    const unsigned nc = (unsigned)dch;
    for (uint32_t i = 0; i < n; i++) {
        unsigned k = (w + i) & (RING - 1);
        for (unsigned c = 0; c < nc; c++) ring[MUS_MAXCH * k + c] = s[nc * i + c];
    }
    atomic_store(&wr, w + n);
}

static void rewind_cur(void)
{
    if (kind == K_MP3) { fseek(fp, 0, SEEK_SET); ilen = 0; mp3dec_init(&dec); mp3_skip_frames = mp3_skip_samples = 0; }
    else if (kind == K_OGG) stb_vorbis_seek_start(vb);
    else if (kind == K_FLAC) drflac_seek_to_pcm_frame(fl, 0);
    else if (kind == K_AAC) aac_seek(aa, 0);
    else wav_rewind(fp, &wi);
}

/* start part-way into the file (CoCoMp3 interlude resume) */
static void seek_ms(uint32_t ms)
{
    if (!ms) return;
    if (kind == K_WAV) {
        uint32_t blk = (uint32_t)(wi.ch * wi.bits / 8), fr = (uint32_t)((uint64_t)ms * wi.rate / 1000u);
        uint64_t off = (uint64_t)fr * blk;
        if (!blk || off >= wi.data_bytes) return;
        if (fseek(fp, wi.data_off + (long)off, SEEK_SET) == 0) wi.data_left = wi.data_bytes - (uint32_t)off;
    } else if (kind == K_OGG) {
        stb_vorbis_info in = stb_vorbis_get_info(vb);
        stb_vorbis_seek(vb, (unsigned)((uint64_t)ms * in.sample_rate / 1000u));
    } else if (kind == K_FLAC) {
        uint64_t f = (uint64_t)ms * fl->sampleRate / 1000u;
        if (f < fl->totalPCMFrameCount || !fl->totalPCMFrameCount) drflac_seek_to_pcm_frame(fl, f);
    } else if (kind == K_AAC) {
        aac_seek(aa, (uint64_t)ms * aac_rate(aa) / 1000u);     /* past the end: stays at the start */
    } else {                                    /* MP3: the frame index (1.4) */
        while (!mi.done && (!mi.n || mi_ms(mi.n) <= ms)) if (!mi_step()) break;
        if (!mi.n || !mi.spf) return;
        uint64_t tgt = (uint64_t)ms * mi.sr / 1000u;
        uint32_t k = (uint32_t)(tgt / mi.spf);
        if (k >= mi.n) k = mi.n - 1;
        uint32_t s = k >= 2 ? k - 2 : 0;        /* two frames earlier refill the bit reservoir; dropped */
        if (fseek(fp, (long)mi.off[s], SEEK_SET)) return;
        ilen = 0; mp3dec_init(&dec);
        mp3_skip_frames = k - s; mp3_skip_samples = (uint32_t)(tgt - (uint64_t)k * mi.spf);
    }
}
/* 1.4: from anywhere in the file */
static void seek_abs(uint32_t ms) { rewind_cur(); seek_ms(ms); }

/* length of the open file in ms, 0 = unknown (MP3: once the index is complete) */
static uint32_t file_total_ms(void)
{
    if (kind == K_WAV) { uint32_t blk = (uint32_t)(wi.ch * wi.bits / 8); return blk && wi.rate ? (uint32_t)((uint64_t)wi.data_bytes / blk * 1000u / wi.rate) : 0; }
    if (kind == K_OGG) { stb_vorbis_info in = stb_vorbis_get_info(vb); return in.sample_rate ? (uint32_t)((uint64_t)stb_vorbis_stream_length_in_samples(vb) * 1000u / in.sample_rate) : 0; }
    if (kind == K_FLAC) return fl->sampleRate ? (uint32_t)(fl->totalPCMFrameCount * 1000u / fl->sampleRate) : 0;
    if (kind == K_AAC) return aac_rate(aa) ? (uint32_t)(aac_length(aa) * 1000u / aac_rate(aa)) : 0;
    return mi.done ? mi_ms(mi.n) : 0;
}
/* a position request -> ms in the file: 0 ok, 1 = at or past the end of a track that does not loop,
 * -1 = a percentage of an unknown length. A looping track wraps (seek within the loop). */
static int resolve(uint32_t val, int mode, uint32_t *ms)
{
    if (kind == K_MP3) { while (mi_step()) {} atomic_store(&total_ms, file_total_ms()); }
    uint32_t tot = atomic_load(&total_ms);
    if (mode == MUS_POS_PCT) { if (!tot) return -1; *ms = (uint32_t)((uint64_t)tot * (val > 10000 ? 10000 : val) / 10000u); }
    else *ms = val;
    if (tot && *ms >= tot) { if (!loop) return 1; *ms %= tot; }
    return 0;
}
static const char *pos_str(char *b, unsigned n, uint32_t ms)
{
    snprintf(b, n, "%u:%02u.%03u", ms / 60000u, ms / 1000u % 60u, ms % 1000u); return b;
}

/* decode one chunk into st[] as s16 with dch channels (2 = stereo); returns frames, sets rate */
static uint32_t decode_chunk(int *rate)
{
    if (kind == K_WAV) {
        *rate = (int)wi.rate;
        return dch == 2 ? wav_read(fp, &wi, st, 1152) : wav_read_n(fp, &wi, st, 1152);
    }
    if (kind == K_OGG) {
        stb_vorbis_info in = stb_vorbis_get_info(vb);
        *rate = (int)in.sample_rate;
        int n = stb_vorbis_get_samples_short_interleaved(vb, dch, st, 1024 * dch);
        return n > 0 ? (uint32_t)n : 0;
    }
    if (kind == K_FLAC) {
        *rate = (int)fl->sampleRate;
        if (fl->channels == 1) {                 /* mono: L = R, as mono WAV / MP3 */
            uint32_t n = (uint32_t)drflac_read_pcm_frames_s16(fl, 1024, pcm);
            for (uint32_t i = 0; i < n; i++) st[2 * i] = st[2 * i + 1] = pcm[i];
            return n;
        }
        return (uint32_t)drflac_read_pcm_frames_s16(fl, 1024, st);
    }
    if (kind == K_AAC) {
        *rate = (int)aac_rate(aa);
        if (aac_channels(aa) == 1) {             /* mono: L = R */
            uint32_t n = aac_read(aa, pcm, 1024);
            for (uint32_t i = 0; i < n; i++) st[2 * i] = st[2 * i + 1] = pcm[i];
            return n;
        }
        return aac_read(aa, st, 1024);
    }
    for (int tries = 0; tries < 64; tries++) {
        if (ilen < sizeof ibuf / 2) ilen += fread(ibuf + ilen, 1, sizeof ibuf - ilen, fp);
        if (!ilen) return 0;
        mp3dec_frame_info_t info; memset(&info, 0, sizeof info);
        int s = mp3dec_decode_frame(&dec, ibuf, (int)ilen, pcm, &info);
        size_t used = info.frame_bytes ? (size_t)info.frame_bytes : ilen; /* drop junk */
        memmove(ibuf, ibuf + used, ilen - used); ilen -= used;
        if (mp3_skip_frames && (s > 0 || (info.frame_bytes && info.hz))) { mp3_skip_frames--; tries--; continue; }   /* seek warm-up */
        if (s > 0) {
            uint32_t drop = mp3_skip_samples < (uint32_t)s ? mp3_skip_samples : (uint32_t)s;
            mp3_skip_samples -= drop;
            if (drop == (uint32_t)s) continue;
            const int16_t *src = pcm + (size_t)drop * (unsigned)info.channels; s -= (int)drop;
            *rate = info.hz;
            if (info.channels == 1) for (int i = 0; i < s; i++) st[2 * i] = st[2 * i + 1] = src[i];
            else memmove(st, src, (size_t)s * 4);
            return (uint32_t)s;
        }
    }
    return 0;
}

/* resample a decoded chunk to the mixer rate and queue it */
static void emit(uint32_t n, int rate)
{
    if (rate != rs_rate) { if (dch == 2) rs_init(&rs, (uint32_t)rate, out_rate); else rsn_init(&rsn, (uint32_t)rate, out_rate, dch); rs_rate = rate; }
    push(outb, dch == 2 ? rs_process(&rs, st, n, outb, TMPF) : rsn_process(&rsn, st, n, outb, TMPF));
}
/* dr_flac reads through the open FILE */
static size_t fl_read(void *u, void *b, size_t n) { return fread(b, 1, n, (FILE *)u); }
static drflac_bool32 fl_seek(void *u, int off, drflac_seek_origin o)
{
    return fseek((FILE *)u, off, o == DRFLAC_SEEK_SET ? SEEK_SET : o == DRFLAC_SEEK_END ? SEEK_END : SEEK_CUR) == 0;
}
static drflac_bool32 fl_tell(void *u, drflac_int64 *p) { long t = ftell((FILE *)u); if (t < 0) return 0; *p = t; return 1; }

int music_service(void)
{
    int r = atomic_exchange(&req, R_NONE), reopen = 0;
    if (r == R_STOP) { close_cur(); flush(); return 1; }
    if (r == R_NONE && atomic_exchange(&seek_pending, 0)) {          /* 1.4 SEEK while playing / paused */
        uint32_t v; int md; char b1[24];
        pthread_mutex_lock(&req_mx); v = req_seek_val; md = req_seek_mode; pthread_mutex_unlock(&req_mx);
        if (!fp) {           /* the file was read to its end (its last < 1 s is in the ring): open it again there */
            if (!cur_path[0]) { plat_log("music: seek ignored (nothing open)"); return 1; }
            pthread_mutex_lock(&req_mx);
            snprintf(req_path, sizeof req_path, "%s", cur_path); req_start_ms = v; req_start_mode = md;
            req_loop = atomic_load(&cur_loop);
            pthread_mutex_unlock(&req_mx);
            reopen = atomic_load(&state) == MUS_PAUSE ? 2 : 1; r = R_PLAY;
        } else {
            uint32_t ms = 0; int rr = resolve(v, md, &ms);
            if (rr < 0) { plat_log("music: seek to %u.%02u%% ignored: length unknown", v / 100, v % 100); return 1; }
            flush();
            if (rr > 0) { plat_log("music: seek to the end (%s): track ends", pos_str(b1, sizeof b1, md ? atomic_load(&total_ms) : v)); close_cur(); eof = 1; return 1; }
            seek_abs(ms); rs_rate = 0;
            atomic_store(&start_ms_cur, ms);
            plat_log("music: seek to %s", pos_str(b1, sizeof b1, ms));
            for (int i = 0; i < 4 && fp; i++) { int rate; uint32_t n = decode_chunk(&rate); if (!n) break; emit(n, rate); }
            return 1;
        }
    }
    if (r == R_PLAY) {
        close_cur(); flush();
        char path[512]; uint32_t start;
        pthread_mutex_lock(&req_mx);
        int t = req_track; loop = req_loop; snprintf(path, sizeof path, "%s", req_path); start = req_start_ms;
        int smode = req_start_mode;
        pthread_mutex_unlock(&req_mx);
        eof = 0; rs_rate = 0; atomic_store(&total_ms, 0); atomic_store(&cur_loop, loop);
        if (path[0]) { fp = open_path(path, &kind); snprintf(cur_path, sizeof cur_path, "%s", path); }
        else fp = open_track_p((unsigned)t, &kind, cur_path, sizeof cur_path);
        if (!fp) {
            if (path[0]) plat_log("music: %s not found", path); else plat_log("music: track %d not found", t);
            atomic_store(&state, MUS_STOP); return 1;
        }
        static const char *kn[] = { "wav", "mp3", "ogg", "flac", "aac" };
        dch = 2; memset(dpos, CP_NONE, sizeof dpos);
        if (kind == K_MP3) { ilen = 0; mp3dec_init(&dec); }
        else if (kind == K_OGG) {
            int err = 0;
            vb = stb_vorbis_open_file(fp, 0, &err, NULL);
            if (!vb) { plat_log("music: bad ogg %s (%d)", path[0] ? path : "", err); close_cur(); atomic_store(&state, MUS_STOP); return 1; }
            int c = stb_vorbis_get_info(vb).channels;     /* 3-8: native channels in Vorbis order */
            if (c > 2 && c <= MUS_MAXCH) { dch = c; chmap_vorbis((unsigned)c, dpos); }
        }
        else if (kind == K_FLAC) {
            fl = drflac_open(fl_read, fl_seek, fl_tell, fp, NULL);
            if (!fl || fl->channels < 1 || fl->channels > MUS_MAXCH || !fl->sampleRate) {
                plat_log("music: bad flac %s", path[0] ? path : ""); close_cur(); atomic_store(&state, MUS_STOP); return 1;
            }
            if (fl->channels > 2) { dch = fl->channels; chmap_from_mask(0, (unsigned)dch, dpos); }   /* FLAC = WAV order */
        }
        else if (kind == K_AAC) {
            char why[96];
            aa = aac_open(fp, why, sizeof why);
            if (!aa) { plat_log("music: bad aac %s (%s)", path[0] ? path : "", why); close_cur(); atomic_store(&state, MUS_STOP); return 1; }
            unsigned c = aac_channels(aa);
            if (c > 2) { dch = (int)c; memcpy(dpos, aac_pos(aa), sizeof dpos); }
        }
        else if (wav_open(fp, &wi)) { plat_log("music: bad wav %d", t); close_cur(); atomic_store(&state, MUS_STOP); return 1; }
        else if (wi.ch > 2) { dch = wi.ch; chmap_from_mask(wi.chmask, (unsigned)dch, dpos); }
        atomic_store(&ring_nch, (unsigned)dch); memcpy(ring_pos, dpos, sizeof ring_pos);   /* the ring is empty (flushed) */
        if (kind == K_MP3) mi_open(cur_path);
        atomic_store(&total_ms, file_total_ms());
        uint32_t sms = 0; int past = 0; char from[40] = "", b1[24];
        if (start || smode == MUS_POS_PCT) {
            int rr = resolve(start, smode, &sms);
            if (rr < 0) { plat_log("music: start at %u.%02u%% ignored: length unknown", start / 100, start % 100); sms = 0; }
            else if (rr > 0) { if (path[0] && !reopen) sms = 0; else past = 1; }   /* by path (CoCoMp3 resume): from the start, as before 1.4 */
            else if (sms) { seek_abs(sms); snprintf(from, sizeof from, " from %s", pos_str(b1, sizeof b1, sms)); }
        }
        atomic_store(&start_ms_cur, sms);
        char chs[16] = ""; if (dch > 2) snprintf(chs, sizeof chs, ", %d ch", dch);
        if (reopen) plat_log("music: seek to %s (file opened again)", from[0] ? from + 6 : "0:00.000");
        else if (path[0]) plat_log("music: playing %s (%s%s)%s%s", path, kn[kind], chs, loop ? " loop" : "", from);
        else { const char *bn = strrchr(cur_path, '/');
               plat_log("music: playing track %d (%s%s)%s%s: %s", t, kn[kind], chs, loop ? " loop" : "", from, bn ? bn + 1 : cur_path); }
        if (past) {                                          /* start at / past the end: the track ends at once */
            plat_log("music: start position is past the end: track ends");
            close_cur(); eof = 1;
            if (atomic_load(&req) == R_NONE) atomic_store(&state, MUS_PLAY);
            return 1;
        }
        /* prefill a little before starting so playback starts clean */
        for (int i = 0; i < 4 && fp; i++) {
            int rate; uint32_t n = decode_chunk(&rate);
            if (!n) break;
            emit(n, rate);
        }
        if (atomic_load(&req) == R_NONE) atomic_store(&state, reopen == 2 ? MUS_PAUSE : MUS_PLAY);
        return 1;
    }
    if (!fp) return 0;
    if (RING - (atomic_load(&wr) - atomic_load(&rd)) < TMPF) {          /* full: build the MP3 index meanwhile */
        if (kind == K_MP3 && !mi.done) { if (!mi_step()) atomic_store(&total_ms, file_total_ms()); return 1; }
        return 0;
    }
    int rate; uint32_t n = decode_chunk(&rate);
    if (!n) {
        if (loop) { rewind_cur(); n = decode_chunk(&rate); }
        if (!n) { close_cur(); eof = 1; return 1; }
    }
    emit(n, rate);
    return 1;
}
