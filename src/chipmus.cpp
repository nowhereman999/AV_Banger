/* chipmus.cpp - AV_Banger v1.0 chip music bus. See chipmus.h. */
#include "chipmus.h"
#include "events.h"
#include "cocomus.h"
extern "C" {
#include "plat.h"
}
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <dirent.h>
#include <strings.h>
#include <unistd.h>

#ifdef AVB_HAVE_SID
#include <sidplayfp/sidplayfp.h>
#include <sidplayfp/SidTune.h>
#include <sidplayfp/SidInfo.h>
#include <sidplayfp/SidTuneInfo.h>
#include <sidplayfp/SidConfig.h>
#include <sidplayfp/SidDatabase.h>
#include <sidplayfp/builders/residfp.h>
#include <sidplayfp/builders/resid.h>
#endif
#ifdef AVB_HAVE_VGM
#include "soundchip.h"
#include <zlib.h>
#include <algorithm>
#include <stdexcept>
#endif
#ifdef AVB_HAVE_OPENMPT
#include <libopenmpt/libopenmpt.h>
#endif
#ifdef AVB_HAVE_GME
#include <gme/gme.h>
#endif
#ifdef AVB_HAVE_ADPLUG
#include <adplug/adplug.h>
#include <adplug/nemuopl.h>
#include <adplug/wemuopl.h>
#endif
#ifdef AVB_HAVE_YM
#include "vendor/stsound/StSoundLibrary.h"
#endif
#ifdef AVB_HAVE_PMD
#include "pc98glue.h"
#endif
#ifdef AVB_HAVE_MDX
extern "C" {
#include <mdxmini/mdxmini.h>
}
#endif

static uint32_t g_rate = 44100;
static std::string g_dir;
static int g_sid_engine = 1, g_interp = 4, g_sep = 60;

/* ------------------------------------------------------------------ backends */
struct Backend {
    int fmt = CF_NONE;
    unsigned subs = 1, sub = 1;
    bool loop = false;
    std::string title;
    virtual ~Backend() {}
    /* render interleaved stereo s16; returns frames (< n only at end of tune) */
    virtual int render(int16_t *out, int n) = 0;
    virtual bool restart() = 0;                  /* rewind current subtune (for loop) */
    virtual void set_tempo(double) {}
    virtual uint32_t pos_ms() { return UINT32_MAX; }   /* UINT32_MAX = use frame count */
    virtual void order_row(int *o, int *r) { *o = *r = -1; }
    virtual bool looped() { return false; }      /* true once per internal loop wrap */
};

static std::string lower_ext(const std::string &p)
{
    size_t d = p.rfind('.');
    std::string e = d == std::string::npos ? "" : p.substr(d + 1);
    for (auto &c : e) c = (char)tolower((unsigned char)c);
    return e;
}
static bool read_file(const std::string &p, std::vector<uint8_t> &v)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 64L * 1024 * 1024) { fclose(f); return false; }
    v.resize((size_t)n);
    bool ok = fread(v.data(), 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    return ok;
}

#ifdef AVB_HAVE_SID
/* HVSC song lengths: loaded once (5 MB file), shared by all SID tunes */
static std::mutex sid_db_mx; static SidDatabase *sid_db; static bool sid_db_tried;
static int64_t sid_db_length(SidTune &t)
{
    std::lock_guard<std::mutex> g(sid_db_mx);
    if (!sid_db_tried) {
        sid_db_tried = true; sid_db = new SidDatabase();
        if (!sid_db->open((g_dir + "/Songlengths.md5").c_str())) { delete sid_db; sid_db = nullptr; }
    }
    return sid_db ? sid_db->lengthMs(t) : 0;
}
struct SidB : Backend {
    sidplayfp eng; sidbuilder *rs = nullptr; SidTune *tune = nullptr;
    int64_t len_ms = 0;
    std::vector<uint8_t> roms[3];
    ~SidB() { eng.load(nullptr); delete tune; delete rs; }
    bool open(const std::string &path, unsigned s, bool lp) {
        fmt = CF_SID; loop = lp;
        tune = new SidTune(path.c_str());
        if (!tune->getStatus()) { plat_log("chip: sid %s: %s", path.c_str(), tune->statusString()); return false; }
        const SidTuneInfo *ti = tune->getInfo();
        subs = ti->songs(); sub = s ? s : ti->startSong();
        if (sub > subs) sub = 1;
        if (ti->numberOfInfoStrings() > 0 && ti->infoString(0)) title = ti->infoString(0);
        static const char *rn[3] = { "kernal", "basic", "chargen" };
        for (int i = 0; i < 3; i++) read_file(g_dir + "/roms/" + rn[i], roms[i]);
        if (roms[0].size() == 8192)
            eng.setRoms(roms[0].data(), roms[1].size() == 8192 ? roms[1].data() : nullptr,
                        roms[2].size() == 4096 ? roms[2].data() : nullptr);
        if (g_sid_engine == 1) { auto *b = new ReSIDBuilder("avb-resid"); b->create(eng.info().maxsids()); b->filter(true); rs = b; }
        else { auto *b = new ReSIDfpBuilder("avb-residfp"); b->create(eng.info().maxsids()); b->filter(true); rs = b; }
        if (!rs->getStatus()) { plat_log("chip: sid builder: %s", rs->error()); return false; }
        SidConfig cfg;
        cfg.frequency = g_rate; cfg.playback = SidConfig::STEREO;
        cfg.samplingMethod = SidConfig::INTERPOLATE; cfg.fastSampling = true;
        cfg.sidEmulation = rs;
        if (!eng.config(cfg)) { plat_log("chip: sid config: %s", eng.error()); return false; }
        return select(sub);
    }
    bool select(unsigned s) {
        sub = s; tune->selectSong(sub);
        if (!eng.load(tune)) { plat_log("chip: sid load: %s", eng.error()); return false; }
        len_ms = sid_db_length(*tune);
        return true;
    }
    bool restart() override { return select(sub); }
    int render(int16_t *o, int n) override {
        if (!loop && len_ms > 0 && (int64_t)eng.timeMs() >= len_ms) return 0;
        uint_least32_t got = eng.play(o, (uint_least32_t)n * 2);
        if (got == 0) return 0;
        return (int)(got / 2);
    }
    uint32_t pos_ms() override { return eng.timeMs(); }
};
#endif

#ifdef AVB_HAVE_VGM
#include "register_file.inc"
#endif

