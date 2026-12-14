/* cocomus.cpp - Tandy Color Computer music players for AV_Banger (see cocomus.h).
 * Original code, GPL-2.0-or-later. Written from published format notes (Bill Pierce's
 * "Coco Music File Formats" pages, Lester Hands' notes) and the Orchestra-90 CC manual
 * (Tandy 26-3143); Bells & Whistles II from the June 1987 RAINBOW article and a study of its
 * listing. No ROM image or player binary is used or shipped. */
#include "cocomus.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>

namespace coco {

/* =====================================================================  Musica
 * File: DECB machine-language image loaded at $4000.
 *   0      00 lenH lenL loadH loadL        5-byte DECB header
 *   5      4 x 256-byte wave tables         sample values 0..63 (4 voices sum into the 6-bit DAC)
 *   1029   tempo t1 t2 t3 t4                default tempo, voice tables ($40 + table 0-3)
 *   1034   9-byte blocks: len stepV1 stepV2 stepV3 stepV4 (16-bit, big endian)
 *            len 01-7F note (whole = 7F, half = 40, quarter = 20 ...)
 *            FE  t1 t2 t3 t4 tempo 0 0 0    tone tables / tempo
 *            FF bar, FD repeat bar, FC/FB section marks (not acted on, as in PLAY.BIN)
 *          00 = end (Musica II: 00 39 83, then 4 x 13 bytes of harmonic text, 2 x 32-byte
 *          title lines, a NUL, then the 5-byte DECB trailer)
 * Player: a model of Lester Hands' PLAY.BIN (the stand-alone player on the Musica song disks):
 *   per DAC sample: A = w1[ph1>>8] + w2[ph2>>8] + w3[ph3>>8] + w4[ph4>>8]; STA $FF20 (top 6 bits)
 *                   ph += step (16-bit), tempo counter -= 1; at 0: length -= 1, reload tempo
 *   The loop is 145 E-clock cycles (36 for the four indirect loads/adds, 5 STA, 67 for the four
 *   16-bit phase updates, 9 DEC/BNE, 28 padding+branch), 0.894886 MHz / 145 = 6171.6 Hz. This
 *   agrees with the note table in Lester Hands' notes (C4 = $0AD9 -> 261.6 Hz, A3 = $091F ->
 *   219.9 Hz, C6 = $2B67 -> 1046.4 Hz): f = step * 6171.6 / 65536.
 *   A note lasts len * tempo DAC samples (tempo 0 = 256). */
static bool musica_parse(const uint8_t *d, size_t n, size_t *endblk, size_t *nblocks)
{
    if (n < 5 + 1024 + 5 + 1 || d[0] != 0x00) return false;
    size_t len = (size_t)d[1] << 8 | d[2];
    if (len < 1024 + 6 || len > n - 5) return false;
    const uint8_t *m = d + 5; size_t sz = len;
    if (m[1024] == 0) return false;                     /* tempo byte; 0 would be legal but never used */
    for (int i = 1; i <= 4; i++) if (m[1024 + i] < 0x40 || m[1024 + i] > 0x43) return false;
    /* Musica II: the end block 00 39 83 sits 125 bytes before the end of the file (52 bytes of
     * harmonic text, 64 title bytes, a NUL and the DECB trailer follow). Some editors leave the last bar line short there, so
     * the blocks are cut at that point instead of requiring 9-byte alignment */
    size_t m2end = SIZE_MAX;
    if (5 + len + 5 == n && len >= 1029 + 120 && m[len - 120] == 0x00 && m[len - 119] == 0x39 && m[len - 118] == 0x83)
        m2end = len - 120;
    size_t p = 1029, cnt = 0, notes = 0;
    for (;;) {
        if (p >= m2end) { p = m2end; break; }
        if (p >= sz) return false;                      /* no end block: truncated */
        uint8_t b = m[p];
        if (b == 0) break;
        if (p + 9 > sz || p + 9 > m2end) { if (p + 9 > m2end && b >= 0xFB && b != 0xFE) { p = m2end; break; } return false; }
        if (b >= 0x80 && b < 0xFB) return false;
        if (b == 0xFE) for (int i = 1; i <= 4; i++) if (m[p + i] < 0x40 || m[p + i] > 0x43) return false;
        if (b < 0x80) notes++;
        p += 9; cnt++;
    }
    if (!notes) return false;
    if (endblk) *endblk = 5 + p;
    if (nblocks) *nblocks = cnt;
    return true;
}
bool musica_check(const uint8_t *d, size_t n) { return musica_parse(d, n, nullptr, nullptr); }

static std::string clean_line(const uint8_t *p, size_t n)
{
    std::string o;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = p[i] & 0x7f;
        if (c >= 0x20 && c < 0x7f) { if (c == ' ' && (o.empty() || o.back() == ' ')) continue; o += (char)c; }
    }
    auto deco = [](char c) { return c == ' ' || c == '*' || c == '=' || c == '-' || c == '_' || c == '~'; };
    while (!o.empty() && deco(o.back())) o.pop_back();           /* "****TITLE****" banners */
    size_t a = 0; while (a < o.size() && deco(o[a])) a++;
    return o.substr(a);
}

static std::string musica_title_of(const uint8_t *d, size_t n, size_t eb)
{
    /* Musica II: end block 00 39 83, harmonic text, then two 32-byte title lines at eb + 55 */
    if (eb + 3 > n || d[eb + 1] != 0x39 || d[eb + 2] != 0x83 || eb + 55 + 64 > n) return "";
    std::string a = clean_line(d + eb + 55, 32), b = clean_line(d + eb + 87, 32);
    for (auto *s : { &a, &b }) {                        /* reject binary junk */
        int al = 0; for (char c : *s) al += isalpha((unsigned char)c) ? 1 : 0;
        if (al < 2) s->clear();
    }
    if (!a.empty() && !b.empty()) return a + " - " + b;
    return a.empty() ? b : a;
}

bool musica_title(const std::vector<uint8_t> &f, std::string &t)
{
    size_t eb;
    if (!musica_parse(f.data(), f.size(), &eb, nullptr)) return false;
    t = musica_title_of(f.data(), f.size(), eb);
    return true;
}

