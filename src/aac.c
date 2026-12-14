/* aac.c - AAC music files: own small MP4 (.m4a/.mp4) demuxer + raw ADTS (.aac) framing, decoded by
 * the vendored FAAD2 2.11.4 (src/vendor/faad2, GPL-2.0-or-later; "Code from FAAD2 is copyright (c)
 * Nero AG, www.nero.com"). Both containers become one table of frame offsets/sizes, so seeking and
 * looping work the same way for both.
 *
 * Timing: FAAD2 drops the output of the first frame it decodes (one frame of decoder delay, 1024
 * samples for AAC-LC, 2048 at the output rate with SBR). An MP4 edit list (edts/elst media_time) or an
 * iTunes iTunSMPB tag gives the encoder priming; whatever priming is left after FAAD2's own drop is
 * skipped, and the elst segment duration / iTunSMPB length trims the encoder padding at the end, so
 * a looped .m4a joins without a gap (ffmpeg writes the elst duration in the movie timescale, 1/1000 s
 * by default: the end is then exact to 1 ms). ADTS has no such data: FAAD2's drop removes the usual
 * 1024-sample priming, and the padding at the end (< 1 frame, ~23 ms) stays in a loop.
 * Seek to frame f: a fresh decoder starts one AAC frame before the one holding f (MDCT overlap +
 * SBR history) and the extra output is dropped, sample-accurately; seek 0 == a fresh open.
 * GPL-2.0-or-later. */
#include "aac.h"
#include "chmap.h"
#include <stdlib.h>
#include <string.h>

#ifndef AVB_HAVE_AAC
struct aac_s { int unused; };
int aac_available(void) { return 0; }
aac_t *aac_open(FILE *f, char *err, unsigned errsz)
{
    (void)f; if (err && errsz) snprintf(err, errsz, "AAC support not built in (make AAC=0)");
    return NULL;
}
unsigned aac_channels(const aac_t *a) { (void)a; return 0; }
unsigned aac_rate(const aac_t *a) { (void)a; return 0; }
const uint8_t *aac_pos(const aac_t *a) { (void)a; return NULL; }
const char *aac_container(const aac_t *a) { (void)a; return ""; }
uint64_t aac_length(const aac_t *a) { (void)a; return 0; }
uint32_t aac_read(aac_t *a, int16_t *out, uint32_t max) { (void)a; (void)out; (void)max; return 0; }
int aac_seek(aac_t *a, uint64_t f) { (void)a; (void)f; return -1; }
void aac_close(aac_t *a) { (void)a; }
#else
#include "neaacdec.h"

#define FRBUF 8192                 /* largest ADTS frame (13-bit length) / 8-channel MP4 sample */
#define PENDMAX (2048 * 8)         /* one decoded frame: 2048 frames (SBR) x 8 channels */
#define MOOVMAX (64u << 20)

struct aac_s {
    FILE *f;
    NeAACDecHandle h;
    int mp4;
    uint8_t asc[64]; unsigned asclen;          /* MP4 AudioSpecificConfig */
    uint64_t *off; uint32_t *sz; uint32_t nfr, cap, next;
    unsigned ch, rate, fl;                     /* output channels / rate / frames per AAC frame */
    uint8_t pos[CHMAP_MAXCH];
    uint64_t skip, len, done, drop;            /* see the header comment; len 0 = unknown */
    uint32_t pn, pi;
    int16_t pend[PENDMAX];
    uint8_t buf[FRBUF + 16];
};

int aac_available(void) { return 1; }
unsigned aac_channels(const aac_t *a) { return a->ch; }
unsigned aac_rate(const aac_t *a) { return a->rate; }
const uint8_t *aac_pos(const aac_t *a) { return a->pos; }
const char *aac_container(const aac_t *a) { return a->mp4 ? "m4a" : "adts"; }
uint64_t aac_length(const aac_t *a)
{
    if (a->len) return a->len;
    uint64_t t = (uint64_t)a->nfr * a->fl;
    return t > a->skip ? t - a->skip : 0;
}

