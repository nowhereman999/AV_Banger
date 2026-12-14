/* outputs_linux.c - AV_Banger 1.3 extra outputs (see outputs_linux.h, docs/OUTPUTS.md).
 *
 * One clock: the audio thread (output 0, the -D device) renders every output in one pass;
 * mixer.c hands outputs 1-8 to sink() below, which puts them in a small ring per output.
 * Each present output has a writer thread that feeds its ALSA device from the ring.
 * The devices run on their own crystals, so the ring is kept near 2.5 periods by dropping or
 * repeating single frames (inaudible; 100 ppm of drift needs about 4 per second).
 * A monitor thread polls /sys/class/sound every 500 ms: a USB audio card on a mapped port
 * becomes that output, a card that goes away (or a write that fails) makes it absent.
 * Bluetooth (output 5, -a, off by default) has its own small thread: opening a BlueALSA PCM is a
 * D-Bus round trip that can take a while, so it never holds up USB hot-plug or the audio thread.
 * A headset that is off or out of range is retried every 3 s; one that drops out mid-song makes
 * the writer fail, the output goes absent and comes back when the headset reconnects. */
#define _GNU_SOURCE
#include "outputs_linux.h"
#include "mixer.h"
#include "plat.h"
#include "video_link.h"
#include <alsa/asoundlib.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <dirent.h>
#include <glob.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define TARGET(p) ((p) * 5 / 2)   /* ring level aimed for: 2.5 periods (~25 ms) */
#define RING     8192u            /* frames per output (power of two, ~186 ms at 44.1 kHz) */
#define NUSB     4
#define HDMI_OUT 8
#define DEF_USBMAP "1-1.2,1-1.3,1-1.4,1-1.5"   /* Pi 3 B/B+: 1-1.1 is the Ethernet chip */
#define HDMI_PCM "hdmi:CARD=vc4hdmi,DEV=0"
#define BT_OUT   5                /* Bluetooth A2DP (BlueALSA, SBC): music only */
#define BT_RETRY_MS 3000          /* headset away: retry every 3 s ... */
#define BT_SLOW_MS  10000         /* ... and every 10 s once it has been away for a minute */
#define BT_SLOW_AFTER 60000

typedef struct {
    int used, usb, bt;             /* configured; usb: USB socket, bt: Bluetooth, neither: HDMI */
    char port[32];                 /* USB port path (1-1.2 ...) */
    char probe[160], dev[180];     /* HDMI: device probed for channels / device opened */
    unsigned want;                 /* HDMI channels asked for */
    /* runtime (monitor thread owns open/close) */
    int open, card, fake;
    unsigned nch;
    unsigned pcm_frames;          /* actual ALSA FIFO capacity, for burst headroom */
    snd_pcm_t *pcm;
    pthread_t th;
    atomic_int active, stop, dead;
    atomic_uint head, tail;        /* head: sink (audio thread) only; tail: writer only */
    atomic_int primed;
    float avg;                     /* sink only: smoothed ring fill */
    unsigned hold;                 /* sink only: blocks until the next drift fix is allowed */
    float aim; int aimed;          /* sink only: level held since the writer started */
    _Atomic uint64_t last_pull;    /* writer: CLOCK_MONOTONIC ns of the last pull */
    atomic_uint under, fixes;
    FILE *cap;
    uint32_t retry_at; int fail_logged;
    int16_t ring[RING * MIX_MAXCH];
} slot_t;

static slot_t S[MIX_OUTS];
static unsigned o_rate = 44100, o_period = 441, o_periods = 4;
static int o_prio;                 /* SCHED_FIFO priority for writer threads (0 = none) */
static const char *sysroot = "/sys";
static int test_dev;               /* COCOMIXER_TEST_USBDEV=null: no ALSA, clocked by the wall clock */
static double test_ppm;            /* COCOMIXER_TEST_SKEW_PPM: fake device clock error (drift test) */
static const char *test_cap;       /* COCOMIXER_TEST_OUTCAP=prefix: raw copy of output N to prefix.N.raw */
static atomic_int mon_run;
static pthread_t mon_th;
static int mon_started;
static pthread_t bt_th;
static int bt_started;
static atomic_int bt_quiet;        /* drop BlueALSA's own ALSA error lines after the first per outage */
static uint32_t bt_away_since;
static void alsa_err(const char *file, int line, const char *func, int err, const char *fmt, ...)
{
    if (file && strstr(file, "bluealsa") && atomic_load(&bt_quiet)) return;   /* one per outage is enough */
    va_list ap; va_start(ap, fmt);                                         /* else as ALSA's default handler */
    fprintf(stderr, "ALSA lib %s:%i:(%s) ", file ? file : "?", line, func ? func : "?");
    vfprintf(stderr, fmt, ap);
    if (err) fprintf(stderr, ": %s", snd_strerror(err));
    fputc('\n', stderr);
    va_end(ap);
}