bool Musica::load(const std::vector<uint8_t> &f, std::string &err)
{
    size_t eb, nb;
    if (!musica_parse(f.data(), f.size(), &eb, &nb)) { err = "not a Musica file (bad header or blocks)"; return false; }
    const uint8_t *m = f.data() + 5;
    for (int t = 0; t < 4; t++) for (int i = 0; i < 256; i++) wave_[t][i] = m[t * 256 + i] & 0x3f;
    tempo0_ = m[1024];
    for (int i = 0; i < 4; i++) tab0_[i] = (uint8_t)(m[1025 + i] - 0x40);
    blk_.clear(); blk_.reserve(nb);
    for (size_t p = 1029; p + 9 <= eb - 5 && m[p]; p += 9) {
        Blk b{}; b.len = m[p];
        if (b.len < 0x80) for (int i = 0; i < 4; i++) b.step[i] = (uint16_t)(m[p + 1 + 2 * i] << 8 | m[p + 2 + 2 * i]);
        else if (b.len == 0xFE) { for (int i = 0; i < 4; i++) b.tab[i] = (uint8_t)(m[p + 1 + i] - 0x40); b.tempo = m[p + 5]; }
        else continue;                                  /* bars, repeat and section marks */
        blk_.push_back(b);
    }
    title = musica_title_of(f.data(), f.size(), eb);
    restart();
    return true;
}

void Musica::restart()
{
    pc_ = 0; tempo_ = tempo0_; memcpy(tab_, tab0_, 4); memset(ph_, 0, sizeof ph_); memset(st_, 0, sizeof st_);
    done_ = !next_note(); frac_ = 0; tail_ = 0;
    int s = done_ ? 126 : native_sample();
    prev_ = cur_ = s < 0 ? 126 : s; dc_ = cur_;
}

bool Musica::next_note()
{
    while (pc_ < blk_.size()) {
        const Blk &b = blk_[pc_++];
        if (b.len == 0xFE) { memcpy(tab_, b.tab, 4); tempo_ = b.tempo; continue; }
        lenc_ = b.len; tc_ = tempo_; memcpy(st_, b.step, sizeof st_);
        return true;
    }
    return false;
}

int Musica::native_sample()
{
    if (done_) return -1;
    unsigned a = 0;
    for (int i = 0; i < 4; i++) a += wave_[tab_[i]][ph_[i] >> 8];
    for (int i = 0; i < 4; i++) ph_[i] = (uint16_t)(ph_[i] + st_[i]);
    if (--tc_ == 0) {
        if (--lenc_ == 0) { if (!next_note()) done_ = true; }
        else tc_ = tempo_;
    }
    return (int)(a & 0xFC);                             /* the DAC sees bits 7-2 of $FF20 */
}

double Musica::length_seconds() const
{
    double samples = 0; unsigned tempo = tempo0_;
    for (const Blk &b : blk_) {
        if (b.len == 0xFE) { tempo = b.tempo; continue; }
        samples += (double)b.len * (tempo ? tempo : 256);
    }
    return samples / native_rate();
}

int Musica::render(int16_t *o, int n, bool loop, bool *wrapped)
{
    const double step = native_rate() / rate_, k = 4.0 / rate_;   /* DC blocker ~0.6 Hz */
    const int tailn = (int)(rate_ / 50);                            /* 20 ms fade at the end */
    for (int i = 0; i < n; i++) {
        frac_ += step;
        while (frac_ >= 1.0) {
            frac_ -= 1.0; prev_ = cur_;
            int s = native_sample();
            if (s < 0) {
                if (loop) { restart(); if (wrapped) *wrapped = true; s = (int)cur_; prev_ = cur_; }
                else { s = (int)cur_; if (!tail_) tail_ = 1; }
            }
            cur_ = s;
        }
        double x = prev_ + (cur_ - prev_) * frac_;
        dc_ += (x - dc_) * k;
        double y = (x - dc_) * 128.0;                 /* 4 voices at full swing peak near -6 dBFS */
        if (tail_) {
            if (tail_ > tailn) return i;
            y *= 1.0 - (double)tail_++ / tailn;
        }
        int v = (int)lrint(y); v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        o[2 * i] = o[2 * i + 1] = (int16_t)v;
    }
    return n;
}

/* ================================================================ Orchestra-90
 * Files: CoCo copies are the editor buffer: the first character of every line has bit 7 set,
 * no CR/LF, no extension; Model I/III/4 copies are ".ORC" with CR LF; CompuServe ".ASC" copies
 * use CR. Language (Orchestra-90 CC manual, Tandy 26-3143, ch. 4-7):
 *   M...<space>  measure (any letters/digits after M; each measure starts in V1; the note length
 *                and clef carry over, which is what makes the voices of the ROM demo line up)
 *   Pnn / P / Rnn  part definition / unnumbered part / repeat part nn with the current
 *                tempo and registers (the compiler's Part List / Note List model)
 *   V1-V5  voice      Y A-E  voice register     U[+|-]h  voice transposition in staff steps
 *                (default sign -)   K n#/n&  key signature   < h / > h  transpose half steps
 *   N W|H|Q|I|S|T|X [.:]  beat note   =hh  tempo (beat length in hex units, default NQ=C0)
 *   Z0-Z9  stereo map  O0/O1/O2  accidental scope  J r S|R hhhhhhhh h  register definition
 *   W H Q I S T X  note length (sticky), '.' dotted (repeatable), ':' triplet
 *   * treble  @ bass  _ (left arrow) percussion clef;  +n / -n  one note in treble/bass
 *   notes 0 = middle C, 1-9 A-G = staff steps up, -1..-F down, $ = rest
 *   # & % accidentals (rest of the measure; all voices unless O1); ' " ; , articulations
 *   ( ... )h  play the enclosed text h more times;  / comment to end of line */