static int add_frame(aac_t *a, uint64_t off, uint32_t sz)
{
    if (a->nfr >= 4000000u) return -1;                 /* ~24 h at 48 kHz: refused, not loaded */
    if (a->nfr == a->cap) {
        uint32_t c = a->cap ? a->cap * 2 : 4096;
        uint64_t *o = realloc(a->off, c * sizeof *o); if (!o) return -1; a->off = o;
        uint32_t *s = realloc(a->sz, c * sizeof *s);  if (!s) return -1; a->sz = s;
        a->cap = c;
    }
    a->off[a->nfr] = off; a->sz[a->nfr] = sz; a->nfr++;
    return 0;
}

/* ------------------------------------------------------------------ MP4 */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
/* next child box in [*p, end): type and payload; returns 0 at the end or on a broken size */
static int next_box(const uint8_t **p, const uint8_t *end, char type[5], const uint8_t **pl, size_t *plen)
{
    if (end - *p < 8) return 0;
    uint64_t sz = be32(*p); size_t h = 8;
    memcpy(type, *p + 4, 4); type[4] = 0;
    if (sz == 1) { if (end - *p < 16) return 0; sz = be64(*p + 8); h = 16; }
    else if (sz == 0) sz = (uint64_t)(end - *p);
    if (sz < h || sz > (uint64_t)(end - *p)) return 0;
    *pl = *p + h; *plen = (size_t)(sz - h); *p += sz;
    return 1;
}
static const uint8_t *child(const uint8_t *p, size_t n, const char *type, size_t *len)
{
    const uint8_t *end = p + n, *pl; size_t pn; char t[5];
    while (next_box(&p, end, t, &pl, &pn)) if (!memcmp(t, type, 4)) { *len = pn; return pl; }
    return NULL;
}
static const uint8_t *path(const uint8_t *p, size_t n, const char *const *types, size_t *len)
{
    for (; *types && p; types++) p = child(p, n, *types, &n);
    *len = n; return p;
}
static uint32_t desc_len(const uint8_t **p, const uint8_t *end)
{
    uint32_t l = 0;
    for (int i = 0; i < 4 && *p < end; i++) { uint8_t b = *(*p)++; l = l << 7 | (b & 0x7F); if (!(b & 0x80)) break; }
    return l;
}
/* esds descriptors: 03 ES -> 04 DecoderConfig (object type) -> 05 DecoderSpecificInfo (the ASC) */
static void esds_walk(aac_t *a, const uint8_t *p, const uint8_t *end, int *oti)
{
    while (p + 2 <= end) {
        uint8_t tag = *p++; uint32_t l = desc_len(&p, end);
        const uint8_t *e = p + l > end ? end : p + l;
        if (tag == 3 && e - p >= 3) {
            const uint8_t *q = p + 3; uint8_t fl = p[2];
            if (fl & 0x80) q += 2;
            if ((fl & 0x40) && q < e) q += 1 + *q;
            if (fl & 0x20) q += 2;
            if (q < e) esds_walk(a, q, e, oti);
        } else if (tag == 4 && e - p >= 13) {
            *oti = p[0]; esds_walk(a, p + 13, e, oti);
        } else if (tag == 5 && l && l <= sizeof a->asc) {
            memcpy(a->asc, p, l); a->asclen = l;
        }
        p = e;
    }
}
static int mp4_open(aac_t *a, uint64_t *prime_ts, uint32_t *mdhd_ts, uint64_t *seg, uint32_t *mvhd_ts,
                    uint32_t smpb[3], char *err, unsigned errsz)
{
    uint8_t h[16]; uint64_t at = 0; uint8_t *moov = NULL; size_t mlen = 0;
    for (;;) {                                         /* top level: find moov */
        if (fseek(a->f, (long)at, SEEK_SET) || fread(h, 1, 8, a->f) != 8) break;
        uint64_t sz = be32(h); unsigned hl = 8;
        if (sz == 1) { if (fread(h + 8, 1, 8, a->f) != 8) break; sz = be64(h + 8); hl = 16; }
        else if (sz == 0) { long c = ftell(a->f); fseek(a->f, 0, SEEK_END); sz = (uint64_t)ftell(a->f) - at; fseek(a->f, c, SEEK_SET); }
        if (sz < hl) break;
        if (!memcmp(h + 4, "moov", 4)) {
            if (sz - hl > MOOVMAX) { snprintf(err, errsz, "moov too large"); return -1; }
            mlen = (size_t)(sz - hl); moov = malloc(mlen ? mlen : 1);
            if (!moov || fread(moov, 1, mlen, a->f) != mlen) { free(moov); snprintf(err, errsz, "short moov"); return -1; }
            break;
        }
        if (!memcmp(h + 4, "moof", 4)) { snprintf(err, errsz, "fragmented MP4 is not supported"); return -1; }
        at += sz;
    }
    if (!moov) { snprintf(err, errsz, "no moov box"); return -1; }
    int rc = -1; size_t n;
    const uint8_t *mv = child(moov, mlen, "mvhd", &n);
    if (mv && n >= 20) *mvhd_ts = be32(mv + (mv[0] == 1 ? 20 : 12));
    const uint8_t *p = moov, *end = moov + mlen, *tk; size_t tn; char t[5];
    snprintf(err, errsz, "no AAC audio track");
    while (rc && next_box(&p, end, t, &tk, &tn)) {
        if (memcmp(t, "trak", 4)) continue;
        static const char *const P_HDLR[] = { "mdia", "hdlr", NULL }, *const P_MDHD[] = { "mdia", "mdhd", NULL },
                                 *const P_STBL[] = { "mdia", "minf", "stbl", NULL }, *const P_ELST[] = { "edts", "elst", NULL };
        const uint8_t *hd = path(tk, tn, P_HDLR, &n);
        if (!hd || n < 12 || memcmp(hd + 8, "soun", 4)) continue;
        const uint8_t *md = path(tk, tn, P_MDHD, &n);
        if (md && n >= 24) *mdhd_ts = be32(md + (md[0] == 1 ? 20 : 12));
        size_t sn; const uint8_t *stbl = path(tk, tn, P_STBL, &sn);
        if (!stbl) continue;
        const uint8_t *sd = child(stbl, sn, "stsd", &n);
        if (!sd || n < 16 || memcmp(sd + 12, "mp4a", 4)) { snprintf(err, errsz, "audio track is not AAC (mp4a)"); continue; }
        size_t en = be32(sd + 8); if (en < 8 + 28 || en > n - 8) continue;
        const uint8_t *e = sd + 16; en -= 8;            /* mp4a sample entry payload */
        unsigned ver = (unsigned)e[8] << 8 | e[9], skip = 28 + (ver == 1 ? 16 : ver == 2 ? 36 : 0);
        if (en < skip) continue;
        size_t xn; const uint8_t *es = child(e + skip, en - skip, "esds", &xn);
        if (!es) { const uint8_t *w = child(e + skip, en - skip, "wave", &xn); if (w) es = child(w, xn, "esds", &xn); }
        int oti = 0x40; a->asclen = 0;
        if (es && xn > 4) esds_walk(a, es + 4, es + xn, &oti);
        if (oti != 0x40 && (oti < 0x66 || oti > 0x68)) { snprintf(err, errsz, "mp4a object type 0x%02X is not AAC", oti); continue; }
        if (!a->asclen) { snprintf(err, errsz, "no AudioSpecificConfig"); continue; }
        /* sample table: stsz sizes, stco/co64 chunk offsets, stsc samples per chunk */
        size_t zn, cn, cn64, scn;
        const uint8_t *sz = child(stbl, sn, "stsz", &zn), *co = child(stbl, sn, "stco", &cn), *c64 = child(stbl, sn, "co64", &cn64),
                      *sc = child(stbl, sn, "stsc", &scn);
        if (!sz || zn < 12 || (!co && !c64) || !sc || scn < 8) { snprintf(err, errsz, "broken sample table"); continue; }
        uint32_t fixed = be32(sz + 4), ns = be32(sz + 8);
        if ((!fixed && (uint64_t)ns * 4 > zn - 12) || ns > 4000000u) continue;    /* > ~24 h at 48 kHz (48 MB of index): refused */
        uint32_t nch = co ? be32(co + 4) : be32(c64 + 4);
        if (co ? (uint64_t)nch * 4 > cn - 8 : (uint64_t)nch * 8 > cn64 - 8) continue;
        uint32_t ne = be32(sc + 4); if ((uint64_t)ne * 12 > scn - 8 || !ne) continue;
        uint32_t s = 0; int bad = 0;
        for (uint32_t k = 0; k < ne && s < ns && !bad; k++) {
            const uint8_t *r = sc + 8 + 12 * k;
            uint32_t first = be32(r), spc = be32(r + 4), last = k + 1 < ne ? be32(r + 12) - 1 : nch;
            for (uint32_t c = first; c >= 1 && c <= last && c <= nch && s < ns; c++) {
                uint64_t o = co ? be32(co + 8 + 4 * (c - 1)) : be64(c64 + 8 + 8 * (c - 1));
                for (uint32_t i = 0; i < spc && s < ns; i++, s++) {
                    uint32_t z = fixed ? fixed : be32(sz + 12 + 4 * s);
                    if (add_frame(a, o, z)) { bad = 1; break; }
                    o += z;
                }
            }
        }
        if (bad || !a->nfr) { snprintf(err, errsz, "broken sample table"); continue; }
        const uint8_t *el = path(tk, tn, P_ELST, &n);
        if (el && n >= 8) {
            int v1 = el[0] == 1; uint32_t cnt = be32(el + 4); const uint8_t *r = el + 8;
            for (uint32_t k = 0; k < cnt && r + (v1 ? 20 : 12) <= el + n; k++, r += v1 ? 20 : 12) {
                int64_t mt = v1 ? (int64_t)be64(r + 8) : (int32_t)be32(r + 4);
                if (mt < 0) continue;                  /* an empty edit (a delay): ignored */
                *seg = v1 ? be64(r) : be32(r); *prime_ts = (uint64_t)mt;
                break;
            }
        }
        rc = 0;
    }
    /* iTunes gapless tag: ' 00000000 PRIMING PADDING LENGTH' in udta/meta/ilst/----/data */
    for (size_t i = 0; !rc && i + 8 <= mlen; i++) {
        if (memcmp(moov + i, "iTunSMPB", 8)) continue;
        for (size_t j = i + 8; j + 16 < mlen && j < i + 64; j++) {
            if (memcmp(moov + j, "data", 4)) continue;
            uint32_t bl = be32(moov + j - 4);
            if (bl < 16 || j - 4 + bl > mlen) break;
            char s[160]; size_t sl = bl - 16 < sizeof s - 1 ? bl - 16 : sizeof s - 1;
            memcpy(s, moov + j + 12, sl); s[sl] = 0;
            unsigned z, pr, pd; unsigned long long ln;
            if (sscanf(s, "%x %x %x %llx", &z, &pr, &pd, &ln) == 4) { smpb[0] = pr; smpb[1] = pd; smpb[2] = (uint32_t)ln; }
            break;
        }
        break;
    }
    free(moov);
    return rc;
}