static int read_small_file(const char *path, char *b, size_t n)
{
    FILE *f = fopen(path, "r"); if (!f) return -1;
    size_t k = fread(b, 1, n - 1, f); fclose(f); b[k] = 0;
    while (k && (b[k - 1] == '\n' || b[k - 1] == ' ')) b[--k] = 0;
    return 0;
}

/* ---- ring ---- */
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }

/* The consumer may refill its whole ALSA FIFO in one wakeup. Keep enough
 * queued audio for that burst; a fixed 2.5-period target is smaller than the
 * usual four-period FIFO. Bound the target to leave room for the producer. */
static unsigned ring_target(const slot_t *s)
{
    unsigned target = TARGET(o_period);
    if (s->pcm_frames > target) target = s->pcm_frames;
    if (target > RING / 2) target = RING / 2;
    return target;
}

static void sink(unsigned o, const int16_t *buf, uint32_t n, unsigned nch)
{
    if (o >= MIX_OUTS || o == 0) return;
    slot_t *s = &S[o];
    if (!atomic_load(&s->active) || nch != s->nch || !n) return;
    unsigned h = atomic_load_explicit(&s->head, memory_order_relaxed);
    unsigned fill = h - atomic_load_explicit(&s->tail, memory_order_acquire);
    unsigned tgt = ring_target(s), keep = n, dup = 0;
    if (fill + n + 1 > RING || fill + n > tgt + 6 * o_period) return;      /* writer stalled: drop */
    /* drift: the ring only changes in whole periods, so estimate the level between pulls from the time
     * since the writer's last pull (what the device has played since). Smoothed; when it moves more than
     * 1/4 period from the level it had when the writer started, drop or repeat one frame, at most
     * every 2nd block (50 frames/s = 1100 ppm; real devices are within ~100 ppm, so in practice
     * about 4 frames a second at most). */
    float played = 0.0f;
    uint64_t lp = atomic_load_explicit(&s->last_pull, memory_order_relaxed);
    if (lp) { float el = (float)(now_ns() - lp) * 1e-9f * (float)o_rate; played = el < 0 ? 0 : el > (float)o_period ? (float)o_period : el; }
    float est = (float)(fill + n) - played;
    if (!s->primed) s->aimed = 0;                  /* writer still filling: nothing to hold yet */
    else if (!s->aimed) { s->aim = s->avg = est; s->aimed = 1; }   /* hold the level it started at */
    s->avg += (est - s->avg) / 32.0f;
    if (s->hold) s->hold--;
    else if (s->aimed && s->avg > s->aim + o_period / 4 && n > 1) { keep = n - 1; s->avg -= 1.0f; s->hold = 1; atomic_fetch_add(&s->fixes, 1); }
    else if (s->aimed && s->avg < s->aim - o_period / 4) { dup = 1; s->avg += 1.0f; s->hold = 1; atomic_fetch_add(&s->fixes, 1); }
    for (unsigned done = 0; done < keep;) {
        unsigned at = (h + done) & (RING - 1), k = keep - done;
        if (k > RING - at) k = RING - at;
        memcpy(s->ring + (size_t)at * nch, buf + (size_t)done * nch, (size_t)k * nch * 2);
        done += k;
    }
    if (dup) memcpy(s->ring + (size_t)((h + keep) & (RING - 1)) * nch, buf + (size_t)(n - 1) * nch, (size_t)nch * 2);
    atomic_store_explicit(&s->head, h + keep + dup, memory_order_release);
}

static void pull(slot_t *s, int16_t *dst, unsigned frames)
{
    unsigned nch = s->nch, t = atomic_load_explicit(&s->tail, memory_order_relaxed);
    unsigned fill = atomic_load_explicit(&s->head, memory_order_acquire) - t, tgt = ring_target(s);
    if (!s->primed) {                          /* start once the level after this pull is the target */
        if (fill < tgt + frames) { memset(dst, 0, (size_t)frames * nch * 2); return; }
        s->primed = 1;
    }
    /* Preserve queued samples across ordinary producer/consumer bursts. The
     * producer already bounds backlog; trimming here discards audible chunks. */
    if (fill < frames) {                       /* underrun: silence, wait for the target level again */
        memset(dst, 0, (size_t)frames * nch * 2); s->primed = 0; atomic_fetch_add(&s->under, 1);
        atomic_store_explicit(&s->tail, t, memory_order_release); return;
    }
    for (unsigned done = 0; done < frames;) {
        unsigned at = (t + done) & (RING - 1), k = frames - done;
        if (k > RING - at) k = RING - at;
        memcpy(dst + (size_t)done * nch, s->ring + (size_t)at * nch, (size_t)k * nch * 2);
        done += k;
    }
    atomic_store_explicit(&s->tail, t + frames, memory_order_release);
    atomic_store_explicit(&s->last_pull, now_ns(), memory_order_relaxed);
}