namespace {
const int MAJ[7] = { 0, 2, 4, 5, 7, 9, 11 };
const int SHARP_ORDER[7] = { 3, 0, 4, 1, 5, 2, 6 };       /* F C G D A E B (C=0 ... B=6) */
const int FLAT_ORDER[7] = { 6, 2, 5, 1, 4, 0, 3 };        /* B E A D G C F */
const int ZMAP[10][5] = {                                  /* channel (0 = A/left, 1 = B/right) of V1-V5 */
    { 0, 0, 1, 1, 1 }, { 0, 1, 0, 1, 1 }, { 1, 0, 0, 1, 1 }, { 0, 1, 1, 0, 1 }, { 1, 0, 1, 0, 1 },
    { 1, 1, 0, 0, 1 }, { 0, 1, 1, 1, 0 }, { 1, 0, 1, 1, 0 }, { 1, 1, 0, 1, 0 }, { 1, 1, 1, 0, 0 } };
int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
int notev(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'G' ? c - 'A' + 10 : -1; }
int fdiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

/* decode to lines (uppercase, printable) and count junk */
void decode_text(const uint8_t *d, size_t n, std::vector<std::string> &lines, size_t &junk, size_t &chars, bool &packed)
{
    size_t hb = 0; for (size_t i = 0; i < n; i++) hb += (d[i] & 0x80) && d[i] != 0xFF;
    packed = hb > 0;
    lines.assign(1, ""); junk = chars = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = d[i];
        if (b == 0x1A) break;                           /* CP/M / DOS end of file */
        if (packed && b == 0xFF) break;                 /* sector fill after the CoCo buffer */
        if (b == 0x0D || b == 0x0A) { if (b == 0x0A && i && d[i - 1] == 0x0D) continue; lines.emplace_back(); continue; }
        if (b & 0x80) { lines.emplace_back(); b &= 0x7f; if (!b) continue; }
        if (b == 0) continue;
        if (b == 0x09) b = ' ';
        if (b < 0x20 || b == 0x7f) { junk++; continue; }
        chars++;
        lines.back() += (char)toupper(b);
    }
}

struct RawNote { int pos; bool rest, hasacc, perc; int alter; double frac; int art; };
struct MNote { int voice; double start, dur, sound; int semis; bool rest; };
struct Measure { double len; std::vector<MNote> notes; };
struct Params { int tempo = 0xC0; double beat = 0.25; int y[5] = { 3, 3, 3, 3, 3 }; int z = 0; };
struct PartEnt { Params p; int elem; };

struct Compiler {
    OrchStats st;
    std::vector<std::vector<Measure>> elems;
    std::vector<PartEnt> plist;
    std::map<int, int> partmap;
    Params pb; int pb_elem = 0;                          /* part buffer */
    int cur_elem = 0;
    bool regdef[5] = {}; bool regnoise[5] = {}; uint8_t regw[5][8] = {}; uint8_t regvol[5] = {};
    /* measure state */
    std::vector<RawNote> mb[5]; bool mused = false;
    int voice = 0, clef = 0;                             /* 0 treble 1 bass 2 percussion */
    double dur = 0.25; int key = 0, trans = 0, uoff[5] = {};
    int omode = 0; bool o2 = false;
    std::map<int, int> acc_all, acc_v[5];
    bool v5 = false;