/* ------------------------------------------------------------------ ADTS */
static int adts_hdr(const uint8_t *b, uint32_t *len)
{
    if (b[0] != 0xFF || (b[1] & 0xF6) != 0xF0 || ((b[2] >> 2) & 0xF) > 12) return 0;
    *len = (uint32_t)(b[3] & 3) << 11 | (uint32_t)b[4] << 3 | b[5] >> 5;
    return *len >= (b[1] & 1 ? 7u : 9u);
}
static int adts_scan(aac_t *a)
{
    uint8_t b[10]; uint64_t at = 0;
    if (fseek(a->f, 0, SEEK_SET) || fread(b, 1, 10, a->f) != 10) return -1;
    if (!memcmp(b, "ID3", 3))                          /* ID3v2 tag in front */
        at = 10 + ((uint64_t)(b[6] & 0x7F) << 21 | (b[7] & 0x7F) << 14 | (b[8] & 0x7F) << 7 | (b[9] & 0x7F)) + (b[5] & 0x10 ? 10 : 0);
    for (;;) {
        uint32_t len;
        if (fseek(a->f, (long)at, SEEK_SET) || fread(b, 1, 7, a->f) != 7) break;
        if (adts_hdr(b, &len) && len <= FRBUF) { if (add_frame(a, at, len)) return -1; at += len; continue; }
        /* lost sync: search the next header that is followed by another one (or the end) */
        int c; uint64_t p = at + 1;
        fseek(a->f, (long)p, SEEK_SET);
        for (;;) {
            while ((c = fgetc(a->f)) != EOF && c != 0xFF) p++;
            if (c == EOF) return a->nfr ? 0 : -1;
            uint8_t h[7]; h[0] = 0xFF;
            if (fread(h + 1, 1, 6, a->f) != 6) return a->nfr ? 0 : -1;
            uint32_t l2, l3; uint8_t h2[7];
            if (adts_hdr(h, &l2) && !fseek(a->f, (long)(p + l2), SEEK_SET) &&
                (fread(h2, 1, 7, a->f) != 7 || adts_hdr(h2, &l3))) { at = p; break; }
            p++; fseek(a->f, (long)p, SEEK_SET);
        }
    }
    return a->nfr ? 0 : -1;
}