/* test Bluetooth: connected while SYSROOT/avb_test_bt exists ("fail" in it = will not open) */
static int bt_test_state(void)
{
    char p[PATH_MAX], b[16];
    snprintf(p, sizeof p, "%s/avb_test_bt", sysroot);
    if (read_small_file(p, b, sizeof b)) return 0;
    return strncmp(b, "fail", 4) ? 1 : -1;
}
static int bt_test_connected(void) { return bt_test_state() != 0; }

/* ---- writer threads ---- */
static int recover(slot_t *s, int e)
{
    if (e == -EAGAIN) return 0;
    if (e == -EPIPE) { atomic_fetch_add(&s->under, 1); return snd_pcm_prepare(s->pcm) < 0 ? -1 : 0; }
    if (e == -ESTRPIPE) {
        int r; while ((r = snd_pcm_resume(s->pcm)) == -EAGAIN) usleep(10000);
        return r < 0 && snd_pcm_prepare(s->pcm) < 0 ? -1 : 0;
    }
    return -1;                                 /* -ENODEV (unplugged), -EIO, ... */
}

static void *writer(void *a)
{
    slot_t *s = a;
    int16_t *buf = malloc((size_t)o_period * MIX_MAXCH * 2);
    unsigned pending = 0, offset = 0;
    struct timespec next; clock_gettime(CLOCK_MONOTONIC, &next);
    while (buf && !atomic_load(&s->stop)) {
        if (s->fake) {                         /* test: consume one period per period of wall time */
            if (s->bt && !bt_test_connected()) break;   /* test headset switched off: like a failed write */
            pull(s, buf, o_period);
            if (s->cap) fwrite(buf, (size_t)s->nch * 2, o_period, s->cap);
            next.tv_nsec += (long)((double)o_period * 1e9 / o_rate * (1.0 + test_ppm * 1e-6));
            while (next.tv_nsec >= 1000000000L) { next.tv_sec++; next.tv_nsec -= 1000000000L; }
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR) {}
            continue;
        }
        int r = snd_pcm_wait(s->pcm, 200);
        if (r == 0 || r == -EINTR) continue;
        if (r < 0) { if (recover(s, r)) break; continue; }
        snd_pcm_sframes_t av = snd_pcm_avail_update(s->pcm);
        if (av < 0) { if (recover(s, (int)av)) break; continue; }
        while (av > 0 && !atomic_load(&s->stop)) {
            if (!pending) {
                if (av < (snd_pcm_sframes_t)o_period) break;
                pull(s, buf, o_period);
                pending = o_period; offset = 0;
            }
            unsigned count = pending;
            if ((snd_pcm_sframes_t)count > av) count = (unsigned)av;
            snd_pcm_sframes_t w = snd_pcm_writei(s->pcm, buf + (size_t)offset * s->nch, count);
            if (w == -EINTR) continue;
            if (w == 0 || w == -EAGAIN) break;
            if (w < 0) { if (recover(s, (int)w)) goto out; break; }
            /* A nonblocking PCM may accept only part of this block. Retain
             * every unaccepted frame across wait/recovery, including EAGAIN. */
            pending -= (unsigned)w; offset += (unsigned)w; av -= w;
        }
    }
out:
    if (!atomic_load(&s->stop)) atomic_store(&s->dead, 1);
    free(buf);
    return NULL;
}