    Compiler() { elems.emplace_back(); }
    void reset_measure_state() {
        voice = 0;                                      /* note length and clef stay sticky (corpus check) */
        if (!o2) { acc_all.clear(); for (auto &a : acc_v) a.clear(); }
        o2 = false;
    }
    int keyalter(int letter) const {
        for (int i = 0; i < (key > 0 ? key : -key) && i < 7; i++)
            if ((key > 0 ? SHARP_ORDER[i] : FLAT_ORDER[i]) == letter) return key > 0 ? 1 : -1;
        return 0;
    }
    void flush_measure() {
        if (!mused) { reset_measure_state(); return; }
        Measure m; m.len = 0; double mlen0 = -1; bool mbad = false;
        for (int v = 0; v < 5; v++) {
            double t = 0;
            for (const RawNote &r : mb[v]) {
                MNote n; n.voice = v; n.start = t; n.dur = r.frac; n.rest = r.rest; n.semis = 0;
                /* articulation: ' 1/3 of a 128th, " 2/3 of a 128th, ; a quarter, , a half of the
                 * note becomes rest. Percussion clef reverses it: the note sounds only that long */
                double gap = r.art == 1 ? 1.0 / 384 : r.art == 2 ? 1.0 / 192 : r.art == 3 ? r.frac / 4 : r.art == 4 ? r.frac / 2 : 0;
                if (r.perc) n.sound = std::min(r.frac, std::max(gap, 1.0 / 128));
                else n.sound = gap < r.frac ? r.frac - gap : r.frac * 0.5;
                if (!r.rest) {
                    int D = r.pos + uoff[v];
                    int letter = ((D % 7) + 7) % 7;
                    int alter = r.hasacc ? r.alter : keyalter(letter);
                    n.semis = 60 + 12 * fdiv(D, 7) + MAJ[letter] + alter + trans;
                    st.notes++;
                }
                m.notes.push_back(n);
                t += r.frac;
            }
            m.len = std::max(m.len, t);
            if (t > 0) { if (mlen0 < 0) mlen0 = t; else if (fabs(t - mlen0) > 1e-9) mbad = true; }
            mb[v].clear();
        }
        st.mismatch += mbad;
        elems[cur_elem].push_back(m); st.measures++;
        mused = false;
        reset_measure_state();
    }
    void flush_part() {
        plist.push_back({ pb, pb_elem });
    }
    void note(int pos, bool rest, bool hasacc, int alter, int art) {
        RawNote r; r.pos = pos; r.rest = rest; r.perc = clef == 2; r.frac = dur; r.art = art;
        r.hasacc = hasacc; r.alter = alter;
        if (!rest) {
            std::map<int, int> &tab = omode == 1 ? acc_v[voice] : acc_all;
            if (hasacc) tab[pos] = alter;
            else { auto it = tab.find(pos); if (it != tab.end()) { r.hasacc = true; r.alter = it->second; } }
        }
        mb[voice].push_back(r); mused = true;
        if (voice == 4) v5 = true;
    }
    static double durfrac(int c) {
        switch (c) { case 'W': return 1; case 'H': return .5; case 'Q': return .25; case 'I': return .125;
        case 'S': return 1.0 / 16; case 'T': return 1.0 / 32; case 'X': return 1.0 / 64; }
        return 0;
    }
    /* parse W..X with '.'/':' modifiers at s[i]; returns length or 0 */
    static double durtok(const std::string &s, size_t &i) {
        double f = durfrac(s[i]); if (!f) return 0;
        i++; double add = f / 2;
        while (i < s.size() && (s[i] == '.' || s[i] == ':')) {
            if (s[i] == '.') { f += add; add /= 2; } else f = f * 2 / 3;
            i++;
        }
        return f;
    }
    void run(const std::string &s) {
        size_t i = 0, n = s.size();
        auto err = [&]() { st.errors++; };
        while (i < n) {
            int c = (unsigned char)s[i];
            if (c == ' ') { i++; continue; }
            st.tokens++;
            if (c == 'M') { i++; while (i < n && isalnum((unsigned char)s[i])) i++; flush_measure(); continue; }
            if (c == 'P' || c == 'R') {
                i++; int num = -1;
                if (i + 1 < n && isdigit((unsigned char)s[i]) && isdigit((unsigned char)s[i + 1])) { num = (s[i] - '0') * 10 + s[i + 1] - '0'; i += 2; }
                else if (i < n && isdigit((unsigned char)s[i])) { num = s[i] - '0'; i++; }
                flush_measure(); flush_part();
                if (c == 'P') {
                    elems.emplace_back(); cur_elem = pb_elem = (int)elems.size() - 1; st.parts++;
                    if (num > 0) partmap[num] = cur_elem;
                } else {
                    auto it = num >= 0 ? partmap.find(num) : partmap.end();
                    if (it == partmap.end()) { err(); pb_elem = 0; } else pb_elem = it->second;
                    elems.emplace_back(); cur_elem = (int)elems.size() - 1;   /* unclaimed notes */
                }
                continue;
            }
            if (c == 'V') { i++; if (i < n && s[i] >= '1' && s[i] <= '5') { voice = s[i] - '1'; i++; } else err(); continue; }
            if (c == 'Y') { i++; if (i < n && s[i] >= 'A' && s[i] <= 'E') { pb.y[voice] = s[i] - 'A'; i++; } else err(); continue; }
            if (c == 'U') {
                i++; int sg = -1;
                if (i < n && (s[i] == '+' || s[i] == '-')) { sg = s[i] == '+' ? 1 : -1; i++; }
                int v = i < n ? hexv(s[i]) : -1; if (v < 0) { err(); continue; }
                i++; uoff[voice] = sg * v; continue;
            }
            if (c == 'K') {
                i++; int v = i < n && s[i] >= '0' && s[i] <= '7' ? s[i] - '0' : -1; if (v < 0) { err(); continue; }
                i++; int sg = 1; if (i < n && (s[i] == '#' || s[i] == '&')) { sg = s[i] == '&' ? -1 : 1; i++; }
                key = sg * v; acc_all.clear(); for (auto &a : acc_v) a.clear(); continue;
            }
            if (c == 'N') {
                i++; double f = i < n ? durtok(s, i) : 0; if (f > 0) pb.beat = f; else err(); continue;
            }
            if (c == '=') {
                i++; int v = 0, k = 0;
                while (i < n && k < 2 && hexv(s[i]) >= 0) { v = v * 16 + hexv(s[i]); i++; k++; }
                if (k && v) pb.tempo = v; else err(); continue;
            }
            if (c == '<' || c == '>') {
                i++; int v = i < n ? hexv(s[i]) : -1; if (v < 0) { err(); continue; }
                i++; trans = c == '<' ? -v : v; continue;
            }
            if (c == 'Z') { i++; if (i < n && isdigit((unsigned char)s[i])) { pb.z = s[i] - '0'; i++; } else err(); continue; }
            if (c == 'O') {
                i++; int v = i < n && s[i] >= '0' && s[i] <= '2' ? s[i] - '0' : -1; if (v < 0) { err(); continue; }
                i++; if (v == 0) { omode = 0; o2 = false; } else if (v == 1) omode = 1; else o2 = true; continue;
            }
            if (c == 'J') {
                i++;
                if (i + 11 > n || s[i] < 'A' || s[i] > 'E' || (s[i + 1] != 'S' && s[i + 1] != 'R')) { err(); continue; }
                int r = s[i] - 'A'; bool ok = true; uint8_t w[9];
                for (int k = 0; k < 9; k++) { int v = hexv(s[i + 2 + k]); if (v < 0) ok = false; w[k] = (uint8_t)(v < 0 ? 0 : v); }
                if (!ok) { err(); i += 2; continue; }
                regdef[r] = true; regnoise[r] = s[i + 1] == 'R'; memcpy(regw[r], w, 8); regvol[r] = w[8];
                i += 11; continue;
            }
            if (c == '*') { clef = 0; i++; continue; }
            if (c == '@') { clef = 1; i++; continue; }
            if (c == '_') { clef = 2; i++; continue; }
            if (durfrac(c)) { dur = durtok(s, i); continue; }
            if (c == '+' || c == '-' || c == '$' || notev(c) >= 0) {
                int sign = 0; if (c == '+' || c == '-') { sign = c == '+' ? 1 : -1; i++; }
                if (i >= n) { err(); break; }
                bool rest = s[i] == '$'; int v = rest ? 0 : notev(s[i]);
                if (v < 0) { err(); continue; }
                i++;
                bool hasacc = false; int alter = 0;
                while (i < n && (s[i] == '#' || s[i] == '&' || s[i] == '%')) { hasacc = true; alter += s[i] == '#' ? 1 : s[i] == '&' ? -1 : 0; i++; }
                int art = 0;
                while (i < n && (s[i] == '\'' || s[i] == '"' || s[i] == ';' || s[i] == ',')) {
                    int a = s[i] == '\'' ? 1 : s[i] == '"' ? 2 : s[i] == ';' ? 3 : 4; if (!art) art = a; i++;
                }
                if (!sign) sign = clef == 1 ? -1 : 1;
                note(sign * v, rest, hasacc, alter, art);
                continue;
            }
            err(); i++;
        }
        flush_measure(); flush_part();
    }
};

/* text of the file with comments removed and ( )h reiterations expanded */
std::string expand(const std::string &s, size_t &i, int depth, int &errors)
{
    std::string o;
    while (i < s.size()) {
        char c = s[i];
        if (c == '(') {
            i++;
            if (depth > 4) { errors++; continue; }
            std::string in = expand(s, i, depth + 1, errors);
            int k = 0;
            if (i < s.size() && s[i] == ')') { i++; if (i < s.size() && hexv(s[i]) >= 0) k = hexv(s[i++]); }
            else errors++;
            for (int r = 0; r <= k; r++) o += in;
            continue;
        }
        if (c == ')') { if (depth) return o; errors++; i++; continue; }
        o += c; i++;
    }
    return o;
}