#ifdef AVB_HAVE_OPENMPT
struct ModB : Backend {
    openmpt_module *m = nullptr; double lastpos = 0; bool lp_flag = false;
    ~ModB() { if (m) openmpt_module_destroy(m); }
    bool open(const std::string &path, unsigned s, bool lp) {
        fmt = CF_TRACKER; loop = lp;
        std::vector<uint8_t> d;
        if (!read_file(path, d)) return false;
        m = openmpt_module_create_from_memory2(d.data(), d.size(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        if (!m) { plat_log("chip: openmpt could not load %s", path.c_str()); return false; }
        subs = (unsigned)openmpt_module_get_num_subsongs(m); if (!subs) subs = 1;
        sub = s && s <= subs ? s : 1;
        openmpt_module_select_subsong(m, (int32_t)sub - 1);
        openmpt_module_set_repeat_count(m, 0);   /* loops are done here so position/order restart */
        openmpt_module_set_render_param(m, OPENMPT_MODULE_RENDER_INTERPOLATIONFILTER_LENGTH, g_interp);
        openmpt_module_set_render_param(m, OPENMPT_MODULE_RENDER_STEREOSEPARATION_PERCENT, g_sep);
        const char *t = openmpt_module_get_metadata(m, "title");
        if (t) { title = t; openmpt_free_string(t); }
        return true;
    }
    bool restart() override { openmpt_module_select_subsong(m, (int32_t)sub - 1); openmpt_module_set_position_seconds(m, 0); return true; }
    void set_tempo(double t) override {
        char b[32]; snprintf(b, sizeof b, "%.4f", t);
        openmpt_module_ctl_set(m, "play.tempo_factor", b);
    }
    int render(int16_t *o, int n) override {
        size_t got = openmpt_module_read_interleaved_stereo(m, (int32_t)g_rate, (size_t)n, o);
        if (got < (size_t)n && loop) {          /* end of song: restart and keep filling */
            openmpt_module_set_position_order_row(m, 0, 0);
            lp_flag = true;
            got += openmpt_module_read_interleaved_stereo(m, (int32_t)g_rate, (size_t)n - got, o + 2 * got);
        }
        lastpos = openmpt_module_get_position_seconds(m);
        return (int)got;
    }
    uint32_t pos_ms() override { return (uint32_t)(openmpt_module_get_position_seconds(m) * 1000.0); }
    void order_row(int *o, int *r) override { *o = openmpt_module_get_current_order(m); *r = openmpt_module_get_current_row(m); }
    bool looped() override { bool f = lp_flag; lp_flag = false; return f; }
};
#endif

#ifdef AVB_HAVE_GME
struct GmeB : Backend {
    Music_Emu *e = nullptr;
    ~GmeB() { if (e) gme_delete(e); }
    bool open(const std::string &path, unsigned s, bool lp) {
        fmt = CF_GME; loop = lp;
        gme_err_t err = gme_open_file(path.c_str(), &e, (int)g_rate);
        if (err) { plat_log("chip: gme %s: %s", path.c_str(), err); e = nullptr; return false; }
        subs = (unsigned)gme_track_count(e); if (!subs) subs = 1;
        sub = s && s <= subs ? s : 1;
        return start();
    }
    bool start() {
        gme_set_autoload_playback_limit(e, loop ? 0 : 1);
        if (gme_start_track(e, (int)sub - 1)) return false;
        gme_info_t *inf = nullptr;
        if (!gme_track_info(e, &inf, (int)sub - 1) && inf) {
            if (inf->song && *inf->song) title = inf->song; else if (inf->game) title = inf->game;
            if (!loop) { int len = inf->length > 0 ? inf->length : inf->play_length; if (len > 0) gme_set_fade(e, len); }
            gme_free_info(inf);
        }
        return true;
    }
    bool restart() override { return start(); }
    void set_tempo(double t) override { gme_set_tempo(e, t); }
    int render(int16_t *o, int n) override {
        if (gme_track_ended(e)) return 0;
        if (gme_play(e, n * 2, o)) return 0;
        return n;
    }
    uint32_t pos_ms() override { return (uint32_t)gme_tell(e); }
};
#endif

#ifdef AVB_HAVE_ADPLUG
struct AdlB : Backend {
    Copl *opl = nullptr; CPlayer *p = nullptr; double left = 0; uint64_t frames = 0; bool wrapped = false;
    ~AdlB() { delete p; delete opl; }
    bool open(const std::string &path, unsigned s, bool lp) {
        fmt = CF_ADPLUG; loop = lp;
        opl = new CNemuopl((int)g_rate);       /* Nuked OPL3, stereo s16 */
        p = CAdPlug::factory(path, opl);
        if (!p) { plat_log("chip: adplug cannot play %s", path.c_str()); return false; }
        subs = p->getsubsongs(); if (!subs) subs = 1;
        sub = s && s <= subs ? s : 1;
        p->rewind((int)sub - 1);
        title = p->gettitle();
        return true;
    }
    bool restart() override { p->rewind((int)sub - 1); frames = 0; left = 0; return true; }
    int render(int16_t *o, int n) override {
        int done = 0;
        while (done < n) {
            if (left < 1.0) {
                if (!p->update()) {                     /* song reached its end/loop point */
                    if (!loop) return done;
                    wrapped = true; p->rewind((int)sub - 1); frames = 0;
                }
                float r = p->getrefresh(); if (r <= 0.0f) r = 70.0f;
                left += (double)g_rate / r;
            }
            int k = (int)left; if (k > n - done) k = n - done;
            opl->update(o + 2 * done, k);
            done += k; left -= k; frames += (uint64_t)k;
        }
        return done;
    }
    uint32_t pos_ms() override { return (uint32_t)(frames * 1000 / g_rate); }
    void order_row(int *o, int *r) override { *o = (int)p->getorder(); *r = (int)p->getrow(); }
    bool looped() override { bool f = wrapped; wrapped = false; return f; }
};
#endif

#ifdef AVB_HAVE_YM
struct YmB : Backend {
    YMMUSIC *y = nullptr; std::vector<int16_t> mono; uint32_t lastpos = 0; bool wrapped = false;
    ~YmB() { if (y) ymMusicDestroy(y); }
    bool open(const std::string &path, unsigned, bool lp) {
        fmt = CF_YM; loop = lp; subs = 1; sub = 1;
        y = ymMusicCreateWithRate((ymint)g_rate);
        if (!ymMusicLoad(y, path.c_str())) { plat_log("chip: ym %s: %s", path.c_str(), ymMusicGetLastError(y)); return false; }
        ymMusicInfo_t inf; ymMusicGetInfo(y, &inf);
        if (inf.pSongName) title = inf.pSongName;
        ymMusicSetLoopMode(y, lp ? YMTRUE : YMFALSE);
        ymMusicSetLowpassFiler(y, YMTRUE);
        ymMusicPlay(y);
        return true;
    }
    bool restart() override { ymMusicRestart(y); ymMusicPlay(y); return true; }
    int render(int16_t *o, int n) override {
        if (!loop && ymMusicIsOver(y)) return 0;
        mono.resize((size_t)n);
        ymMusicCompute(y, (ymsample *)mono.data(), n);
        for (int i = 0; i < n; i++) o[2 * i] = o[2 * i + 1] = mono[(size_t)i];
        uint32_t p = ymMusicGetPos(y); if (p + 50 < lastpos) wrapped = true; lastpos = p;
        return n;
    }
    uint32_t pos_ms() override { return ymMusicGetPos(y); }
    bool looped() override { bool f = wrapped; wrapped = false; return f; }
};
#endif

#if defined(AVB_HAVE_PMD) || defined(AVB_HAVE_MDX)
/* Japanese titles are Shift-JIS (CP932) and may carry escape sequences: keep printable ASCII */
static std::string ascii_title(const char *t)
{
    std::string o;
    for (const unsigned char *p = (const unsigned char *)t; p && *p; p++) {
        if (*p == 0x1b) { while (p[1] && !isalpha(p[1])) p++; if (p[1]) p++; continue; }   /* ANSI escape */
        if (*p >= 0x81 && *p <= 0xfc && p[1]) { p++; if (!o.empty() && o.back() != ' ') o += ' '; continue; }  /* SJIS pair */
        if (*p >= 0x20 && *p < 0x7f) o += (char)*p;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    size_t i = 0; while (i < o.size() && o[i] == ' ') i++;
    return o.substr(i);
}
#endif

#ifdef AVB_HAVE_MDX
/* mdxmini 2.0 (Sharp X68000 MDX: YM2151 OPM + OKI ADPCM via PCM8, PDX sample banks).
 * Songs are separate instances, but mdx_open() writes library globals and mdx_set_rate()
 * is global, so every call is serialised by mdx_mx. A PDX bank must sit beside the MDX in the
 * chip directory, unnumbered, named exactly as the MDX header says (Linux is case-sensitive).
 * Loop mode: mdxmini loops forever by itself (max_infinite_loops 0); one-shot: two passes
 * through the loop, then mdxmini's own fade-out. */
static std::mutex mdx_mx;
static bool is_mdx_data(const uint8_t *h, int k)        /* title, CR LF EOF(0x1a) header */
{
    for (int i = 0; i + 2 < k; i++) if (h[i] == 0x0d && h[i + 1] == 0x0a && h[i + 2] == 0x1a) return true;
    return false;
}
struct MdxB : Backend {
    t_mdxmini m; bool opened = false, ended = false; uint64_t frames = 0; std::vector<int16_t> mono;
    std::string path_;
    ~MdxB() { std::lock_guard<std::mutex> g(mdx_mx); if (opened) mdx_close(&m); }
    bool open(const std::string &path, unsigned, bool lp) {
        fmt = CF_MDX; loop = lp; subs = 1; sub = 1; path_ = path;
        uint8_t h[1024]; FILE *f = fopen(path.c_str(), "rb"); if (!f) return false;
        int k = (int)fread(h, 1, sizeof h, f); fclose(f);
        if (!is_mdx_data(h, k)) { plat_log("chip: mdx %s: no MDX header", path.c_str()); return false; }
        std::lock_guard<std::mutex> g(mdx_mx);
        return start();
    }
    bool start() {                                    /* caller holds mdx_mx */
        if (opened) { mdx_close(&m); opened = false; }
        memset(&m, 0, sizeof m);
        mdx_set_rate((int)g_rate);
        std::vector<char> pp(path_.begin(), path_.end()); pp.push_back(0);
        std::vector<char> dd(g_dir.begin(), g_dir.end()); dd.push_back(0);
        if (mdx_open(&m, pp.data(), dd.data()) != 0) { plat_log("chip: mdx %s: cannot open", path_.c_str()); return false; }
        opened = true; ended = false; frames = 0;
        mdx_set_max_loop(&m, loop ? 0 : 2);
        char t[1024] = { 0 }; mdx_get_title(&m, t); title = ascii_title(t);
        return true;
    }
    bool restart() override { std::lock_guard<std::mutex> g(mdx_mx); return start(); }
    int render(int16_t *o, int n) override {
        std::lock_guard<std::mutex> g(mdx_mx);
        if (!opened || ended) return 0;
        int ch = m.channels > 0 ? m.channels : 2;
        int16_t *dst = o;
        if (ch == 1) { mono.resize((size_t)n); dst = mono.data(); }
        if (!mdx_calc_sample(&m, dst, n)) ended = true;   /* this buffer is still valid */
        if (ch == 1) for (int i = 0; i < n; i++) o[2 * i] = o[2 * i + 1] = mono[(size_t)i];
        frames += (uint64_t)n;
        return n;
    }
    uint32_t pos_ms() override { return (uint32_t)(frames * 1000 / g_rate); }
};
#endif

#ifdef AVB_HAVE_PMD
/* 98fmplayer fmdriver + libopna (NEC PC-98 / PC-88: PMD .M/.M2/.MZ and FMP .OPI/.OVI/.OZI on a
 * YM2608 OPNA), through src/pc98glue.c because its headers are C99-only. Per instance, no globals.
 * FM, SSG, ADPCM and PPZ8/PCM parts play; PCM companions (.PPC/.PVI/.PZI) are looked up beside the
 * song. No ROM is loaded: the OPNA rhythm section (drum ROM) stays silent by design. */
struct Pc98B : Backend {
    pc98song *s = nullptr; uint64_t frames = 0; unsigned last_loop = 0; bool wrapped = false, ended = false;
    ~Pc98B() { pc98_close(s); }
    bool open(const std::string &path, unsigned, bool lp) {
        fmt = CF_PMD; loop = lp; subs = 1; sub = 1;
        const char *err = "";
        s = pc98_open(path.c_str(), g_rate, &err);
        if (!s) { plat_log("chip: pmd %s: %s", path.c_str(), err); return false; }
        title = ascii_title(pc98_title(s));
        last_loop = pc98_loop_count(s);
        return true;
    }
    bool restart() override { pc98_restart(s); frames = 0; ended = false; last_loop = pc98_loop_count(s); return true; }
    int render(int16_t *o, int n) override {
        if (ended) return 0;
        int done = 0;
        while (done < n) {                            /* small slices so the wrap is seen promptly */
            int k = n - done < 1024 ? n - done : 1024;
            pc98_render(s, o + 2 * done, (unsigned)k); done += k;
            unsigned lc = pc98_loop_count(s);
            if (lc != last_loop) {
                last_loop = lc;
                if (!loop || lc == 0xff) { ended = true; break; }   /* 0xff: song ended, no loop point */
                wrapped = true;
            }
            if (!pc98_playing(s)) { ended = true; break; }
        }
        frames += (uint64_t)done;
        return done;
    }
    uint32_t pos_ms() override { return (uint32_t)(frames * 1000 / g_rate); }
    bool looped() override { bool f = wrapped; wrapped = false; return f; }
};
#endif

/* CoCo Musica / Musica II (.MUS) and Orchestra-90 CC (.ORC/.ASC, or the packed CoCo editor
 * buffer with no extension): original players in src/cocomus.cpp, always built, no ROM. */
static bool musica_like(const uint8_t *d, size_t n)    /* DECB binary of the size a Musica file has */
{
    if (n < 1034 || d[0] != 0x00) return false;
    unsigned len = (unsigned)d[1] << 8 | d[2], load = (unsigned)d[3] << 8 | d[4];
    return len >= 1029 && load >= 0x3000 && load < 0x5000;
}
static bool read_head(const std::string &p, uint8_t *h, size_t cap, size_t &k)
{
    k = 0; FILE *f = fopen(p.c_str(), "rb"); if (!f) return false;
    k = fread(h, 1, cap, f); fclose(f); return true;
}
struct MusicaB : Backend {
    coco::Musica m; uint64_t frames = 0; bool wrapped = false, ended = false;
    bool open(const std::string &path, unsigned, bool lp) {
        fmt = CF_MUSICA; loop = lp; subs = 1; sub = 1;
        std::vector<uint8_t> d; std::string err;
        if (!read_file(path, d)) { plat_log("chip: musica %s: cannot read", path.c_str()); return false; }
        if (!m.load(d, err)) { plat_log("chip: musica %s: %s", path.c_str(), err.c_str()); return false; }
        m.set_rate(g_rate); title = m.title;
        return true;
    }
    bool restart() override { m.restart(); frames = 0; ended = false; return true; }
    int render(int16_t *o, int n) override {
        if (ended) return 0;
        bool w = false; int k = m.render(o, n, loop, &w);
        if (w) { wrapped = true; frames = 0; }
        if (k < n) ended = true;
        frames += (uint64_t)k; return k;
    }
    uint32_t pos_ms() override { return (uint32_t)(frames * 1000 / g_rate); }
    bool looped() override { bool f = wrapped; wrapped = false; return f; }
};
struct Orch90B : Backend {
    coco::Orch90 o; uint64_t frames = 0; bool wrapped = false, ended = false;
    bool open(const std::string &path, unsigned, bool lp) {
        fmt = CF_ORCH90; loop = lp; subs = 1; sub = 1;
        std::vector<uint8_t> d; std::string err;
        if (!read_file(path, d)) { plat_log("chip: orch90 %s: cannot read", path.c_str()); return false; }
        if (!o.load(d, err)) { plat_log("chip: orch90 %s: %s", path.c_str(), err.c_str()); return false; }
        o.set_rate(g_rate); title = o.title;
        return true;
    }
    bool restart() override { o.restart(); frames = 0; ended = false; return true; }
    int render(int16_t *out, int n) override {
        if (ended) return 0;
        bool w = false; int k = o.render(out, n, loop, &w);
        if (w) { wrapped = true; frames = 0; }
        if (k < n) ended = true;
        frames += (uint64_t)k; return k;
    }
    uint32_t pos_ms() override { return (uint32_t)(frames * 1000 / g_rate); }
    bool looped() override { bool f = wrapped; wrapped = false; return f; }
};

struct BwiiB : Backend {
    coco::BWII w; uint64_t frames = 0; bool wrapped = false, ended = false;
    bool open(const std::string &path, unsigned, bool lp) {
        fmt = CF_BWII; loop = lp; subs = 1; sub = 1;
        std::vector<uint8_t> d; std::string err;
        if (!read_file(path, d)) { plat_log("chip: bwii %s: cannot read", path.c_str()); return false; }
        if (!w.load(d, err)) { plat_log("chip: bwii %s: %s", path.c_str(), err.c_str()); return false; }
        if (!w.complete()) plat_log("chip: bwii %s: music-only save, using the program's cold-start tables", path.c_str());
        w.set_rate(g_rate); title = w.title;
        return true;
    }
    bool restart() override { w.restart(); frames = 0; ended = false; return true; }
    int render(int16_t *o, int n) override {
        if (ended) return 0;
        bool wr = false; int k = w.render(o, n, loop, &wr);
        if (wr) { wrapped = true; frames = 0; }
        if (k < n) ended = true;
        frames += (uint64_t)k; return k;
    }
    uint32_t pos_ms() override { return (uint32_t)(frames * 1000 / g_rate); }
    bool looped() override { bool f = wrapped; wrapped = false; return f; }
};

static int fmt_of_ext(const std::string &e)
{
    static const char *sid[] = { "sid", "psid", "rsid", "mus", "str", "prg", 0 };
    static const char *vgm[] = { "vgm", "vgz", "s98", "dro", "gym", 0 };
    static const char *gme[] = { "nsf", "nsfe", "gbs", "spc", "sap", "kss", "ay", "hes", 0 };
    static const char *adl[] = { "rad", "imf", "wlf", "hsc", "d00", "cmf", "a2m", "a2t", "sa2", "amd", "bam", "cff",
        "dmo", "dtm", "fmc", "hsp", "ksm", "laa", "lds", "mad", "mdi", "mkj", "msc", "mtk", "mtr", "rac", "rix",
        "rol", "sat", "sci", "sdb", "sng", "sop", "sqx", "xad", "xms", "xsm", "adl", "agd", "ha2", "got", "bmf",
        "jbm", "dfm", "hsq", "m", "mid", "pis", "raw", "vgm_adlib", 0 };
    static const char *ym[] = { "ym", 0 };
    /* PMD/FMP (PC-98). ".m" is AdPlug's Ultima 6 format unless the header is PMD (fmt_of_file) */
    /* MDX: Sharp X68000 (PDX sample bank beside it, unnumbered) */
    [[maybe_unused]] static const char *mdx[] = { "mdx", 0 };
    [[maybe_unused]] static const char *pmd[] = { "m2", "mz", "opi", "ovi", "ozi", 0 };
    for (int i = 0; sid[i]; i++) if (e == sid[i]) return CF_SID;
    for (int i = 0; vgm[i]; i++) if (e == vgm[i]) return CF_VGM;
    for (int i = 0; gme[i]; i++) if (e == gme[i]) return CF_GME;
    for (int i = 0; adl[i]; i++) if (e == adl[i]) return CF_ADPLUG;
    for (int i = 0; ym[i]; i++) if (e == ym[i]) return CF_YM;
#ifdef AVB_HAVE_PMD
    for (int i = 0; pmd[i]; i++) if (e == pmd[i]) return CF_PMD;
#endif
#ifdef AVB_HAVE_MDX
    for (int i = 0; mdx[i]; i++) if (e == mdx[i]) return CF_MDX;
#endif
#ifdef AVB_HAVE_OPENMPT
    if (openmpt_is_extension_supported(e.c_str())) return CF_TRACKER;
#endif
    return CF_NONE;
}

/* format of a file: by extension, except ".m", which is PMD only when its header says so,
 * ".mus", which is Musica when it is a CoCo DECB binary of Musica shape (else Sidplayer), and
 * ".orc"/".asc"/no extension, which are Orchestra-90 only when the text looks like its language,
 * and ".bin", which is Bells & Whistles II only when it is a whole editor save (".bw2"/".bwii"
 * are claimed by name) */
static int fmt_of_file(const std::string &path)
{
    std::string e = lower_ext(path);
    {
        size_t sl = path.rfind('/'), dt = path.rfind('.');
        if (dt != std::string::npos && sl != std::string::npos && dt < sl) e.clear();   /* dot in a directory name */
    }
    if (e == "mus") {
        std::vector<uint8_t> d;
        if (read_file(path, d) && (coco::musica_check(d.data(), d.size()) || musica_like(d.data(), d.size()))) return CF_MUSICA;
        return CF_SID;
    }
    if (e == "orc" || e == "asc" || e.empty()) {
        uint8_t h[4096]; size_t k;
        if (read_head(path, h, sizeof h, k) && coco::orch_check(h, k, e.empty())) return CF_ORCH90;
        if (e == "orc" && k) return CF_ORCH90;          /* claimed by name: reports LOAD_FAIL if garbage */
        return CF_NONE;
    }
    if (e == "bw2" || e == "bwii" || e == "bin") {
        std::vector<uint8_t> d;
        bool rd = read_file(path, d);
        if (rd && e == "bin") {
            int k = coco::bwii_check(d.data(), d.size(), true);
            return k == coco::BWII_COMPLETE || k == coco::BWII_MUSIC ? CF_BWII : CF_NONE;
        }
        return rd && !d.empty() ? CF_BWII : CF_NONE;     /* claimed by name: LOAD_FAIL if garbage */
    }
#ifdef AVB_HAVE_PMD
    if (e == "m") {
        uint8_t h[32] = { 0 }; int k = 0;
        if (FILE *f = fopen(path.c_str(), "rb")) { k = (int)fread(h, 1, sizeof h, f); fclose(f); }
        if (pc98_valid_pmd(h, k)) return CF_PMD;
    }
#endif
    return fmt_of_ext(e);
}

static Backend *open_backend(const std::string &path, unsigned sub, bool loop)
{
    int f = fmt_of_file(path);
    Backend *b = nullptr; bool ok = false;
    switch (f) {
#ifdef AVB_HAVE_SID
    case CF_SID: { auto *x = new SidB; b = x; ok = x->open(path, sub, loop); break; }
#endif
#ifdef AVB_HAVE_VGM
    case CF_VGM: { auto *x = new VgmB; b = x; ok = x->open(path, sub, loop); break; }
#endif
#ifdef AVB_HAVE_OPENMPT
    case CF_TRACKER: { auto *x = new ModB; b = x; ok = x->open(path, sub, loop); break; }
#endif
#ifdef AVB_HAVE_GME
    case CF_GME: { auto *x = new GmeB; b = x; ok = x->open(path, sub, loop); break; }
#endif
#ifdef AVB_HAVE_ADPLUG
    case CF_ADPLUG: { auto *x = new AdlB; b = x; ok = x->open(path, sub, loop); break; }
#endif
#ifdef AVB_HAVE_YM
    case CF_YM: { auto *x = new YmB; b = x; ok = x->open(path, sub, loop); break; }
#endif
#ifdef AVB_HAVE_MDX
    case CF_MDX: { auto *x = new MdxB; b = x; ok = x->open(path, sub, loop); break; }
#endif
#ifdef AVB_HAVE_PMD
    case CF_PMD: { auto *x = new Pc98B; b = x; ok = x->open(path, sub, loop); break; }
#endif
    case CF_MUSICA: { auto *x = new MusicaB; b = x; ok = x->open(path, sub, loop); break; }
    case CF_ORCH90: { auto *x = new Orch90B; b = x; ok = x->open(path, sub, loop); break; }
    case CF_BWII: { auto *x = new BwiiB; b = x; ok = x->open(path, sub, loop); break; }
    default: plat_log("chip: %s: unsupported format", path.c_str()); return nullptr;
    }
    if (!ok) { delete b; return nullptr; }
    return b;
}

extern "C" unsigned chipmus_caps(void)
{
    unsigned c = 0;
#ifdef AVB_HAVE_SID
    c |= CAP_SID;
#endif
#ifdef AVB_HAVE_VGM
    c |= CAP_VGM;
#endif
#ifdef AVB_HAVE_OPENMPT
    c |= CAP_TRACKER;
#endif
#ifdef AVB_HAVE_GME
    c |= CAP_GME;
#endif
#ifdef AVB_HAVE_ADPLUG
    c |= CAP_ADPLUG;
#endif
#ifdef AVB_HAVE_YM
    c |= CAP_YM;
#endif
#ifdef AVB_HAVE_PMD
    c |= CAP_PMD;
#endif
#ifdef AVB_HAVE_MDX
    c |= CAP_MDX;
#endif
    c |= CAP_MUSICA | CAP_ORCH90 | CAP_BWII;         /* src/cocomus.cpp, no dependencies */
    return c;
}

/* ------------------------------------------------------------ file lookup */
static std::string find_tune(unsigned n)
{
    DIR *d = opendir(g_dir.c_str());
    if (!d) return "";
    std::string best;
    struct dirent *e;
    while ((e = readdir(d))) {
        const char *s = e->d_name;
        if (!isdigit((unsigned char)s[0])) continue;
        unsigned v = 0; const char *q = s;
        while (isdigit((unsigned char)*q)) { v = v * 10 + (unsigned)(*q - '0'); q++; if (v > 99999) break; }
        if (v != n || (*q && *q != '.' && *q != '-' && *q != '_' && *q != ' ')) continue;
        if (fmt_of_file(g_dir + "/" + s) == CF_NONE) continue;
        if (best.empty() || strcmp(s, best.c_str()) < 0) best = s;   /* deterministic */
    }
    closedir(d);
    return best.empty() ? "" : g_dir + "/" + best;
}

extern "C" unsigned chipmus_count(void)
{
    DIR *d = opendir(g_dir.c_str());
    if (!d) return 0;
    unsigned n = 0; struct dirent *e;
    while ((e = readdir(d))) if (isdigit((unsigned char)e->d_name[0]) && fmt_of_file(g_dir + "/" + e->d_name) != CF_NONE) n++;
    closedir(d);
    return n;
}

/* ------------------------------------------------------------ ring + state */
#define RING_FRAMES 32768u          /* ~0.74 s at 44.1 kHz */
#define CHUNK 512u
#define PREFILL 8192u
#define META 128u
struct Meta { uint64_t frame; uint32_t ms; int16_t order, row; uint8_t loop; };
static int16_t ring[RING_FRAMES * 2];
static std::atomic<uint64_t> wr{0}, rd{0};
static Meta meta[META];
static std::atomic<uint32_t> mw{0}, mr{0};
static std::mutex ring_mx;                 /* audio read vs worker flush */

static std::atomic<int> a_state{CHIP_STOP}, a_loop{0}, a_fmt{CF_NONE};
static std::atomic<unsigned> a_num{0}, a_sub{0}, a_subs{0};
static std::atomic<int> a_vol{256}, a_eof{0}, a_ended{0}, a_faded{0};
static std::atomic<uint32_t> a_pos{0}, a_starves{0};
static std::atomic<int> a_order{-1}, a_row{-1};
static std::atomic<unsigned> fade_seq{0}, fade_tenths{0};
static std::atomic<int> fade_reset{0};
static uint8_t vol_v = 255, tempo_v = 100;
static std::atomic<uint32_t> loops_seen{0};

struct Cue { uint8_t used, kind, order, row; uint32_t ms; };
static Cue cues[8];
static std::mutex cue_mx;

/* worker */
enum { OP_PLAY, OP_SWITCH, OP_STOP, OP_SUB, OP_TEMPO };
struct Req { int op; unsigned n, sub; int loop; unsigned fade; double tempo; };
static std::mutex q_mx; static std::condition_variable q_cv;
static std::deque<Req> q;
static std::thread worker;
static std::atomic<bool> running{false};

static void flush_ring(void)
{
    std::lock_guard<std::mutex> g(ring_mx);
    wr = 0; rd = 0; mw = 0; mr = 0; a_eof = 0; a_ended = 0;
}

static void push_meta(Backend *b, uint64_t frame, bool lp)
{
    uint32_t w = mw.load(), r = mr.load();
    if (w - r >= META) return;
    Meta &m = meta[w % META];
    int o, rr; b->order_row(&o, &rr);
    uint32_t p = b->pos_ms();
    m.frame = frame; m.ms = p; m.order = (int16_t)o; m.row = (int16_t)rr; m.loop = lp;
    mw.store(w + 1);
}

/* decode one chunk; returns false at end */
static bool decode_chunk(Backend *b)
{
    uint64_t w = wr.load();
    if (w - rd.load() + CHUNK > RING_FRAMES) return true;     /* full */
    static int16_t tmp[CHUNK * 2];
    int got = b->render(tmp, (int)CHUNK);
    bool lp = b->looped();
    if (got < (int)CHUNK && b->loop) {                       /* end of a non-looping format: rewind */
        if (b->restart()) { lp = true; int k = b->render(tmp + 2 * got, (int)CHUNK - got); if (k > 0) got += k; }
    }
    if (got <= 0) return false;
    push_meta(b, w, lp);
    for (int i = 0; i < got; i++) {
        uint32_t idx = (uint32_t)((w + (uint64_t)i) % RING_FRAMES);
        ring[2 * idx] = tmp[2 * i]; ring[2 * idx + 1] = tmp[2 * i + 1];
    }
    wr.store(w + (uint64_t)got);
    return got == (int)CHUNK;
}

static Backend *load(unsigned n, unsigned sub, int loop)
{
    std::string p = find_tune(n);
    if (p.empty()) { plat_log("chip %u: no file", n); ev_post(EV_LOAD_FAIL, 4, (uint8_t)n, (uint8_t)(n >> 8)); return nullptr; }
    uint32_t t0 = plat_ms();
    Backend *b = open_backend(p, sub, loop != 0);
    if (!b) { ev_post(EV_LOAD_FAIL, 4, (uint8_t)n, (uint8_t)(n >> 8)); return nullptr; }
    if (tempo_v != 100) b->set_tempo(tempo_v / 100.0);
    plat_log("chip %u: %s sub %u/%u fmt %d \"%s\" (%u ms)", n, p.c_str(), b->sub, b->subs, b->fmt, b->title.c_str(), plat_ms() - t0);
    return b;
}

static void start_backend(Backend *b, unsigned n, int loop)
{
    flush_ring();
    a_num = n; a_sub = b->sub; a_subs = b->subs; a_fmt = b->fmt; a_loop = loop;
    a_pos = 0; a_order = -1; a_row = -1;
    while (wr.load() < PREFILL && decode_chunk(b)) {}
    if (wr.load() < PREFILL) a_eof = 1;
    fade_reset = 1; a_faded = 0;
    a_state = CHIP_PLAY;
}

static void sid_prewarm(void)
{
#ifdef AVB_HAVE_SID
    /* reSID builds large static filter tables on first use (seconds on a Pi 3): do it now,
     * in the worker thread, instead of on the first SID play */
    if (g_sid_engine == 1) { ReSIDBuilder b("avb-prewarm"); b.create(1); }
#endif
}

static void worker_main(void)
{
    sid_prewarm();
    Backend *cur = nullptr, *next = nullptr;
    Req pend{}; bool have_pend = false, stop_pend = false;
    while (running) {
        Req r; bool got = false;
        {
            std::unique_lock<std::mutex> lk(q_mx);
            if (q.empty()) q_cv.wait_for(lk, std::chrono::milliseconds(4));
            if (!q.empty()) { r = q.front(); q.pop_front(); got = true; }
        }
        if (got) switch (r.op) {
        case OP_PLAY: case OP_SWITCH: {
            int st = a_state.load();
            bool fading = r.op == OP_SWITCH && r.fade && cur && (st == CHIP_PLAY) && !a_faded;
            if (fading) {
                delete next; next = load(r.n, r.sub, r.loop);
                if (!next) break;
                pend = r; have_pend = true; stop_pend = false;
                fade_tenths = r.fade; fade_seq++;
            } else {
                a_state = CHIP_LOADING; a_num = r.n;
                delete next; next = nullptr; have_pend = stop_pend = false;
                { std::lock_guard<std::mutex> g(ring_mx); }
                delete cur; cur = load(r.n, r.sub, r.loop);
                if (!cur) { a_state = CHIP_STOP; break; }
                start_backend(cur, r.n, r.loop);
            }
            break;
        }
        case OP_STOP:
            delete next; next = nullptr; have_pend = false;
            if (r.fade && cur && a_state.load() == CHIP_PLAY && !a_faded) { stop_pend = true; fade_tenths = r.fade; fade_seq++; }
            else { a_state = CHIP_STOP; flush_ring(); delete cur; cur = nullptr; stop_pend = false; }
            break;
        case OP_SUB:
            if (cur) {
                unsigned n = a_num.load(); int lp = a_loop.load();
                a_state = CHIP_LOADING; delete cur; cur = load(n, r.sub, lp);
                if (!cur) { a_state = CHIP_STOP; break; }
                start_backend(cur, n, lp);
            }
            break;
        case OP_TEMPO: if (cur) cur->set_tempo(r.tempo); if (next) next->set_tempo(r.tempo); break;
        }
        if (a_faded.load()) {                       /* fade-out finished on the audio side */
            if (have_pend && next) { delete cur; cur = next; next = nullptr; have_pend = false; a_state = CHIP_LOADING; start_backend(cur, pend.n, pend.loop); }
            else if (stop_pend) { a_state = CHIP_STOP; flush_ring(); delete cur; cur = nullptr; stop_pend = false; a_faded = 0; }
        }
        if (a_ended.load() && cur) { delete cur; cur = nullptr; a_ended = 0; }
        if (cur && !a_eof.load() && (a_state.load() == CHIP_PLAY || a_state.load() == CHIP_PAUSE)) {
            for (int i = 0; i < 8; i++) {
                uint64_t before = wr.load();
                if (!decode_chunk(cur)) { a_eof = 1; break; }
                if (wr.load() == before) break;      /* ring full */
            }
        }
    }
    delete cur; delete next;
}

static void post(const Req &r) { { std::lock_guard<std::mutex> g(q_mx); q.push_back(r); } q_cv.notify_one(); }

extern "C" {
void chipmus_set_sid_engine(int e) { g_sid_engine = e; }
void chipmus_set_tracker_interp(int t) { g_interp = t == 1 || t == 2 || t == 4 || t == 8 ? t : 4; }
void chipmus_set_stereo_sep(int p) { g_sep = p < 0 ? 0 : p > 200 ? 200 : p; }
void chipmus_init(uint32_t rate, const char *dir)
{
    g_rate = rate ? rate : 44100; g_dir = dir;
    running = true; worker = std::thread(worker_main);
    plat_log("chip music: dir %s, %u files, caps 0x%04X [AVB-ymfm-1]", dir, chipmus_count(), chipmus_caps());
}
void chipmus_shutdown(void) { if (running) { running = false; q_cv.notify_one(); worker.join(); } }
void chipmus_play(unsigned n, unsigned sub, int loop) { a_state = CHIP_LOADING; post({ OP_PLAY, n, sub, loop, 0, 0 }); }
void chipmus_switch(unsigned n, unsigned sub, int loop, unsigned f)
{
    if (a_state.load() != CHIP_PLAY || !f) { chipmus_play(n, sub, loop); return; }
    post({ OP_SWITCH, n, sub, loop, f, 0 });
}
void chipmus_stop(unsigned f) { post({ OP_STOP, 0, 0, 0, f, 0 }); }
void chipmus_pause(void) { int s = CHIP_PLAY; a_state.compare_exchange_strong(s, CHIP_PAUSE); }
void chipmus_resume(void) { int s = CHIP_PAUSE; a_state.compare_exchange_strong(s, CHIP_PLAY); }
void chipmus_subtune(unsigned sub) { post({ OP_SUB, 0, sub, 0, 0, 0 }); }
void chipmus_set_vol(uint8_t v) { vol_v = v; a_vol = v + (v >> 7); }
uint8_t chipmus_vol(void) { return vol_v; }
void chipmus_set_tempo(uint8_t p) { if (!p) p = 100; if (p < 10) p = 10; tempo_v = p; post({ OP_TEMPO, 0, 0, 0, 0, p / 100.0 }); }
uint8_t chipmus_tempo(void) { return tempo_v; }
int chipmus_state(void) { return a_state.load(); }
unsigned chipmus_num(void) { return a_num.load(); }
unsigned chipmus_sub(void) { return a_sub.load(); }
unsigned chipmus_subcount(void) { return a_subs.load(); }
int chipmus_format(void) { return a_fmt.load(); }
int chipmus_loop(void) { return a_loop.load(); }
uint32_t chipmus_pos_ms(void) { return a_pos.load(); }
int chipmus_order(void) { return a_order.load(); }
int chipmus_row(void) { return a_row.load(); }
uint32_t chipmus_starves(void) { return a_starves.load(); }
void chipmus_cue_time(uint8_t id, uint32_t ms) { if (id < 8) { std::lock_guard<std::mutex> g(cue_mx); cues[id] = { 1, 0, 0, 0, ms }; } }
void chipmus_cue_row(uint8_t id, uint8_t o, uint8_t r) { if (id < 8) { std::lock_guard<std::mutex> g(cue_mx); cues[id] = { 1, 1, o, r, 0 }; } }
void chipmus_cue_clear(void) { std::lock_guard<std::mutex> g(cue_mx); memset(cues, 0, sizeof cues); }

int chipmus_info(unsigned n, char *title, unsigned tmax, int *fmt, unsigned *subs)
{
    std::string p = find_tune(n);
    if (title && tmax) title[0] = 0;
    if (p.empty()) return -1;
#ifdef AVB_HAVE_SID
    if (fmt_of_file(p) == CF_SID) {      /* metadata only: no SID engine needed */
        SidTune t(p.c_str());
        if (!t.getStatus()) { if (fmt) *fmt = CF_SID; if (subs) *subs = 0; return -2; }
        const SidTuneInfo *ti = t.getInfo();
        std::string tt = ti->numberOfInfoStrings() > 0 && ti->infoString(0) ? ti->infoString(0) : "";
        if (tt.empty()) { size_t q = p.rfind('/'); tt = p.substr(q + 1); }
        if (title && tmax) snprintf(title, tmax, "%s", tt.c_str());
        if (fmt) *fmt = CF_SID;
        if (subs) *subs = ti->songs();
        return 0;
    }
#endif
#ifdef AVB_HAVE_MDX
    if (fmt_of_file(p) == CF_MDX) {                /* title from the header: no PDX load, no OPM */
        if (fmt) *fmt = CF_MDX;
        uint8_t h[1024]; int k = 0;
        if (FILE *f = fopen(p.c_str(), "rb")) { k = (int)fread(h, 1, sizeof h, f); fclose(f); }
        if (!is_mdx_data(h, k)) { if (subs) *subs = 0; return -2; }
        std::string raw;
        for (int i = 0; i + 2 < k && !(h[i] == 0x0d && h[i + 1] == 0x0a && h[i + 2] == 0x1a); i++) raw += (char)h[i];
        std::string tt = ascii_title(raw.c_str());
        if (tt.empty()) { size_t q = p.rfind('/'); tt = p.substr(q + 1); }
        if (title && tmax) snprintf(title, tmax, "%s", tt.c_str());
        if (subs) *subs = 1;
        return 0;
    }
#endif
    int ff = fmt_of_file(p);
    if (ff == CF_MUSICA || ff == CF_ORCH90 || ff == CF_BWII) {   /* parse / compile only: no synth tables */
        if (fmt) *fmt = ff;
        std::vector<uint8_t> d; std::string tt, err; bool ok = read_file(p, d);
        if (ok && ff == CF_MUSICA) ok = coco::musica_title(d, tt);
        else if (ok && ff == CF_BWII) { int k = coco::bwii_check(d.data(), d.size(), false); ok = k == coco::BWII_COMPLETE || k == coco::BWII_MUSIC; }
        else if (ok) { coco::Orch90 o; ok = o.load(d, err, false); tt = o.title; }
        if (!ok) { if (subs) *subs = 0; return -2; }
        if (tt.empty()) { size_t q = p.rfind('/'); tt = p.substr(q + 1); }
        if (title && tmax) snprintf(title, tmax, "%s", tt.c_str());
        if (subs) *subs = 1;
        return 0;
    }
    Backend *b = open_backend(p, 0, false);
    if (!b) { if (fmt) *fmt = fmt_of_file(p); if (subs) *subs = 0; return -2; }
    std::string t = b->title;
    if (t.empty()) { size_t s = p.rfind('/'); t = p.substr(s + 1); }
    if (title && tmax) { snprintf(title, tmax, "%s", t.c_str()); }
    if (fmt) *fmt = b->fmt;
    if (subs) *subs = b->subs;
    delete b;
    return 0;
}

static void check_cues(uint32_t prev_ms, uint32_t ms, int order, int row)
{
    std::unique_lock<std::mutex> g(cue_mx, std::try_to_lock);
    if (!g.owns_lock()) return;
    for (int i = 0; i < 8; i++) {
        Cue &c = cues[i];
        if (!c.used) continue;
        bool hit = c.kind == 0 ? (ms >= c.ms && prev_ms <= c.ms) || (ms >= c.ms && prev_ms > ms)
                               : (order > c.order || (order == c.order && row >= c.row)) && order >= 0;
        if (hit) { c.used = 0; ev_post(EV_CUE, (uint8_t)i, 4, 0); }
    }
}

void chipmus_render_add(int32_t *acc, uint32_t n)
{
    static float fcur = 1.0f, fstep = 0.0f; static unsigned fseq_seen = 0;
    static uint32_t prev_ms = 0;
    if (fade_reset.exchange(0)) { fcur = 1.0f; fstep = 0.0f; fseq_seen = fade_seq.load(); prev_ms = 0; }
    int st = a_state.load();
    if (st != CHIP_PLAY) return;
    unsigned fs = fade_seq.load();
    if (fs != fseq_seen) {
        fseq_seen = fs; unsigned t = fade_tenths.load();
        fstep = t ? -fcur / ((float)t * (float)g_rate / 10.0f) : -1.0f;
    }
    if (a_faded.load()) return;
    std::unique_lock<std::mutex> g(ring_mx, std::try_to_lock);
    if (!g.owns_lock()) return;
    uint64_t r = rd.load(), w = wr.load();
    uint32_t avail = (uint32_t)(w - r), k = n < avail ? n : avail;
    int32_t vg = a_vol.load();
    for (uint32_t i = 0; i < k; i++) {
        uint32_t idx = (uint32_t)((r + i) % RING_FRAMES);
        float gg = fcur;
        if (fstep != 0.0f) { fcur += fstep; if (fcur <= 0.0f) { fcur = 0.0f; fstep = 0.0f; } }
        int32_t l = (ring[2 * idx] * vg) >> 8, rr = (ring[2 * idx + 1] * vg) >> 8;
        if (gg != 1.0f) { l = (int32_t)lrintf((float)l * gg); rr = (int32_t)lrintf((float)rr * gg); }
        acc[2 * i] += l; acc[2 * i + 1] += rr;
        if (fcur <= 0.0f) { k = i + 1; a_faded = 1; break; }
    }
    rd.store(r + k);
    /* metadata: advance to the newest entry at or before the read position */
    uint32_t mrd = mr.load(), mwr = mw.load(); bool upd = false; Meta cur{};
    while (mrd != mwr && meta[mrd % META].frame <= r + k) {
        cur = meta[mrd % META]; upd = true;
        if (cur.loop) { loops_seen++; ev_post(EV_CHIP_LOOP, (uint8_t)a_num.load(), (uint8_t)(a_num.load() >> 8), (uint8_t)loops_seen.load()); }
        mrd++;
    }
    mr.store(mrd);
    if (upd) {
        uint32_t ms = cur.ms != UINT32_MAX ? cur.ms + (uint32_t)((r + k - cur.frame) * 1000 / g_rate) : (uint32_t)((r + k) * 1000 / g_rate);
        a_pos = ms; a_order = cur.order; a_row = cur.row;
        check_cues(prev_ms, ms, cur.order, cur.row);
        prev_ms = ms;
    }
    if (a_faded.load()) return;
    if (k < n) {
        if (a_eof.load() && rd.load() >= wr.load()) {
            a_state = CHIP_STOP; a_ended = 1;
            ev_post(EV_CHIP_END, (uint8_t)a_num.load(), (uint8_t)(a_num.load() >> 8), (uint8_t)a_sub.load());
        } else a_starves++;
    }
}

long chipmus_render_file(const char *path, unsigned sub, double seconds, const char *wav, double *cpu, int *fmt)
{
    if (!g_rate) g_rate = 44100;
    if (g_dir.empty()) { std::string p = path; size_t s = p.rfind('/'); g_dir = s == std::string::npos ? "." : p.substr(0, s); }
    Backend *b = open_backend(path, sub, false);
    if (!b) return -1;
    if (fmt) *fmt = b->fmt;
    FILE *f = wav ? fopen(wav, "wb") : nullptr;
    uint8_t hdr[44] = { 0 };
    if (f) fwrite(hdr, 1, 44, f);
    long total = 0, maxf = (long)(seconds * g_rate);
    static int16_t buf[1024 * 2];
    struct timespec t0, t1; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t0);
    while (total < maxf) {
        int want = (int)(maxf - total > 1024 ? 1024 : maxf - total);
        int got = b->render(buf, want);
        if (got <= 0) break;
        if (f) fwrite(buf, 4, (size_t)got, f);
        total += got;
        if (got < want) break;
    }
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t1);
    if (cpu) *cpu = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
    if (f) {
        uint32_t data = (uint32_t)total * 4, riff = data + 36, sr = g_rate, br = g_rate * 4;
        memcpy(hdr, "RIFF", 4); memcpy(hdr + 4, &riff, 4); memcpy(hdr + 8, "WAVEfmt ", 8);
        uint32_t fl = 16; uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
        memcpy(hdr + 16, &fl, 4); memcpy(hdr + 20, &pcm, 2); memcpy(hdr + 22, &ch, 2); memcpy(hdr + 24, &sr, 4);
        memcpy(hdr + 28, &br, 4); memcpy(hdr + 32, &ba, 2); memcpy(hdr + 34, &bits, 2); memcpy(hdr + 36, "data", 4);
        memcpy(hdr + 40, &data, 4);
        fseek(f, 0, SEEK_SET); fwrite(hdr, 1, 44, f); fclose(f);
    }
    delete b;
    return total;
}
} /* extern "C" */