/* ---- opening ---- */
static void roles_from(const snd_pcm_chmap_t *m, unsigned nch, int hdmi, int8_t r[MIX_MAXCH])
{
    memset(r, -1, MIX_MAXCH);
    int any = 0;
    if (m && m->channels == nch) {
        int side = 0;
        for (unsigned c = 0; c < nch; c++) if (m->pos[c] == SND_CHMAP_SL || m->pos[c] == SND_CHMAP_SR) side = 1;
        for (unsigned c = 0; c < nch; c++) {
            int k = -1;
            switch (m->pos[c]) {
            case SND_CHMAP_MONO: if (r[SPK_FL] < 0) r[SPK_FL] = (int8_t)c; if (r[SPK_FR] < 0) r[SPK_FR] = (int8_t)c; any = 1; break;
            case SND_CHMAP_FL: k = SPK_FL; break;   case SND_CHMAP_FR: k = SPK_FR; break;
            case SND_CHMAP_LFE: k = SPK_LFE; break; case SND_CHMAP_FC: k = SPK_FC; break;
            case SND_CHMAP_RL: k = side ? SPK_RLC : SPK_RL; break;   /* with side speakers, rear = back */
            case SND_CHMAP_RR: k = side ? SPK_RRC : SPK_RR; break;
            case SND_CHMAP_SL: k = SPK_RL; break;   case SND_CHMAP_SR: k = SPK_RR; break;
            case SND_CHMAP_RLC: k = SPK_RLC; break; case SND_CHMAP_RRC: k = SPK_RRC; break;
            case SND_CHMAP_RC: if (r[SPK_RLC] < 0) r[SPK_RLC] = (int8_t)c; if (r[SPK_RRC] < 0) r[SPK_RRC] = (int8_t)c; any = 1; break;
            default: break;
            }
            if (k >= 0 && r[k] < 0) { r[k] = (int8_t)c; any = 1; }
        }
        if (any) return;
    }
    /* no channel map: HDMI = CEA slot order (FL FR LFE FC RL RR RLC RRC), others = ALSA order */
    static const int8_t alsa51[6] = { 0, 1, 5, 4, 2, 3 };              /* FL FR RL RR FC LFE */
    static const int8_t alsa71[8] = { 0, 1, 5, 4, 6, 7, 2, 3 };        /* FL FR RL RR FC LFE SL SR */
    if (nch == 1) { r[SPK_FL] = r[SPK_FR] = 0; return; }
    if (hdmi && nch >= 3) { for (unsigned c = 0; c < nch; c++) r[c] = (int8_t)c; return; }
    if (nch == 6) { memcpy(r, alsa51, 6); return; }
    if (nch == 8) { memcpy(r, alsa71, 8); return; }
    r[SPK_FL] = 0; r[SPK_FR] = 1;
    if (nch >= 4) { r[SPK_RL] = 2; r[SPK_RR] = 3; }
}

static void roles_text(const int8_t r[MIX_MAXCH], char *t, size_t n)
{
    static const char *nm[MIX_MAXCH] = { "FL", "FR", "LFE", "FC", "RL", "RR", "RLC", "RRC" };
    size_t k = 0; t[0] = 0;
    for (int i = 0; i < MIX_MAXCH && k + 8 < n; i++) if (r[i] >= 0) k += (size_t)snprintf(t + k, n - k, "%s%s=%d", k ? " " : "", nm[i], r[i]);
}

static unsigned probe_channels(const char *dev)
{
    snd_pcm_t *p; snd_pcm_hw_params_t *hw; unsigned mx = 0;
    if (snd_pcm_open(&p, dev, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) < 0) return 0;
    snd_pcm_hw_params_alloca(&hw);
    if (snd_pcm_hw_params_any(p, hw) >= 0 && snd_pcm_hw_params_get_channels_max(hw, &mx) < 0) mx = 0;
    snd_pcm_close(p);
    return mx;
}

#define read_small read_small_file