std::string title_of(const std::vector<std::string> &comments)
{
    for (const std::string &c : comments) {
        std::string t;
        for (char ch : c) {
            if (ch == '*' || ch == '=' || ch == '"' || ch == '~' || ch == '#' || ch == '_') ch = ' ';
            if (ch == ' ' && (t.empty() || t.back() == ' ')) continue;
            t += ch;
        }
        while (!t.empty() && (t.back() == ' ' || t.back() == '-' || t.back() == '.')) t.pop_back();
        size_t a = 0; while (a < t.size() && (t[a] == ' ' || t[a] == '-' || t[a] == '.')) a++;
        t = t.substr(a);
        int al = 0; for (char ch : t) al += isalpha((unsigned char)ch) ? 1 : 0;
        if (al >= 2) return t.size() > 40 ? t.substr(0, 40) : t;
    }
    return "";
}

bool orch_compile(const uint8_t *d, size_t n, Compiler &cc, std::string &title, std::string &err)
{
    std::vector<std::string> lines; size_t junk, chars; bool packed;
    decode_text(d, n, lines, junk, chars, packed);
    if (chars < 8 || junk * 20 > chars + junk) { err = "not text"; return false; }
    std::string text; std::vector<std::string> comments;
    for (const std::string &l : lines) {
        size_t c = l.find('/');
        if (c != std::string::npos) comments.push_back(l.substr(c + 1));
        text += l.substr(0, c); text += ' ';
    }
    size_t i = 0; int perr = 0;
    std::string ex = expand(text, i, 0, perr);
    if (ex.size() > 4u * 1024 * 1024) { err = "expands too far"; return false; }
    cc.st.errors += perr;
    cc.run(ex);
    title = title_of(comments);
    if (cc.st.notes == 0) { err = "no notes"; return false; }
    if (cc.st.errors > 8 && cc.st.errors * 8 > cc.st.tokens) { err = "too many syntax errors"; return false; }
    return true;
}
} /* namespace */

bool orch_check(const uint8_t *d, size_t n, bool strict)
{
    if (n < 8) return false;
    size_t k = n < 4096 ? n : 4096, hb = 0, hv = 0, txt = 0, bad = 0;
    for (size_t i = 0; i < k; i++) {
        uint8_t b = d[i];
        if (b == 0xFF) continue;
        if (b & 0x80) { hb++; uint8_t c = b & 0x7f; if (c == 'M' || c == 'V' || c == 'P' || c == 'R' || c == ' ' || c == '/' || c == 0) hv++; continue; }
        if (b >= 0x20 && b < 0x7f) txt++; else if (b != 0x0D && b != 0x0A && b != 0x1A && b != 0x09 && b) bad++;
    }
    if (bad * 20 > k) return false;
    if (hb) { if (hv * 10 < hb * 7) return false; if (strict && hv < 3) return false; }
    else if (strict) return false;                      /* a no-extension file must be the CoCo packed form */
    /* cheap Music Language evidence: a measure or voice marker and note digits */
    std::string s; for (size_t i = 0; i < k; i++) s += (char)toupper(d[i] & 0x7f);
    bool m = s.find("M ") != std::string::npos || s.find("V2") != std::string::npos || s.find("NQ") != std::string::npos ||
             s.find("P0") != std::string::npos || hb > 0;
    return m && txt > 8;
}

bool Orch90::load(const std::vector<uint8_t> &f, std::string &err, bool synth)
{
    Compiler cc;
    if (!orch_compile(f.data(), f.size(), cc, title, err)) return false;
    /* registers: the defaults from the manual's "Compiler Organization" table (p. 68), which
     * agrees with the trumpet example of Figure 8 */
    static const char *defs[5] = { "SEFA50000E", "S48F80000F", "SE0500000A", "SF4080000B", "S4F280000D" };
    for (int r = 0; r < 5; r++) {
        reg_[r].noise = false;
        for (int k = 0; k < 8; k++) reg_[r].w[k] = (uint8_t)hexv(defs[r][1 + k]);
        reg_[r].vol = (uint8_t)hexv(defs[r][9]);
        if (cc.regdef[r]) { reg_[r].noise = cc.regnoise[r]; memcpy(reg_[r].w, cc.regw[r], 8); reg_[r].vol = cc.regvol[r]; }
    }
    nvoices_ = cc.v5 ? 5 : 4;
    notes_.clear();
    double t = 0;
    for (const PartEnt &pe : cc.plist) {
        /* seconds per whole note. The manual gives no absolute time base; UNIT_S is set so that
         * the cartridge's demo (WILLIAM TELL, NQ=66, 52 measures as transcribed on CompuServe,
         * asc/w/wiltel.asc) lasts about 60 s ("The piece lasts approximately one minute", p. 10).
         * That puts the default NQ=C0 at about 108 quarter notes per minute */
        double spw = pe.p.tempo * UNIT_S / pe.p.beat;
        for (const Measure &m : cc.elems[pe.elem]) {
            for (const MNote &mn : m.notes) {
                if (mn.rest || mn.voice >= nvoices_) continue;
                Note n; n.t0 = t + mn.start * spw; n.t1 = n.t0 + mn.sound * spw;
                n.hz = (float)(440.0 * pow(2.0, (mn.semis - 69) / 12.0));
                n.voice = (uint8_t)mn.voice; n.reg = (uint8_t)pe.p.y[mn.voice]; n.chan = (uint8_t)ZMAP[pe.p.z][mn.voice];
                notes_.push_back(n);
            }
            t += m.len * spw;
        }
    }
    std::stable_sort(notes_.begin(), notes_.end(), [](const Note &a, const Note &b) { return a.t0 < b.t0; });
    st_ = cc.st; st_.seconds = t; st_.voices = nvoices_;
    if (t <= 0 || notes_.empty()) { err = "empty song"; return false; }
    if (synth) build_tables();
    set_rate(rate_);
    return true;
}

