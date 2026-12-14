/* cocomus.h - Tandy Color Computer music file players for the AV_Banger chip bus.
 * Original code written for AV_Banger, GPL-2.0-or-later. No ROM, no third-party code.
 *
 *   Musica / Musica II (.MUS, Lester Hands)   4-voice 256-byte wavetable player, a model of the
 *                                             original 6809 loop: 145 cycles per DAC sample at
 *                                             0.894886 MHz = 6171.6 Hz, 6-bit DAC
 *   Orchestra-90 CC (.ORC/.ASC/no extension)   compiler for the Orchestra-90 Music Language plus
 *                                             an additive (8-harmonic) 4/5-voice stereo synth
 *   Bells & Whistles II (.BW2/.BWII/.BIN)      4-voice wavetable + envelope player, a model of the
 *                                             original 6809 loop (Fast Play): 295 cycles per DAC
 *                                             sample at 1.789773 MHz = 6067.0 Hz, 6-bit DAC
 *
 * One object = one song instance, no globals: safe to use from the chip worker and CHIPINFO. */
#ifndef COCOMUS_H
#define COCOMUS_H
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

namespace coco {

/* ---------------------------------------------------------------- Musica */
/* cheap structural check of a whole .MUS image (DECB header, tempo/table block, every 9-byte
 * block up to the end block); used for ".mus" routing (Musica vs Sidplayer) */
bool musica_check(const uint8_t *d, size_t n);
class Musica {
public:
    static constexpr double CPU_HZ = 894886.25;          /* CoCo 1/2 (and CoCo 3 slow) E clock */
    static constexpr double LOOP_CYCLES = 145.0;         /* PLAY.BIN sample loop, see cocomus.cpp */
    static double native_rate() { return CPU_HZ / LOOP_CYCLES; }   /* 6171.6 Hz */
    bool load(const std::vector<uint8_t> &file, std::string &err);
    void set_rate(uint32_t r) { rate_ = r ? r : 44100; }
    void restart();
    /* interleaved stereo s16; returns frames, < n only at the end (one-shot). With loop the song
     * restarts at its first block and *wrapped is set */
    int render(int16_t *out, int n, bool loop, bool *wrapped);
    double length_seconds() const;                       /* one pass, at the native rate */
    std::string title;                                   /* Musica II title lines, may be "" */
private:
    struct Blk { uint8_t len; uint16_t step[4]; uint8_t tab[4]; uint8_t tempo; };
    std::vector<Blk> blk_;
    uint8_t wave_[4][256] = {};
    uint8_t tempo0_ = 100, tab0_[4] = { 0, 1, 2, 3 };
    uint32_t rate_ = 44100;
    /* player state (mirrors the 6809 variables) */
    size_t pc_ = 0; uint8_t tempo_ = 100, tab_[4] = {}, lenc_ = 0, tc_ = 0; uint16_t ph_[4] = {}, st_[4] = {};
    bool done_ = false;
    double frac_ = 0, prev_ = 0, cur_ = 0, dc_ = 0; int tail_ = 0;
    bool next_note();                                    /* advance to the next note block */
    int native_sample();                                 /* one DAC sample 0..252, -1 at end */
};

/* ---------------------------------------------------------- Orchestra-90 */
/* text sniff: decodes CoCo packed (high-bit line starts) or CR/LF text and looks for Music
 * Language structure. strict = also accept no-extension files (needs stronger evidence) */
bool orch_check(const uint8_t *d, size_t n, bool strict);
struct OrchStats { int notes = 0, measures = 0, parts = 0, errors = 0, tokens = 0, voices = 0, mismatch = 0; double seconds = 0; };
class Orch90 {
public:
    /* compile; synth = false skips the wavetables (CHIPINFO). Returns false on garbage */
    bool load(const std::vector<uint8_t> &file, std::string &err, bool synth = true);
    void set_rate(uint32_t r);
    void restart();
    int render(int16_t *out, int n, bool loop, bool *wrapped);
    double length_seconds() const { return st_.seconds; }
    const OrchStats &stats() const { return st_; }
    std::string title;
    /* seconds per tempo unit (NQ=C0 -> quarter = 0xC0 units); see cocomus.cpp for the calibration */
    static constexpr double UNIT_S = 0.0029;
    struct Note { double t0, t1; float hz; uint8_t voice, reg, chan; };
    const std::vector<Note> &notes() const { return notes_; }
private:
    struct Reg { bool noise = false; uint8_t w[8] = {}; uint8_t vol = 0; };
    Reg reg_[5];
    std::vector<float> tab_[5];
    std::vector<Note> notes_;                            /* sorted by t0 */
    OrchStats st_;
    uint32_t rate_ = 44100;
    int nvoices_ = 4;
    /* render state */
    uint64_t pos_ = 0, end_ = 0; size_t next_ = 0;
    struct V { int note = -1; uint32_t ph = 0, step = 0; float amp = 0, tgt = 0; int reg = 3, chan = 0; uint64_t off = 0; } v_[5];
    float rampk_ = 0; int tail_ = 0;
    void build_tables();
};

/* ------------------------------------------------- Bells & Whistles II */
/* Matthew Thompson's Bells and Whistles 2 (THE RAINBOW, June 1987). Files are DECB binaries
 * saved by the editor: "Music+Config" loads at $2E00 (pitch table, equalizer, 8 waveforms,
 * 8 envelopes, then the music at $4000), "Music" loads at $4000 (music only: played with the
 * program's cold-start tables). See docs/BWII_FORMAT.md. */
enum { BWII_NONE = 0, BWII_COMPLETE = 1, BWII_MUSIC = 2, BWII_CONFIG = 3 };
/* structural check of a whole file; returns BWII_COMPLETE / BWII_MUSIC, BWII_CONFIG for a
 * tables-only save (not playable), or BWII_NONE. strict = also require the editor's DECB exec
 * address ($A027) and, for complete saves, a rising pitch table (used to sniff ".bin") */
int bwii_check(const uint8_t *d, size_t n, bool strict, std::string *err = nullptr);
class BWII {
public:
    static constexpr double CPU_HZ = 1789772.5;          /* Fast Play: POKE 65497 (SAM R1), 2 x 0.894886 MHz */
    static constexpr int LOOP_CYCLES = 295;              /* sample loop, see cocomus.cpp */
    static constexpr int TICK_CYCLES = 290;              /* the sample that ends a tempo tick */
    static double native_rate() { return CPU_HZ / LOOP_CYCLES; }   /* 6067.0 Hz */
    bool load(const std::vector<uint8_t> &file, std::string &err);
    void set_rate(uint32_t r) { rate_ = r ? r : 44100; }
    void restart();
    /* interleaved stereo s16; returns frames, < n only at the end (one-shot). The song ends at
     * its end block or at a backward Music Jump (the original loops there forever); with loop
     * the jump is followed (or the song restarts) and *wrapped is set */
    int render(int16_t *out, int n, bool loop, bool *wrapped);
    double length_seconds() const;                       /* one pass, from the cycle model */
    bool complete() const { return kind_ == BWII_COMPLETE; }
    std::string title;                                   /* the format has none: "" */
private:
    std::vector<uint8_t> mem_;                           /* $2E00..$78FF image (tables + music) */
    int kind_ = BWII_NONE;
    uint32_t rate_ = 44100;
    /* player state (mirrors the 6809 self-modified operands) */
    uint16_t ph_[4] = {}, fr_[4] = {}, wav_[4] = {}, env_[4] = {}, tempo_ = 100, y_ = 0x4000, ry_ = 0;
    uint8_t ep_[4] = {}, vol_[4] = {}, vv_[4] = {}; bool envon_[4] = {}, rflag_ = false;
    uint32_t ticks_ = 0, u_ = 0; bool done_ = false;
    uint32_t next_dur_ = LOOP_CYCLES;                     /* cycles from the newest sample to the next */
    double t_ = 0, prev_ = 0, cur_ = 0, dc_ = 0, dur_ = LOOP_CYCLES; int tail_ = 0;
    uint8_t m(uint16_t a) const { return a >= 0x2E00 && a < 0x7900 ? mem_[a - 0x2E00] : 0; }
    bool next_block(bool loop, bool *wrapped, uint32_t &cyc);   /* run control blocks up to a note block */
    int native_sample(bool loop, bool *wrapped);         /* one DAC byte (& 0xFC), -1 at end; sets next_dur_ */
    void reset_state();
};

/* title helpers for CHIPINFO (no synth): return false if the file is not that format */
bool musica_title(const std::vector<uint8_t> &file, std::string &title);

} /* namespace coco */
#endif