static int open_pcm(slot_t *s, const char *dev, unsigned nch, snd_pcm_chmap_t **map)
{
    snd_pcm_hw_params_t *hw; snd_pcm_sw_params_t *sw; int e; unsigned rate = o_rate;
    snd_pcm_uframes_t ps = o_period, bs = (snd_pcm_uframes_t)o_period * o_periods;
    if (s->bt) { ps = 2 * o_period; bs = 10 * (snd_pcm_uframes_t)o_period; }   /* ~100 ms: rides out Wi-Fi/BT jitter */
    if ((e = snd_pcm_open(&s->pcm, dev, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK)) < 0) return e;
    snd_pcm_hw_params_alloca(&hw); snd_pcm_hw_params_any(s->pcm, hw);
    snd_pcm_hw_params_set_access(s->pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    if ((e = snd_pcm_hw_params_set_format(s->pcm, hw, SND_PCM_FORMAT_S16_LE)) < 0 ||
        (e = snd_pcm_hw_params_set_channels(s->pcm, hw, nch)) < 0 ||
        (e = snd_pcm_hw_params_set_rate(s->pcm, hw, rate, 0)) < 0) goto fail;
    snd_pcm_hw_params_set_period_size_near(s->pcm, hw, &ps, 0);
    snd_pcm_hw_params_set_buffer_size_near(s->pcm, hw, &bs);
    if ((e = snd_pcm_hw_params(s->pcm, hw)) < 0) goto fail;
    snd_pcm_hw_params_get_buffer_size(hw, &bs);
    s->pcm_frames = (unsigned)bs;
    snd_pcm_sw_params_alloca(&sw); snd_pcm_sw_params_current(s->pcm, sw);
    snd_pcm_sw_params_set_start_threshold(s->pcm, sw, bs < 2 * o_period ? bs : 2 * o_period);
    snd_pcm_sw_params_set_avail_min(s->pcm, sw, o_period);
    snd_pcm_sw_params(s->pcm, sw);
    *map = snd_pcm_get_chmap(s->pcm);
    return 0;
fail:
    snd_pcm_close(s->pcm); s->pcm = NULL; return e;
}

/* card >= 0: USB card; card < 0: HDMI or Bluetooth slot */
static int open_slot(unsigned o, int card)
{
    slot_t *s = &S[o];
    char devbuf[64], probe[64], cdir[PATH_MAX], tb[256], what[220];
    const char *dev; unsigned mx, nch; snd_pcm_chmap_t *map = NULL; int8_t roles[MIX_MAXCH];
    s->pcm_frames = o_period * o_periods;
    s->fake = test_dev && (card >= 0 || !strcmp(s->dev, "test"));
    if (s->bt) {                               /* stereo; BlueALSA (SBC) takes 16-bit stereo at 44.1/48 kHz via plug */
        dev = s->dev; nch = 2;
        int e = s->fake ? (bt_test_state() > 0 ? 0 : -EHOSTDOWN) : open_pcm(s, dev, nch, &map);
        if (e < 0) {
            if (!s->fail_logged) plat_log("output %u: Bluetooth %s not connected (%s); retrying every %d s (every %d s after a minute)", o, s->probe, snd_strerror(e), BT_RETRY_MS / 1000, BT_SLOW_MS / 1000);
            s->fail_logged = 1; free(map); return -1;
        }
        goto opened;
    }
    if (card >= 0) {
        snprintf(probe, sizeof probe, "hw:%d", card); snprintf(devbuf, sizeof devbuf, "plughw:%d", card); dev = devbuf;
        snprintf(cdir, sizeof cdir, "%s/class/sound/card%d", sysroot, card);
    } else { snprintf(probe, sizeof probe, "%s", s->probe); dev = s->dev; cdir[0] = 0; }
    if (s->fake) {
        mx = 2;
        if (card >= 0) { char p[PATH_MAX + 32]; snprintf(p, sizeof p, "%s/avb_test_channels", cdir); if (!read_small(p, tb, sizeof tb)) mx = (unsigned)atoi(tb);
            snprintf(p, sizeof p, "%s/avb_test_fail", cdir);
            if (!access(p, F_OK)) { if (!s->fail_logged) plat_log("output %u: card %d will not open (test)", o, card); s->fail_logged = 1; return -1; }
            snprintf(p, sizeof p, "%s/avb_test_chmap", cdir); if (!read_small(p, tb, sizeof tb)) map = snd_pcm_chmap_parse_string(tb); }
        else mx = s->want;
    } else mx = probe_channels(probe);
    if (!mx) { free(map); return -1; }
    nch = mx > MIX_MAXCH ? MIX_MAXCH : mx;
    if (card < 0 && s->want && s->want < nch) nch = s->want;
    if (!s->fake) {
        int e = open_pcm(s, dev, nch, &map);
        if (e < 0 && nch > 2) { nch = 2; free(map); map = NULL; e = open_pcm(s, dev, nch, &map); }   /* fall back to stereo */
        if (e < 0) { if (!s->fail_logged) plat_log("output %u: %s: %s", o, dev, snd_strerror(e)); s->fail_logged = 1; free(map); return -1; }
    }
opened:
    roles_from(map, nch, card < 0 && !s->bt, roles); free(map);
    s->nch = nch; s->card = card; s->primed = 0; s->avg = (float)ring_target(s); s->hold = 0; s->aimed = 0; atomic_store(&s->last_pull, 0);
    atomic_store(&s->tail, atomic_load(&s->head));
    atomic_store(&s->stop, 0); atomic_store(&s->dead, 0);
    if (test_cap) { char p[PATH_MAX]; snprintf(p, sizeof p, "%s.%u.raw", test_cap, o); s->cap = fopen(p, "ab"); }
    if (pthread_create(&s->th, NULL, writer, s)) { if (s->pcm) snd_pcm_close(s->pcm); s->pcm = NULL; if (s->cap) fclose(s->cap); s->cap = NULL; return -1; }
    if (o_prio > 0) { struct sched_param sp = { .sched_priority = o_prio }; pthread_setschedparam(s->th, SCHED_FIFO, &sp); }   /* best effort */
    mixer_set_output(o, nch, roles);
    atomic_store(&s->active, 1);
    s->open = 1; s->fail_logged = 0;
    roles_text(roles, tb, sizeof tb);
    if (card >= 0) snprintf(what, sizeof what, "USB port %s card %d", s->port, card);
    else if (s->bt) snprintf(what, sizeof what, "Bluetooth %s (music only)", s->probe);
    else snprintf(what, sizeof what, "HDMI %s", dev);
    plat_log("output %u: %s, %u ch at %u Hz [%s]%s", o, what, nch, o_rate, tb, s->fake ? " (test)" : "");
    return 0;
}

static void close_slot(unsigned o, const char *why)
{
    slot_t *s = &S[o];
    if (!s->open) return;
    atomic_store(&s->active, 0);
    mixer_set_output(o, 0, NULL);              /* sounds sent there are now dropped */
    atomic_store(&s->stop, 1);
    pthread_join(s->th, NULL);
    if (s->pcm) { snd_pcm_drop(s->pcm); snd_pcm_close(s->pcm); s->pcm = NULL; }
    if (s->cap) { fclose(s->cap); s->cap = NULL; }
    s->open = 0;
    plat_log("output %u: gone (%s)", o, why);
}

/* ---- USB scan ---- */
typedef struct { int card; char port[32]; } usbcard_t;
static unsigned scan_usb(usbcard_t *c, unsigned max)
{
    char d[PATH_MAX], p[PATH_MAX + 300], rp[PATH_MAX]; unsigned n = 0;
    snprintf(d, sizeof d, "%s/class/sound", sysroot);
    DIR *dir = opendir(d); if (!dir) return 0;
    struct dirent *e;
    while ((e = readdir(dir)) && n < max) {
        int card; char tail;
        if (sscanf(e->d_name, "card%d%c", &card, &tail) != 1) continue;
        snprintf(p, sizeof p, "%s/%s/device", d, e->d_name);
        if (!realpath(p, rp) || !strstr(rp, "/usb")) continue;
        char *b = strrchr(rp, '/'); b = b ? b + 1 : rp;
        char *colon = strchr(b, ':'); if (!colon) continue;
        size_t L = (size_t)(colon - b); if (L >= sizeof c[n].port) continue;
        memcpy(c[n].port, b, L); c[n].port[L] = 0; c[n].card = card; n++;
    }
    closedir(dir);
    return n;
}
static int port_match(const char *have, const char *want)
{
    size_t L = strlen(want);
    return L && !strncmp(have, want, L) && (have[L] == 0 || have[L] == '.');   /* behind a hub on that socket too */
}

/* ELD can change without an ALSA write error (HDMI/DVI and monitor swaps).
 * Inspect only the configured PCM's card; do not redirect explicit output routes. */
static uint64_t hdmi_eld(const char *pcm,int *audio)
{
    const char *id=strstr(pcm,"CARD=");
    *audio=0;
    if(!id) { *audio=!strcmp(pcm,"test"); return 0; }
    char card[64]; size_t n=strcspn(id+5,",'");
    if(!n || n>=sizeof card) return 0;
    memcpy(card,id+5,n); card[n]=0;
    if(strchr(card,'/')) return 0;
    char pattern[160]; snprintf(pattern,sizeof pattern,"/proc/asound/%s/eld*",card);
    glob_t g={0}; uint64_t hash=1469598103934665603ULL;
    if(!glob(pattern,0,NULL,&g)) for(size_t i=0;i<g.gl_pathc;i++) {
        FILE *f=fopen(g.gl_pathv[i],"r"); char line[256];
        if(!f) continue;
        while(fgets(line,sizeof line,f)) {
            unsigned sad;
            if(sscanf(line,"sad_count %u",&sad)==1 && sad) *audio=1;
            for(char *c=line;*c;c++) hash=(hash^(unsigned char)*c)*1099511628211ULL;
        }
        fclose(f);
    }
    globfree(&g); return hash;
}

static void *monitor(void *a)
{
    (void)a;
    char seen[64][40]; unsigned nseen = 0;
    uint32_t display_epoch = 0;
    uint64_t eld_seen=0;
    int default_seen=-1;
    while (atomic_load(&mon_run)) {
        usbcard_t c[32]; unsigned n = scan_usb(c, 32); uint32_t now = plat_ms();
        for (unsigned i = 0; i < n; i++) {             /* log each USB sound card once */
            char key[40]; snprintf(key, sizeof key, "%d@%s", c[i].card, c[i].port);
            int known = 0; for (unsigned k = 0; k < nseen; k++) if (!strcmp(seen[k], key)) known = 1;
            if (known) continue;
            if (nseen < 64) snprintf(seen[nseen++], sizeof seen[0], "%s", key);
            int out = -1; for (unsigned o = 1; o <= NUSB; o++) if (S[o].used && port_match(c[i].port, S[o].port)) { out = (int)o; break; }
            if (out < 0) plat_log("usb audio: card %d on port %s (not mapped to an output; see -U)", c[i].card, c[i].port);
            else plat_log("usb audio: card %d on port %s -> output %d", c[i].card, c[i].port, out);
        }
        for (unsigned k = 0; k < nseen;) {              /* forget cards that went away */
            int still = 0; for (unsigned i = 0; i < n; i++) { char key[40]; snprintf(key, sizeof key, "%d@%s", c[i].card, c[i].port); if (!strcmp(seen[k], key)) still = 1; }
            if (still) k++; else memmove(seen[k], seen[k + 1], (size_t)(--nseen - k) * sizeof seen[0]);
        }
        for (unsigned o = 1; o <= NUSB; o++) {
            slot_t *s = &S[o]; if (!s->used) continue;
            int card = -1; for (unsigned i = 0; i < n; i++) if (port_match(c[i].port, s->port) && (card < 0 || c[i].card < card)) card = c[i].card;
            if (s->open && atomic_load(&s->dead)) { close_slot(o, "write failed"); s->retry_at = now + 1000; }
            else if (s->open && card != s->card) { close_slot(o, "unplugged"); s->retry_at = now; }
            if (!s->open && card >= 0 && (int32_t)(now - s->retry_at) >= 0 && open_slot(o, card)) s->retry_at = now + 5000;
            if (card < 0) s->fail_logged = 0;
        }
        slot_t *h = &S[HDMI_OUT];
        int hdmi_audio=0;
        if (h->used) {
            uint64_t eld=hdmi_eld(h->probe,&hdmi_audio);
            uint32_t epoch=avbv_display_epoch();
            if ((epoch && epoch!=display_epoch) || (eld_seen && eld!=eld_seen)) {
                display_epoch=epoch;
                close_slot(HDMI_OUT,"HDMI mode changed");
                h->retry_at=now+500; h->fail_logged=0;
            }
            eld_seen=eld;
            if (h->open && atomic_load(&h->dead)) { close_slot(HDMI_OUT, "write failed"); h->retry_at = now + 2000; }
            if (!h->open && (int32_t)(now - h->retry_at) >= 0 && open_slot(HDMI_OUT, -1)) h->retry_at = now + 3000;
        }
        avbv_hdmi_channels(h->open && hdmi_audio?h->nch:0);
        int default_out = h->open && hdmi_audio ? HDMI_OUT : 0;
        mixer_default_output((unsigned)default_out);
        if (default_seen != default_out) {
            plat_log("automatic audio default: output %d (%s); explicit routes preserved",
                     default_out, default_out == HDMI_OUT ? "HDMI" : "primary fallback");
            default_seen = default_out;
        }
        for (int i = 0; i < 10 && atomic_load(&mon_run); i++) usleep(50000);
    }
    return NULL;
}

static void *bt_monitor(void *a)
{
    (void)a;
    slot_t *s = &S[BT_OUT];
    bt_away_since = plat_ms();
    while (atomic_load(&mon_run)) {
        uint32_t now = plat_ms();
        if (s->open && atomic_load(&s->dead)) {
            close_slot(BT_OUT, "disconnected"); s->retry_at = now + 1000; s->fail_logged = 0; atomic_store(&bt_quiet, 0);
            bt_away_since = now;
        }
        if (!s->open && (int32_t)(now - s->retry_at) >= 0) {
            if (open_slot(BT_OUT, -1)) {
                s->retry_at = now + ((uint32_t)(now - bt_away_since) >= BT_SLOW_AFTER ? BT_SLOW_MS : BT_RETRY_MS);
                atomic_store(&bt_quiet, 1);
            } else atomic_store(&bt_quiet, 0);
        }
        for (int i = 0; i < 5 && atomic_load(&mon_run); i++) usleep(50000);
    }
    return NULL;
}

static int is_bdaddr(const char *s)
{
    if (strlen(s) != 17) return 0;
    for (int i = 0; i < 17; i++) {
        char c = s[i];
        if (i % 3 == 2) { if (c != ':') return 0; }
        else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return 0;
    }
    return 1;
}
int outputs_bt_valid(const char *s)
{
    if (!s) return 1;
    if (!strcmp(s, "off") || !strcmp(s, "test") || is_bdaddr(s)) return 1;
    return !strncmp(s, "pcm:", 4) && s[4] && strlen(s) < 140;
}

int outputs_init(unsigned rate, unsigned period, unsigned periods, int rt_prio, const char *usbmap, const char *hdmi,
                 const char *bt)
{
    o_prio = rt_prio > 1 ? rt_prio - 1 : 0;
    o_rate = rate; o_period = period ? period : 441; o_periods = periods < 2 ? 2 : periods;
    if (o_period * 8 > RING) o_period = RING / 8;
    const char *e = getenv("COCOMIXER_TEST_SYSFS"); if (e && *e) sysroot = e;
    e = getenv("COCOMIXER_TEST_USBDEV"); test_dev = e && !strcmp(e, "null");
    e = getenv("COCOMIXER_TEST_SKEW_PPM"); test_ppm = e ? atof(e) : 0;
    e = getenv("COCOMIXER_TEST_OUTCAP"); test_cap = e && *e ? e : NULL;
    if (!usbmap) usbmap = DEF_USBMAP;
    int nusb = 0;
    if (strcmp(usbmap, "off")) {
        const char *p = usbmap;
        for (unsigned o = 1; o <= NUSB && p; o++) {
            const char *q = strchr(p, ','); size_t L = q ? (size_t)(q - p) : strlen(p);
            if (L && L < sizeof S[o].port) { memcpy(S[o].port, p, L); S[o].port[L] = 0; S[o].used = S[o].usb = 1; nusb++; }
            p = q ? q + 1 : NULL;
        }
    }
    if (hdmi && *hdmi && strcmp(hdmi, "off")) {
        slot_t *h = &S[HDMI_OUT]; const char *colon = strchr(hdmi, ':');
        h->want = !strcmp(hdmi, "on") ? 8 : (unsigned)atoi(hdmi);
        if (h->want < 1 || h->want > MIX_MAXCH) h->want = 8;
        const char *pcm = colon ? colon + 1 : HDMI_PCM;
        snprintf(h->probe, sizeof h->probe, "%s", pcm);
        if (!strcmp(pcm, "test")) snprintf(h->dev, sizeof h->dev, "test");
        else snprintf(h->dev, sizeof h->dev, "plug:'%s'", pcm);
        h->used = 1;
    }
    if (bt && *bt && strcmp(bt, "off") && outputs_bt_valid(bt)) {
        slot_t *b = &S[BT_OUT];
        if (!strcmp(bt, "test")) { snprintf(b->probe, sizeof b->probe, "test"); snprintf(b->dev, sizeof b->dev, "test"); }
        else if (!strncmp(bt, "pcm:", 4)) { snprintf(b->probe, sizeof b->probe, "%s", bt + 4); snprintf(b->dev, sizeof b->dev, "plug:'%s'", bt + 4); }
        else {
            for (int i = 0; i < 17; i++) b->probe[i] = (char)(bt[i] >= 'a' && bt[i] <= 'f' ? bt[i] - 32 : bt[i]);
            b->probe[17] = 0;
            snprintf(b->dev, sizeof b->dev, "plug:'bluealsa:DEV=%.17s,PROFILE=a2dp'", b->probe);
        }
        b->used = b->bt = 1;
        mixer_set_out_music_only(BT_OUT, 1);   /* FF ("all outputs") never reaches the headset */
        snd_lib_error_set_handler(alsa_err);   /* only with -a: keeps BlueALSA's retry errors to one per outage */
    }
    if (S[BT_OUT].used)
        plat_log("outputs: USB %s%s, HDMI %s, Bluetooth %s (output %d, music only)", nusb ? "ports " : "off", nusb ? usbmap : "",
                 S[HDMI_OUT].used ? S[HDMI_OUT].probe : "off", S[BT_OUT].dev, BT_OUT);
    else
        plat_log("outputs: USB %s%s, HDMI %s", nusb ? "ports " : "off", nusb ? usbmap : "", S[HDMI_OUT].used ? S[HDMI_OUT].probe : "off");
    if (!nusb && !S[HDMI_OUT].used && !S[BT_OUT].used) return 0;
    mixer_set_sink(sink);
    atomic_store(&mon_run, 1);
    if ((nusb || S[HDMI_OUT].used) && pthread_create(&mon_th, NULL, monitor, NULL) == 0) mon_started = 1;
    if (S[BT_OUT].used && pthread_create(&bt_th, NULL, bt_monitor, NULL) == 0) bt_started = 1;
    return 0;
}

void outputs_shutdown(void)
{
    atomic_store(&mon_run, 0);
    if (mon_started) { pthread_join(mon_th, NULL); mon_started = 0; }
    if (bt_started) { pthread_join(bt_th, NULL); bt_started = 0; }
    for (unsigned o = 1; o < MIX_OUTS; o++) close_slot(o, "exit");
}

unsigned outputs_underruns(void) { unsigned t = 0; for (unsigned o = 1; o < MIX_OUTS; o++) t += atomic_load(&S[o].under); return t; }
unsigned outputs_drift_fixes(void) { unsigned t = 0; for (unsigned o = 1; o < MIX_OUTS; o++) t += atomic_load(&S[o].fixes); return t; }