void Orch90::build_tables()
{
    const int N = 1024;
    for (int r = 0; r < 5; r++) {
        std::vector<float> &tb = tab_[r]; tb.assign(N, 0.0f);
        if (reg_[r].noise) {
            /* R registers: the manual only says "four-digit seed and four-digit randomizing
             * function". Ours: a 16-bit LCG from those digits, one cycle of noise per period */
            unsigned seed = 0, fn = 0;
            for (int k = 0; k < 4; k++) { seed = seed << 4 | reg_[r].w[k]; fn = fn << 4 | reg_[r].w[4 + k]; }
            uint32_t x = seed * 2 + 1, a = fn * 4 + 1;
            for (int i = 0; i < N; i++) { x = (x * a + 13849u) & 0xFFFF; tb[i] = (float)((int)(x >> 8) - 128) / 128.0f; }
        } else {
            for (int i = 0; i < N; i++) {
                double s = 0;
                for (int k = 0; k < 8; k++) s += reg_[r].w[k] * sin(2 * M_PI * (k + 1) * i / N);
                tb[i] = (float)s;
            }
        }
        float pk = 0; for (float v : tb) pk = std::max(pk, std::fabs(v));
        if (pk > 0) for (float &v : tb) v /= pk;
    }
}

void Orch90::set_rate(uint32_t r)
{
    rate_ = r ? r : 44100;
    rampk_ = 1.0f / (0.003f * rate_);                    /* 3 ms note on/off ramps */
    end_ = (uint64_t)llround(st_.seconds * rate_);
    restart();
}

void Orch90::restart()
{
    pos_ = 0; next_ = 0; tail_ = 0;
    for (V &v : v_) v = V();
}

int Orch90::render(int16_t *o, int n, bool loop, bool *wrapped)
{
    if (tab_[0].empty()) build_tables();
    const float g = 0.27f * 32767.0f;
    const uint64_t tailn = rate_ / 50;
    for (int i = 0; i < n; i++) {
        if (pos_ >= end_ + tailn) {
            if (!loop) return i;
            restart(); if (wrapped) *wrapped = true;
        }
        while (next_ < notes_.size() && (uint64_t)llround(notes_[next_].t0 * rate_) <= pos_) {
            const Note &nt = notes_[next_]; V &v = v_[nt.voice];
            bool legato = v.note >= 0 && v.off + 1 >= pos_ && v.tgt > 0;
            v.note = (int)next_; v.step = (uint32_t)((double)nt.hz / rate_ * 4294967296.0);
            v.reg = nt.reg; v.chan = nt.chan; v.off = (uint64_t)llround(nt.t1 * rate_);
            v.tgt = reg_[nt.reg].vol / 15.0f;
            if (!legato) v.amp = 0;
            next_++;
        }
        float l = 0, r = 0;
        for (int k = 0; k < nvoices_; k++) {
            V &v = v_[k];
            if (v.note < 0) continue;
            if (pos_ >= v.off) v.tgt = 0;
            if (v.amp < v.tgt) v.amp = std::min(v.tgt, v.amp + rampk_);
            else if (v.amp > v.tgt) v.amp = std::max(v.tgt, v.amp - rampk_);
            if (v.amp <= 0 && v.tgt <= 0) { v.note = -1; continue; }
            float s = tab_[v.reg][v.ph >> 22] * v.amp; v.ph += v.step;
            if (v.chan) r += s; else l += s;
        }
        int a = (int)lrintf(l * g), b = (int)lrintf(r * g);
        o[2 * i] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
        o[2 * i + 1] = (int16_t)(b > 32767 ? 32767 : b < -32768 ? -32768 : b);
        pos_++;
    }
    return n;
}

/* ======================================================== Bells & Whistles II
 * Matthew A. Thompson, "Steppin' Out With Bells and Whistles 2", THE RAINBOW, June 1987
 * (Rainbow On Disk/Tape files BW2, BW2COCO3, AXEL F, ENTRTANR). Written from the article and
 * from a disassembly of the BASIC listing's DATA lines (the $7900-$7FFF driver); none of that
 * code or data is used here. Full notes: docs/BWII_FORMAT.md.
 * Memory: $2E00 pitch table (128 big-endian words), $2F00 equalizer (256 bytes), $3000 8 x 256
 * waveforms, $3800 8 x 256 envelopes, $4000 music: 5-byte blocks (control, voice 1-4):
 *   01-FC  note: control = length in tempo ticks; voice byte = pitch code (even 2-254 = table
 *          word at $2E00 + code; odd = the same pitch "linked": the envelope is not restarted;
 *          0 = rest: pitch 0 and the envelope frozen, the old volume stays)
 *   FD f   flag f: 1 label, 2 sync (bits 0-3 of byte 2 reset those voices' phase to $8000),
 *          4 start repeat, 8 end repeat (once), 16 breakpoint (waits for a key: not modelled),
 *          32 tempo (bytes 2-3, samples per tick), 64 music jump (bytes 2-3 = address), 128 NOP
 *   FE v1 v2 v3 v4  voice volumes          FF e1..e4  bits 0-2 waveform, 3-5 envelope
 *   00     end
 * Per DAC sample (lwasm cycle listing of the loop, byte-identical to the DATA lines):
 *   for each voice: ph += step (16-bit); w = wave[(ph >> 8) ^ $80]; e = env[epos ^ $80]
 *                   A += ((w * e) >> 8) * vol >> 8         (8-bit wrap); STA $FF20
 *   every `tempo` samples (one tick) epos += 1 for each sounding voice, and the note's tick
 *   count -= 1. 239 cycles for the voices + 56 for the counters/padding = 295 cycles; the
 *   sample that ends a tick takes 290. vol = EQ[step >> 8] * voice volume >> 8, set when a note
 *   starts. Fast Play (POKE 65497) runs at 1.789773 MHz: 6067.0 samples/s; the article's 288
 *   cycles (6214 Hz) is what the pitch table was computed for, so real pitches are
 *   1200 * log2(288 / 295) = -41.6 cents from the article's Figure 2. */