/* ------------------------------------------------------------------ decoding */
static int dec_start(aac_t *a)
{
    if (a->h) NeAACDecClose(a->h);
    a->h = NeAACDecOpen();
    if (!a->h) return -1;
    NeAACDecConfigurationPtr c = NeAACDecGetCurrentConfiguration(a->h);
    c->outputFormat = FAAD_FMT_16BIT; c->downMatrix = 0; c->dontUpSampleImplicitSBR = 0;
    NeAACDecSetConfiguration(a->h, c);
    unsigned long r; unsigned char ch;
    if (a->mp4) return (signed char)NeAACDecInit2(a->h, a->asc, a->asclen, &r, &ch) < 0 ? -1 : 0;   /* returns char: unsigned on ARM */
    uint32_t z = a->sz[0];
    if (fseek(a->f, (long)a->off[0], SEEK_SET) || fread(a->buf, 1, z, a->f) != z) return -1;
    return NeAACDecInit(a->h, a->buf, z, &r, &ch) < 0 ? -1 : 0;
}
/* decode the next frame into pend[] (may be 0 frames: FAAD2's first frame, a broken frame) */
static int dec_frame(aac_t *a, NeAACDecFrameInfo *fi)
{
    if (a->next >= a->nfr) return -1;
    uint32_t z = a->sz[a->next]; uint64_t o = a->off[a->next++];
    a->pn = a->pi = 0;
    if (!z || z > FRBUF || fseek(a->f, (long)o, SEEK_SET) || fread(a->buf, 1, z, a->f) != z) return 0;
    memset(a->buf + z, 0, 16);
    int16_t *s = NeAACDecDecode(a->h, fi, a->buf, z);
    if (fi->error || !s || !fi->samples || !fi->channels) return 0;
    uint32_t fr = (uint32_t)(fi->samples / fi->channels);
    if (!a->ch) return (int)fr;                         /* open: only learning the layout */
    if (fr * a->ch > PENDMAX) return 0;
    if (fi->channels == a->ch) memcpy(a->pend, s, (size_t)fr * a->ch * 2);
    else for (uint32_t i = 0; i < fr; i++)              /* the layout changed mid-stream: keep ours */
        for (unsigned c = 0; c < a->ch; c++)
            a->pend[i * a->ch + c] = c < fi->channels ? s[i * fi->channels + c] : fi->channels == 1 ? s[i] : 0;
    a->pn = fr;
    return (int)fr;
}