namespace {
const uint16_t BW_M = 0x4000, BW_S = 0x2E00, BW_END = 0x7900;
/* driver cycles outside the sample loop (6809 datasheet counts of the parse code paths) */
int bw_voice_cycles(uint8_t n) { return n == 0 ? 35 : n == 1 ? 42 : (n & 1) ? 96 : 104; }
int bw_ctl_cycles(const uint8_t *b, bool rflag)
{
    const int hdr = 31;                                  /* TST $7FFF ... LBCC to the control path */
    if (b[0] == 0xFE) return hdr + 53;
    if (b[0] == 0xFF) return hdr + 200;
    int f = b[1], k = 0;
    while (k < 7 && !(f >> k & 1)) k++;
    int c = hdr + 16 + 7 * k + (k < 7 ? 1 : 0);
    switch (k) {
    case 0: return c + 9;
    case 1: { int s = 0; for (int i = 0; i < 4; i++) s += b[2] >> i & 1; return c + 50 + 6 * s; }
    case 2: return c + 23;
    case 3: return c + (rflag ? 28 : 19);
    case 4: return c + 30;
    case 5: return c + 20;
    case 6: return c + 15;
    default: return c + 9;
    }
}
}

int bwii_check(const uint8_t *d, size_t n, bool strict, std::string *err)
{
    auto fail = [&](const char *e) { if (err) *err = e; return BWII_NONE; };
    if (n < 10 || d[0] != 0x00) return fail("not a DECB binary");
    size_t len = (size_t)d[1] << 8 | d[2]; unsigned load = (unsigned)d[3] << 8 | d[4];
    if (load != BW_S && load != BW_M) return fail("load address is not $2E00 or $4000");
    if (5 + len + 5 > n) return fail("truncated");
    const uint8_t *t = d + 5 + len;
    if (t[0] != 0xFF || t[1] || t[2]) return fail("more than one DECB segment");
    if (strict && ((t[3] << 8 | t[4]) != 0xA027 || 5 + len + 5 != n)) return fail("not saved by Bells and Whistles 2");
    const uint8_t *mu = d + 5; size_t ml = len;
    if (load == BW_S) {
        if (len == 0x1200) return BWII_CONFIG;
        if (len < 0x1200 + 5) return fail("too short");
        if (strict) {
            unsigned prev = 0;
            for (int i = 0; i < 128; i++) {
                unsigned w = (unsigned)d[5 + 2 * i] << 8 | d[6 + 2 * i];
                if (w < prev || w > 0x8000) return fail("pitch table is not rising");
                prev = w;
            }
            if (!prev) return fail("empty pitch table");
        }
        mu += 0x1200; ml -= 0x1200;
    }
    if (BW_M + ml > BW_END) return fail("music runs into the driver at $7900");
    if (strict && ml % 5) return fail("music is not whole blocks");
    size_t p = 0, notes = 0;
    for (;; p += 5) {
        if (p >= ml) return fail("no end block (truncated)");
        const uint8_t *b = mu + p;
        if (b[0] == 0) break;
        if (p + 5 > ml) return fail("truncated block");
        if (b[0] < 0xFD) { for (int i = 1; i <= 4; i++) notes += b[i] >= 2; continue; }
        if (b[0] == 0xFF) { for (int i = 1; i <= 4; i++) if (b[i] > 63) return fail("waveform/envelope byte out of range"); continue; }
        if (b[0] == 0xFD && (b[1] & 0x7F) && !(b[1] & 0x3F)) {         /* music jump (lowest set flag bit 64) */
            unsigned a = (unsigned)b[2] << 8 | b[3];
            if (a < BW_M || (a - BW_M) % 5) return fail("music jump to a non-block address");
        }
    }
    for (size_t q = 0; q < p; q += 5) {                  /* jumps must land on a block up to the end block */
        const uint8_t *b = mu + q;
        if (b[0] == 0xFD && (b[1] & 0x7F) && !(b[1] & 0x3F) && (size_t)(((unsigned)b[2] << 8 | b[3]) - BW_M) > p)
            return fail("music jump past the end block");
    }
    if (!notes) return fail("no notes");
    return load == BW_S ? BWII_COMPLETE : BWII_MUSIC;
}

bool BWII::load(const std::vector<uint8_t> &f, std::string &err)
{
    int k = bwii_check(f.data(), f.size(), false, &err);
    if (k == BWII_CONFIG) { err = "Bells and Whistles 2 configuration only (no music)"; return false; }
    if (k == BWII_NONE) { err = "not a Bells and Whistles 2 file: " + err; return false; }
    kind_ = k;
    size_t len = (size_t)f[1] << 8 | f[2];
    mem_.assign(BW_END - BW_S, 0);
    if (k == BWII_MUSIC) {
        /* the program's cold start (BASIC lines 133-134 of the listing): pitch table from line 75
         * with no transposition, flat equalizer, everything from $3000 cleared, then waveform 0 =
         * square (0 x 128, 255 x 128) and envelope 0 = flat 255. Waveforms/envelopes 1-7 stay 0 */
        double qt = 31214.74003;
        for (int i = 127; i >= 0; i--) {
            unsigned w = (unsigned)std::min(qt, 32768.0);
            mem_[2 * i] = (uint8_t)(w >> 8); mem_[2 * i + 1] = (uint8_t)w; qt /= 1.0594631;
        }
        memset(&mem_[0x2F00 - BW_S], 0xFF, 256);
        memset(&mem_[0x3080 - BW_S], 0xFF, 128);
        memset(&mem_[0x3800 - BW_S], 0xFF, 256);
        memcpy(&mem_[BW_M - BW_S], f.data() + 5, len);
    } else memcpy(&mem_[0], f.data() + 5, len);
    title.clear();
    restart();
    return true;
}

void BWII::reset_state()
{
    /* driver variables as the listing's DATA lines leave them; the original does not reset
     * waveform/envelope selections, volumes or tempo between plays, so a first play starts here */
    for (int v = 0; v < 4; v++) {
        ph_[v] = 0x8000; fr_[v] = 0; wav_[v] = 0x3000; env_[v] = 0x3800; ep_[v] = 0x80; vol_[v] = 0;
        envon_[v] = true; vv_[v] = v ? 0x40 : 0x3F;
    }
    tempo_ = 100; y_ = BW_M; ry_ = 0; rflag_ = false; ticks_ = 0; u_ = 0; done_ = false;
}

bool BWII::next_block(bool loop, bool *wrapped, uint32_t &cyc)
{
    int guard = 0; bool wrapped_once = false;
    for (;;) {
        if (++guard > 200000) return false;              /* control blocks only, forever */
        uint16_t at = y_;
        uint8_t b[5]; for (int i = 0; i < 5; i++) b[i] = m((uint16_t)(at + i));
        if (b[0] == 0) {
            if (!loop || wrapped_once) return false;
            reset_state(); wrapped_once = true; if (wrapped) *wrapped = true; continue;
        }
        if (b[0] < 0xFD) {
            cyc += 75;
            for (int v = 0; v < 4; v++) {
                uint8_t nb = b[1 + v]; cyc += (uint32_t)bw_voice_cycles(nb);
                if (nb && !(nb & 1)) ep_[v] = 0x80;
                nb &= 0xFE;
                if (!nb) { fr_[v] = 0; envon_[v] = false; continue; }
                fr_[v] = (uint16_t)(m((uint16_t)(BW_S + nb)) << 8 | m((uint16_t)(BW_S + nb + 1)));
                envon_[v] = true;
                vol_[v] = (uint8_t)((m((uint16_t)(0x2F00 + (fr_[v] >> 8))) * vv_[v]) >> 8);
            }
            ticks_ = b[0]; u_ = 0; y_ = (uint16_t)(at + 5);
            return true;
        }
        cyc += (uint32_t)bw_ctl_cycles(b, rflag_);
        y_ = (uint16_t)(at + 5);
        if (b[0] == 0xFE) { for (int v = 0; v < 4; v++) vv_[v] = b[1 + v]; continue; }
        if (b[0] == 0xFF) {
            for (int v = 0; v < 4; v++) { wav_[v] = (uint16_t)(0x3000 + (b[1 + v] & 7) * 256); env_[v] = (uint16_t)(0x3800 + (b[1 + v] >> 3) * 256); }
            continue;
        }
        uint8_t fl = b[1];
        if (fl & 1) continue;                            /* label */
        if (fl & 2) { for (int v = 0; v < 4; v++) if (b[2] >> v & 1) ph_[v] = 0x8000; continue; }
        if (fl & 4) { ry_ = y_; rflag_ = true; continue; }
        if (fl & 8) { if (rflag_) { rflag_ = false; y_ = ry_; } continue; }
        if (fl & 16) continue;                           /* breakpoint: the original waits for a key */
        if (fl & 32) { tempo_ = (uint16_t)(b[2] << 8 | b[3]); continue; }
        if (fl & 64) {
            uint16_t to = (uint16_t)(b[2] << 8 | b[3]);
            if (to <= at) {                              /* backward: the tune loops here forever */
                if (!loop) return false;
                if (wrapped) *wrapped = true;
            }
            y_ = to; continue;
        }
    }
}

void BWII::restart()
{
    reset_state();
    uint32_t c = 0;
    done_ = !next_block(false, nullptr, c);
    t_ = 0; tail_ = 0; next_dur_ = LOOP_CYCLES;
    int s = done_ ? 0x80 : native_sample(false, nullptr);
    prev_ = cur_ = s < 0 ? 0x80 : s; dc_ = cur_; dur_ = next_dur_;
}

int BWII::native_sample(bool loop, bool *wrapped)
{
    if (done_) return -1;
    unsigned a = 0;
    for (int v = 0; v < 4; v++) {
        ph_[v] = (uint16_t)(ph_[v] + fr_[v]);
        unsigned w = m((uint16_t)(wav_[v] + ((ph_[v] >> 8) ^ 0x80)));
        unsigned e = m((uint16_t)(env_[v] + (ep_[v] ^ 0x80)));
        a = (a + ((((w * e) >> 8) * vol_[v]) >> 8)) & 0xFF;
    }
    next_dur_ = LOOP_CYCLES;
    u_ = (u_ + 1) & 0xFFFF;
    if (u_ == tempo_) {
        u_ = 0;
        if (--ticks_ == 0) {
            uint32_t c = 47;                             /* loop exit, RTS, JMP back to the parser */
            if (!next_block(loop, wrapped, c)) done_ = true;
            next_dur_ = c + 239;                         /* + the next sample's voice code */
        } else {
            next_dur_ = TICK_CYCLES;
            for (int v = 0; v < 4; v++) if (envon_[v]) ep_[v]++;
        }
    }
    return (int)(a & 0xFC);                              /* the DAC sees bits 7-2 of $FF20 */
}

double BWII::length_seconds() const
{
    BWII c = *this;
    c.reset_state();
    uint32_t cyc = 0; double tot = 0;
    if (!c.next_block(false, nullptr, cyc)) return 0;
    for (int guard = 0; guard < 1000000; guard++) {
        double T = c.tempo_ ? c.tempo_ : 65536.0, D = c.ticks_;
        tot += D * T * LOOP_CYCLES - (D - 1) * (LOOP_CYCLES - TICK_CYCLES) - LOOP_CYCLES;
        cyc = 47; bool ok = c.next_block(false, nullptr, cyc);
        tot += ok ? cyc + 239 : LOOP_CYCLES;
        if (!ok) break;
    }
    return tot / CPU_HZ;
}

int BWII::render(int16_t *o, int n, bool loop, bool *wrapped)
{
    const double step = CPU_HZ / rate_, k = 4.0 / rate_;    /* DC blocker ~0.6 Hz */
    const int tailn = (int)(rate_ / 50);                     /* 20 ms fade at the end */
    for (int i = 0; i < n; i++) {
        if (!tail_) {
            t_ += step;
            while (t_ >= dur_) {
                t_ -= dur_; prev_ = cur_; dur_ = next_dur_;
                bool w = false;
                int s = native_sample(loop, &w);
                if (w && wrapped) *wrapped = true;
                if (s < 0) { tail_ = 1; s = (int)cur_; t_ = 0; }
                cur_ = s;
                if (tail_) break;
            }
        }
        double x = tail_ ? cur_ : prev_ + (cur_ - prev_) * (t_ / dur_);
        dc_ += (x - dc_) * k;
        double y = (x - dc_) * 128.0;
        if (tail_) {
            if (tail_ > tailn) return i;
            y *= 1.0 - (double)tail_++ / tailn;
        }
        int v = (int)lrint(y); v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        o[2 * i] = o[2 * i + 1] = (int16_t)v;
    }
    return n;
}

} /* namespace coco */