static uint8_t cp_of(unsigned char p)
{
    switch (p) {
    case FRONT_CHANNEL_CENTER: return CP_FC; case FRONT_CHANNEL_LEFT: return CP_FL; case FRONT_CHANNEL_RIGHT: return CP_FR;
    case SIDE_CHANNEL_LEFT: return CP_SL; case SIDE_CHANNEL_RIGHT: return CP_SR; case BACK_CHANNEL_LEFT: return CP_BL;
    case BACK_CHANNEL_RIGHT: return CP_BR; case BACK_CHANNEL_CENTER: return CP_BC; case LFE_CHANNEL: return CP_LFE;
    default: return CP_NONE;
    }
}

int aac_seek(aac_t *a, uint64_t f)
{
    if (a->len && f >= a->len) return -1;
    uint64_t t = f + a->skip, s = t / a->fl, s0 = s ? s - 1 : 0;
    if (s0 >= a->nfr) return -1;
    if (dec_start(a)) return -1;
    a->next = (uint32_t)s0; a->drop = t - s0 * a->fl; a->done = f; a->pn = a->pi = 0;
    return 0;
}

aac_t *aac_open(FILE *f, char *err, unsigned errsz)
{
    char e2[8]; if (!err || !errsz) { err = e2; errsz = sizeof e2; }
    err[0] = 0;
    aac_t *a = calloc(1, sizeof *a);
    if (!a) { snprintf(err, errsz, "out of memory"); return NULL; }
    a->f = f;
    uint8_t m[12] = { 0 };
    fseek(f, 0, SEEK_SET); size_t got = fread(m, 1, sizeof m, f);
    a->mp4 = got >= 8 && (!memcmp(m + 4, "ftyp", 4) || !memcmp(m + 4, "moov", 4) || !memcmp(m + 4, "mdat", 4) ||
                          !memcmp(m + 4, "free", 4) || !memcmp(m + 4, "skip", 4) || !memcmp(m + 4, "wide", 4));
    uint64_t prime_ts = 0, seg = 0; uint32_t mdhd_ts = 0, mvhd_ts = 0, smpb[3] = { 0, 0, 0 };
    if (a->mp4 ? mp4_open(a, &prime_ts, &mdhd_ts, &seg, &mvhd_ts, smpb, err, errsz) : adts_scan(a)) {
        if (!err[0]) snprintf(err, errsz, "no ADTS frames");
        aac_close(a); return NULL;
    }
    /* learn the real output layout from the first frames (SBR / PS are only known after decoding) */
    NeAACDecFrameInfo fi; memset(&fi, 0, sizeof fi);
    if (dec_start(a)) { snprintf(err, errsz, "decoder init failed"); aac_close(a); return NULL; }
    int fr = 0;
    for (int i = 0; i < 8 && fr <= 0; i++) fr = dec_frame(a, &fi);
    if (fr <= 0 || fi.channels < 1 || fi.channels > CHMAP_MAXCH || !fi.samplerate) {
        snprintf(err, errsz, fi.channels > CHMAP_MAXCH ? "more than 8 channels" : "undecodable (%s)",
                 NeAACDecGetErrorMessage(fi.error));
        aac_close(a); return NULL;
    }
    a->ch = fi.channels; a->rate = (unsigned)fi.samplerate; a->fl = (unsigned)fr;
    memset(a->pos, CP_NONE, sizeof a->pos);
    unsigned seen = 0; int ok = 1;
    for (unsigned c = 0; c < a->ch; c++) {
        uint8_t p = cp_of(fi.channel_position[c]);
        if (p == CP_NONE || (seen & 1u << p)) ok = 0; else seen |= 1u << p;
        a->pos[c] = p;
    }
    if (!ok && a->ch > 2) {   /* FAAD2 leaves the positions blank for a PCE inside ADTS (ffmpeg 7.1): AAC element order */
        static const uint8_t ord[9][8] = {
            { 0 }, { CP_FC }, { CP_FL, CP_FR }, { CP_FC, CP_FL, CP_FR }, { CP_FC, CP_FL, CP_FR, CP_BC },
            { CP_FC, CP_FL, CP_FR, CP_BL, CP_BR }, { CP_FC, CP_FL, CP_FR, CP_BL, CP_BR, CP_LFE },
            { CP_FC, CP_FL, CP_FR, CP_SL, CP_SR, CP_BC, CP_LFE },
            { CP_FC, CP_FL, CP_FR, CP_SL, CP_SR, CP_BL, CP_BR, CP_LFE } };
        memset(a->pos, CP_NONE, sizeof a->pos); memcpy(a->pos, ord[a->ch], a->ch);
    }
    /* priming / length at the output rate; FAAD2 already dropped one frame (fl) of the priming */
    uint64_t prime = 0; int known = 0;
    if (!mdhd_ts) mdhd_ts = a->rate;
    if (a->mp4 && prime_ts) { prime = (prime_ts * a->rate + mdhd_ts / 2) / mdhd_ts; known = 1; }
    else if (a->mp4 && smpb[0]) { prime = ((uint64_t)smpb[0] * a->rate + mdhd_ts / 2) / mdhd_ts; known = 1; }  /* iTunSMPB counts in mdhd units (core rate with SBR) */
    /* SBR (HE-AAC / HE-AACv2) adds the QMF filterbank delay, which the priming values leave out: 961
     * output samples with FAAD2 (measured at 32/44.1/48 kHz, the same as ffmpeg's decoder) */
    if (known && (fi.sbr == 1 || fi.sbr == 2)) prime += 961;
    a->skip = prime > a->fl ? prime - a->fl : 0;
    if (a->mp4 && seg && mvhd_ts && prime_ts) a->len = (seg * a->rate + mvhd_ts / 2) / mvhd_ts;
    else if (a->mp4 && smpb[2]) a->len = ((uint64_t)smpb[2] * a->rate + mdhd_ts / 2) / mdhd_ts;
    if (aac_seek(a, 0)) { snprintf(err, errsz, "decoder restart failed"); aac_close(a); return NULL; }
    return a;
}

uint32_t aac_read(aac_t *a, int16_t *out, uint32_t max)
{
    uint32_t got = 0;
    while (got < max) {
        if (a->len && a->done >= a->len) break;
        if (a->pi >= a->pn) {
            NeAACDecFrameInfo fi;
            if (dec_frame(a, &fi) < 0) break;
            continue;
        }
        uint32_t k = a->pn - a->pi;
        if (a->drop) { uint32_t d = a->drop < k ? (uint32_t)a->drop : k; a->pi += d; a->drop -= d; continue; }
        if (k > max - got) k = max - got;
        if (a->len && k > a->len - a->done) k = (uint32_t)(a->len - a->done);
        memcpy(out + (size_t)got * a->ch, a->pend + (size_t)a->pi * a->ch, (size_t)k * a->ch * 2);
        a->pi += k; got += k; a->done += k;
    }
    return got;
}

void aac_close(aac_t *a)
{
    if (!a) return;
    if (a->h) NeAACDecClose(a->h);
    free(a->off); free(a->sz); free(a);
}
#endif
