/* main_linux.c - AV_Banger daemon avbangerd (formerly SoundBanger / CoCoMixer), Linux platform glue:
 * audio thread (ALSA), music decode thread, UART thread, UNIX-socket
 * control (mixctl), optional hex-on-stdin test mode. */
#define _GNU_SOURCE
#include "mixer.h"
#include "music.h"
#include "protocol.h"
#include "proto1.h"
#include "video_link.h"
#include "chipmus.h"
#include "livechip.h"
#include "events.h"
#include "wav.h"
#include "midi.h"
#include "song.h"
#include "sfbank.h"
#include "plat.h"
#include "alsa_out.h"
#include "outputs_linux.h"
#include "uart_linux.h"
#include "avbmode.h"
#include "modem.h"
#include "dy.h"
#include "chipmus.h"
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <getopt.h>
#include <errno.h>
#include <math.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <dirent.h>
#include <limits.h>
#include <poll.h>
#include <stdatomic.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <linux/serial.h>
#include "store.h"
#include "sfxlib.h"
#include "say.h"
#include "joy.h"
#include "pair.h"
#include "hidin.h"
#include "printer.h"

static volatile sig_atomic_t running = 1;
static pthread_mutex_t cmd_mx = PTHREAD_MUTEX_INITIALIZER; /* serialises command dispatch */
static unsigned rate = 44100, period_ms = 10, periods = 4;
static const char *pcm_dev = "plughw:0", *uart_dev = "auto", *sock_path = "/tmp/cocomixer.sock";
static const char *base = NULL;
static const char *video_option = "off";
static int baud = 38400, use_stdin = 0, no_uart = 0, stats_s = 0, rt_prio = 60;
static unsigned period;
static int limiter = 1;
static int midi_on = 1, midi_poly = 128;
static const char *sf2 = "/usr/share/sounds/sf2/FluidR3_GM.sf2";
static const char *gs_sf2 = NULL, *song_dir = NULL;
static int keep_fonts = 0, live_legacy = 0;
/* v1.0 */
static int proto_v1 = 1, sid_engine = 1, mono = 0, interp = 4, stereo_sep = 60;
static const char *chip_dir = NULL;
/* v1.2: BASIC text mode / AUTO link on the UART (src/avbmode.h) */
/* v1.3: extra outputs (src/outputs_linux.h): USB port map, HDMI */
static const char *usb_map = NULL, *hdmi_out = NULL, *bt_out = NULL;   /* bt: -a, off by default */
static int basic_auto = 1, pulse_ms = 250, basic_idle_s = 0, fast_idle_s = 5, rx_gpio = 15;
static int pulse_idle_ms = 1000;                 /* REV-20: -W 250:1000 = READY every 1 s after 30 s without RX */
#define PULSE_IDLE_AFTER_MS 30000
static volatile unsigned long ready_pulses;      /* REV-20: READY pulses sent (stats line) */
/* REV-17f: modem entered from BASIC keeps READY (Pi TX held in BREAK) so PRINT #-2,"AT+EXIT" from Disk BASIC
 * is not stuck. Modem output toward the CoCo is framed: BREAK lifted, a mark gap, the bytes, transmitter
 * empty, BREAK held again. Not while a call is connected (streaming BBS data: TX stays at mark). */
static int modem_tx_lifted;                      /* BREAK lifted for modem output; hold it again once TX is empty */
static uint32_t modem_tx_done_ms;                /* when the last modem output finished on the wire */
static int modem_ready_held;                     /* we hold BREAK for READY in modem mode */
/* v1.3: CoCoMp3 (DY-SV5W) emulation on the UART link (src/dy.h): -Y auto|on|off, -y inv|uart, -Q DIR, -k */
enum { DY_OFF, DY_AUTO, DY_ON };
static int dy_opt = DY_AUTO, dy_idle_s = 60, dy_inv = 1, dy_dfp = 1, dy_gpio_ok = 0;
static const char *dy_dir = NULL;
static dy_t *dy;
static atomic_int dy_rescan_req;
static uint32_t dy_scanned_ms;
static const dy_backend_t dy_be;
typedef struct { proto_t p0; proto1_t p1; } link_t;
static void link_init(link_t *l, proto_reply_fn fn, void *ctx)
{
    proto_init(&l->p0, fn, ctx);
    proto1_init(&l->p1, (proto1_reply_fn)fn, ctx);
}

static void on_sig(int s) { (void)s; running = 0; }

static void feed(link_t *l, const uint8_t *b, size_t n)
{
    pthread_mutex_lock(&cmd_mx);
    if (proto_v1) for (size_t i = 0; i < n; i++) proto1_feed(&l->p1, b[i], plat_ms());
    else for (size_t i = 0; i < n; i++) proto_feed(&l->p0, b[i], plat_ms());
    pthread_mutex_unlock(&cmd_mx);
}
/* card watch: the mtimes of the card folder, its folders and BASE/music change when files are
 * copied in or removed (deeper folders are picked up on the next COCOMP3 entry) */
static uint64_t dy_card_sig(void)
{
    uint64_t sig = 0; struct stat st; char p[PATH_MAX];
    snprintf(p, sizeof p, "%s/music", base);
    if (!stat(p, &st)) sig += (uint64_t)st.st_mtime * 3 + (uint64_t)st.st_mtim.tv_nsec;
    if (stat(dy_dir, &st)) return sig;
    sig += (uint64_t)st.st_mtime * 7 + (uint64_t)st.st_mtim.tv_nsec + 1;
    DIR *dd = opendir(dy_dir); struct dirent *e;
    while (dd && (e = readdir(dd))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dy_dir, e->d_name);
        if (!stat(p, &st) && S_ISDIR(st.st_mode)) sig += (uint64_t)st.st_mtime * 11 + (uint64_t)st.st_mtim.tv_nsec;
    }
    if (dd) closedir(dd);
    return sig;
}
static atomic_int power_req;              /* 0 = none, 1 = poweroff, 2 = reboot, -1 = running */
static atomic_uint_least32_t power_at_ms; /* delay so CoCo receives the ACK before shutdown */

static int avb_power_allowed(void)
{
    const char *e = getenv("AVB_ALLOW_POWER");
    return e && (e[0] == '1' || !strcasecmp(e, "on") || !strcasecmp(e, "yes"));
}

static int avb_power_request(int reboot)
{
    const char *action = reboot ? "reboot" : "poweroff";
    if (!avb_power_allowed()) {
        plat_log("power: %s rejected (AVB_ALLOW_POWER not enabled)", action);
        return 0;
    }
    int expected = 0;
    atomic_store(&power_at_ms, plat_ms() + 200u);
    if (atomic_compare_exchange_strong(&power_req, &expected, reboot ? 2 : 1))
        plat_log("power: %s requested from CoCo; executing in 200 ms", action);
    return 1;
}

static void avb_power_exec(int reboot)
{
    const char *action = reboot ? "reboot" : "poweroff";
    const char *helper = getenv("AVB_POWER_HELPER");
    pthread_mutex_lock(&cmd_mx);
    mixer_stop_all();
    music_stop();
    song_stop(0);
    pthread_mutex_unlock(&cmd_mx);
    plat_log("power: invoking %s", action);
    if (!helper || !*helper) {
        /* No privilege elevation. The root console listener checks kernel credentials. */
        struct sockaddr_un a = { .sun_family = AF_UNIX };
        memcpy(a.sun_path, "/run/avb-display/request.sock", sizeof "/run/avb-display/request.sock");
        int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        int ok = fd >= 0 && sendto(fd, reboot ? "R" : "P", 1, MSG_DONTWAIT,
                                  (struct sockaddr *)&a, sizeof a) == 1;
        if (fd >= 0) close(fd);
        if (!ok) {
            plat_log("power: broker unavailable");
            atomic_store(&power_req, 0);
        }
        return;
    }
    pid_t pid = fork();
    if (pid < 0) {
        plat_log("power: fork failed: %s", strerror(errno));
        atomic_store(&power_req, 0);
        return;
    }
    if (pid == 0) {
        char *const argv[] = { (char *)helper, (char *)action, NULL };
        execv(helper, argv);
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        plat_log("power: %s helper failed (status=%d)", action, WIFEXITED(st) ? WEXITSTATUS(st) : -1);
        atomic_store(&power_req, 0);
    }
}

static void *monitor_thread(void *a)
{
    (void)a;
    uint64_t sig = dy ? dy_card_sig() : 0; uint32_t sig_ms = plat_ms();
    while (running) {
        if (dy && plat_ms() - sig_ms >= 2000) {
            sig_ms = plat_ms();
            uint64_t s = dy_card_sig();
            if (s != sig) { sig = s; atomic_store(&dy_rescan_req, 1); }
        }
        if (dy && atomic_exchange(&dy_rescan_req, 0)) {      /* card rescan outside the lock, swap inside */
            dy_lib_t *l = dy_scan(dy_dir, &dy_be, NULL);
            pthread_mutex_lock(&cmd_mx);
            unsigned before = dy_count(dy);
            if (l) dy_set_lib(dy, l);
            unsigned after = dy_count(dy);
            pthread_mutex_unlock(&cmd_mx);
            if (l && after != before) plat_log("cocomp3: card %s rescanned: %u tracks", dy_dir, after);
        }
        uint8_t video_event[4];
        avbv_heartbeat(plat_ms());
        for (unsigned i=0; i<32 && avbv_event(video_event); ++i)
            ev_post(video_event[0], video_event[1], video_event[2], video_event[3]);
        pthread_mutex_lock(&cmd_mx);
        if (avbv_maintain(plat_ms()) > 0) plat_log("video: shared-memory ring was removed (logind RemoveIPC?); re-published it, renderer will reattach");
        proto1_monitor_tick(); if (dy) dy_tick(dy); pthread_mutex_unlock(&cmd_mx);
        int preq = atomic_load(&power_req);
        if (preq > 0 && (int32_t)(plat_ms() - atomic_load(&power_at_ms)) >= 0) {
            if (atomic_compare_exchange_strong(&power_req, &preq, -1))
                avb_power_exec(preq == 2);
        }
        usleep(5000);
    }
    return NULL;
}

static void set_rt(const char *who, int prio)
{
    struct sched_param sp = { .sched_priority = prio };
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp))
        plat_log("%s: SCHED_FIFO %d not permitted (run as root/systemd for RT)", who, prio);
    else plat_log("%s: SCHED_FIFO %d", who, prio);
}

static void *audio_thread(void *a)
{
    (void)a;
    int16_t *buf = malloc((size_t)period * 4);
    pthread_setname_np(pthread_self(),"avb-audio");
    set_rt("audio", rt_prio);
    /* Keep the real-time mixer separate from the scheduled-MIDI worker's last CPU. */
    cpu_set_t allowed,one; CPU_ZERO(&allowed);
    if(!pthread_getaffinity_np(pthread_self(),sizeof allowed,&allowed)){
        int cpu=-1;for(int i=0;i<CPU_SETSIZE;i++)if(CPU_ISSET(i,&allowed)){cpu=i;break;}
        const char *v=getenv("AVB_AUDIO_CPU");if(v)cpu=atoi(v);
        if(cpu>=0&&cpu<CPU_SETSIZE&&CPU_ISSET(cpu,&allowed)){
            CPU_ZERO(&one);CPU_SET(cpu,&one);
            if(!pthread_setaffinity_np(pthread_self(),sizeof one,&one))plat_log("audio: mixer CPU %d",cpu);
        }
    }

    /* ALSA null has no hardware clock (also used when no analogue jack exists). */
    int pace = !strcmp(pcm_dev, "null");
    struct timespec origin; uint64_t frames_done = 0;
    FILE *cap = NULL;   /* test only: raw s16le stereo copy of the mix (paced null output only) */
    if (pace) {
        clock_gettime(CLOCK_MONOTONIC, &origin); plat_log("audio: monotonic clock for ALSA null output");
        const char *cp = getenv("COCOMIXER_TEST_CAPTURE");
        if (cp && *cp && (cap = fopen(cp, "wb"))) plat_log("test: capturing mix to %s", cp);
    }
    while (running) {
        mixer_render(buf, period);
        if (alsa_write(buf, period) < 0) { plat_log("alsa write failed"); break; }
        if (cap) { fwrite(buf, 4, period, cap); fflush(cap); }
        if (pace) {
            frames_done += period;
            struct timespec deadline = origin;
            deadline.tv_sec += (time_t)(frames_done / rate);
            deadline.tv_nsec += (long)((frames_done % rate) * 1000000000ULL / rate);
            if (deadline.tv_nsec >= 1000000000L) { deadline.tv_sec++; deadline.tv_nsec -= 1000000000L; }
            while (running && clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, NULL) == EINTR) {}
        }
    }
    if (cap) fclose(cap);
    free(buf);
    return NULL;
}

static void *decode_thread(void *a)
{
    (void)a;
    while (running) if (!music_service()) usleep(2000);
    return NULL;
}

/* ---- UART ---- */
static int uart_fd = -1;
static avbmode_t link_mode;                 /* 1.2 AUTO / FAST / BASIC state of the UART link */
static int link_mode_on;                    /* link_mode initialised (BASIC/AUTO loop) */

/* ---- 1.4 serial port: -d auto (USB adapter first, GPIO UART fallback) and hotplug (docs/SERIAL.md) ----
 * The port is only opened, switched and closed by the UART thread (and main() before it starts).
 * A switch opens the new device and dup2()s it onto the same descriptor number, so uart_fd never
 * changes value. Checked every second (a few readdir()s while on the fallback, one stat() and one
 * ioctl() while on a USB adapter) and at once when a read reports a hang-up. */
#define PORT_CHECK_MS 1000
static int port_mcs7715;
static int port_auto, uart_marks, port_is_gpio, port_is_fallback;
static char port_spec[UART_PATH];           /* explicit device (-d PATH / name, or AVB_SERIAL) */
static char port_path[UART_PATH], port_real[UART_PATH];
static dev_t port_rdev;
static volatile int port_down;              /* no usable port: writes are skipped */
static int port_dead;                       /* the reader saw a hang-up / I/O error */
static uint32_t port_checked;
static struct { char path[UART_PATH]; uint32_t ms; unsigned n; } port_failed[4];   /* ports that would not open */
static int port_failed_find(const char *path, int add)
{
    int old = 0;
    for (int i = 0; i < 4; i++) {
        if (!strcmp(port_failed[i].path, path)) return i;
        if (port_failed[i].ms < port_failed[old].ms) old = i;
    }
    if (!add) return -1;
    snprintf(port_failed[old].path, sizeof port_failed[old].path, "%s", path); port_failed[old].n = 0;
    return old;
}

/* REV-20: say which USB adapter this is, whether the kernel recovers its bulk-in stalls, and warn about MosChip */
static void port_adapter_notes(const char *path)
{
    unsigned vid = 0, pid = 0;
    port_mcs7715 = !uart_marks && !strncmp(path, "/dev/pts/", 9) && getenv("COCOMIXER_TEST_MCS7715");
    if (uart_usb_ids(path, &vid, &pid)) return;
    port_mcs7715 = vid == 0x9710 && pid == 0x7715;
    int mos = vid == 0x9710 && (pid == 0x7715 || pid == 0x7720);
    if (strstr(path, "ttyACM") || uart_is_acm(path)) {         /* cdc_acm clears bulk-in stalls itself */
        plat_log("serial: USB adapter %04x:%04x (cdc_acm); kernel bulk-in stall recovery on (cdc_acm)", vid, pid);
        return;
    }
    int rec = uart_stall_recovery(mos ? "mos7720" : "usbserial");
    plat_log("serial: USB adapter %04x:%04x; kernel bulk-in stall recovery %s", vid, pid,
             rec ? "on (REV-20 modules)" : "off (stock modules: one USB stall stops receive until the port is reopened)");
    if (mos)
        plat_log("serial: WARNING: MosChip MCS77%02x adapter (%04x:%04x): known to lose receive after a USB stall%s; "
                 "a PL2303 or FTDI adapter is recommended (docs/SERIAL.md)", pid & 0xff, vid, pid,
                 rec ? " (recovered by the REV-20 mos7720 module)" : " and the stock mos7720 driver never recovers");
}

/* open path and make it the port; returns >= 0, -1 (error) or -2 (busy) */
static int port_use(const char *path, int fallback, const char *why)
{
    int fd = uart_open(path, baud, uart_marks);
    if (fd < 0) {                           /* retried after 3 s (udev may still be setting the group), then every 30 s */
        int i = port_failed_find(path, 1);
        port_failed[i].n++; port_failed[i].ms = plat_ms(); return fd;
    }
    struct stat st; char rp[PATH_MAX];
    if (fstat(fd, &st)) st.st_rdev = 0;
    if (uart_fd >= 0 && !port_down && !port_dead) {     /* leaving a working port: release it cleanly */
        uart_set_break(uart_fd, 0); ioctl(uart_fd, TIOCNXCL);
    }
    if (uart_fd >= 0 && fd != uart_fd) { dup2(fd, uart_fd); close(fd); } else uart_fd = fd;
    snprintf(port_path, sizeof port_path, "%s", path);
    const char *real = realpath(path, rp) && strlen(rp) < sizeof port_real ? rp : path;
    memmove(port_real, real, strnlen(real, sizeof port_real - 1)); port_real[strnlen(real, sizeof port_real - 1)] = 0;
    port_rdev = st.st_rdev; port_dead = 0; port_down = 0;
    int f = port_failed_find(path, 0); if (f >= 0) port_failed[f].path[0] = 0;
    port_is_gpio = uart_is_gpio_uart(path); port_is_fallback = fallback;
    int same = !strcmp(port_path, port_real);
    plat_log("serial: using %s%s%s (%s%s; %s)", port_path, same ? "" : " -> ", same ? "" : port_real,
             port_is_gpio ? "GPIO UART" : fallback ? "fallback port" : port_auto ? "USB serial adapter" : "explicit device",
             port_auto ? ", auto" : "", why);
    port_adapter_notes(path);                                   /* REV-20 */
    return uart_fd;
}
static int port_alive(void)
{
    if (uart_fd < 0 || port_down || port_dead) return 0;
    struct stat st; int n;
    if (stat(port_real, &st) || st.st_rdev != port_rdev) return 0;      /* node removed or replaced */
    return ioctl(uart_fd, FIONREAD, &n) == 0;                           /* a hung-up tty says EIO */
}
static void port_lost(const char *why)
{
    if (port_down) return;
    plat_log("serial: lost %s (%s)", port_path, why);
    port_down = 1;
}
static int port_try(const char *path)       /* do not hammer a port that just failed to open */
{
    int i = port_failed_find(path, 0);
    return i < 0 || plat_ms() - port_failed[i].ms >= (port_failed[i].n <= 1 ? 3000u : 30000u);
}
/* 1 = a (new) port was opened: the caller resets its link state */
static int port_service(void)
{
    port_checked = plat_ms();
    int alive = port_alive();
    if (alive && !(port_auto && port_is_fallback)) return 0;    /* a USB adapter, or the explicit device: keep it */
    if (!alive) port_lost(port_dead ? "unplugged or hung up" : "device gone");
    if (!port_auto) {
        char p[UART_PATH];
        if (uart_resolve(port_spec, p, sizeof p) == 0 && port_try(p)) return port_use(p, 0, "it is back") >= 0;
        return 0;
    }
    uart_cand_t c[16]; int n = uart_candidates(c, 16);
    for (int i = 0; i < n; i++) {
        if (alive && (c[i].fallback || !strcmp(c[i].real, port_real))) return 0;   /* nothing better than the fallback */
        if (!port_try(c[i].path)) continue;
        if (port_use(c[i].path, c[i].fallback, alive ? "adapter plugged in" : c[i].fallback ? "falling back" : "next adapter") >= 0) return 1;
    }
    return 0;
}
static void port_reader_error(ssize_t n)    /* read() returned n <= 0 after POLLIN/POLLHUP */
{
    if (n == 0 || errno == EIO || errno == ENODEV || errno == ENXIO || errno == EBADF) port_dead = 1;
}
/* 1.4 BASIC answers (CAPS2 0200). A question in a BASIC line (WHERE / HIT / HITTILE / TILEAT) is a
 * frame 13 query; its reply is kept here (the last one of the line wins) and sent once the line is done,
 * outside the command lock: TX leaves BREAK (the line goes to mark, BUSY for PRINT #-2), 20 ms later
 * FF + the reply frame at the BASIC speed, then BREAK (READY) again. The CoCo reads it with the AVBRX
 * helper (coco/basic/AVBRX.ASM), which waits for mark, skips FF and takes 7E len cmd data chk. */
#define BASIC_ANSWER_GAP_MS 20
static uint8_t basic_answer[64];
static unsigned basic_answer_n;
/* REV-21 D4: when the question that produced the pending answer reached the Pi (plat_ms). The CoCo's AVBRX
 * waits about 1.17 s at 0.89 MHz (0.58 s at 1.79 MHz) for the first byte; an answer sent later than that
 * is read by the NEXT question (the 1 Dec 2026 "16 PAIRED DEVICE(S)" / NO PAIR ANSWER cascade). So an
 * answer older than basic_answer_max_ms (AVB_BASIC_ANSWER_MAX_MS, default 500) is dropped and logged;
 * the CoCo sees -32768 and asks again. Slow handlers (over 200 ms) are logged too. */
static uint32_t basic_rx_ms;                 /* arrival estimate of the bytes being parsed now */
static uint32_t basic_answer_rx_ms;          /* ... of the line whose answer is pending */
static unsigned basic_answer_max_ms = 500;
#define BASIC_SLOW_HANDLER_MS 200
/* 1.4 WAIT SFX (CAPS2 0800): the line's frame 15 asks which sfx to wait for; after the line (and after
 * any answer) TX leaves BREAK, so the CoCo's next PRINT #-2 character waits (BUSY), until no one-shot voice
 * of that sfx (or any sfx) plays, at most WAIT_SFX_MAX_MS; then BREAK (READY) again. Nothing is sent. */
#define WAIT_SFX_MAX_MS 10000
static int basic_wait = -2;                  /* -2 none, -1 any sfx, 0-255 that sfx */
static void basic_wait_flush(void)
{
    int s = basic_wait;
    if (s == -2) return;
    basic_wait = -2;
    if (port_down || uart_fd < 0 || avbmode_mode(&link_mode) != AVBM_BASIC) return;
    unsigned max = WAIT_SFX_MAX_MS; const char *e = getenv("AVB_WAIT_SFX_MAX_MS");
    if (e && atoi(e) > 0) max = (unsigned)atoi(e);
    uint32_t t0 = plat_ms(); int held = 0;
    for (;;) {
        pthread_mutex_lock(&cmd_mx);
        unsigned busy = mixer_sfx_busy(s, NULL);
        pthread_mutex_unlock(&cmd_mx);
        if (!busy) break;
        if (!held) { uart_set_break(uart_fd, 0); held = 1; }
        if (plat_ms() - t0 >= max) { plat_log("BASIC: WAIT SFX gave up after %u ms", max); break; }
        usleep(5000);
    }
    if (held) {
        plat_log("BASIC: WAIT SFX %d done after %u ms", s, (unsigned)(plat_ms() - t0));
        avbmode_touch(&link_mode, plat_ms());   /* the CoCo was held BUSY: BASIC idle counts from here */
        if (avbmode_break(&link_mode)) uart_set_break(uart_fd, 1);
    }
}
/* BASIC TX/RX byte log: off by default (AVB_LOG_BASIC=1/on/yes turns it on). */
static int basic_trace(void)
{
    const char *e = getenv("AVB_LOG_BASIC");
    if (e && (e[0] == '1' || !strcasecmp(e, "on") || !strcasecmp(e, "yes"))) return 1;
    return 0;
}
static void basic_hex(char *dst, size_t dstn, const uint8_t *b, unsigned n)
{
    size_t o = 0;
    unsigned i;
    if (!dstn) return;
    for (i = 0; i < n && o + 3 < dstn; i++)
        o += (size_t)snprintf(dst + o, dstn - o, "%02X%s", b[i], (i + 1 < n) ? " " : "");
    dst[o < dstn ? o : dstn - 1] = 0;
}
static long ts_us(const struct timespec *a, const struct timespec *b)
{
    return (long)(b->tv_sec - a->tv_sec) * 1000000L + (b->tv_nsec - a->tv_nsec) / 1000;
}

static void basic_answer_flush(void)
{
    unsigned n = basic_answer_n;
    if (!n) { basic_wait_flush(); return; }
    basic_answer_n = 0;
    if (port_down || uart_fd < 0 || avbmode_mode(&link_mode) != AVBM_BASIC) {
        plat_log("BASIC: answer %02X (%u bytes) not sent: the link is not in BASIC mode (%s)", n > 2 ? basic_answer[2] : 0, n,
                 avbmode_name(avbmode_mode(&link_mode)));
        return;
    }
    {   uint32_t age = plat_ms() - basic_answer_rx_ms;
        if (basic_answer_max_ms && age > basic_answer_max_ms) {
            plat_log("BASIC: answer %02X (%u bytes) dropped: %u ms after its line (the CoCo stopped listening; "
                     "it would be read as the answer to the next question)", n > 2 ? basic_answer[2] : 0, n, (unsigned)age);
            basic_wait_flush();
            return;
        }
    }
    int bd = avbmode_baud(&link_mode);
    uint8_t out[sizeof basic_answer + 1];
    out[0] = 0xFF; memcpy(out + 1, basic_answer, n);
    uart_set_break(uart_fd, 0);
    usleep(BASIC_ANSWER_GAP_MS * 1000);
    struct timespec t0, tw, td, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    if (write(uart_fd, out, n + 1) < 0) plat_log("uart write: %s", strerror(errno));
    clock_gettime(CLOCK_MONOTONIC, &tw);
    tcdrain(uart_fd);
    clock_gettime(CLOCK_MONOTONIC, &td);
    /* USB adapters may report drained while bytes are still on the wire: wait for the frame time too */
    long need_us = (long)((n + 1) * 11 + 2) * 1000000L / (bd > 0 ? bd : 600);
    /* REV-12: BREAK (READY) cuts off the byte on the wire, and a USB adapter starts sending late: the 36-byte HISCORE i
     * answer (two 32-byte USB writes on the MCS7715; the write is tcdrain-complete when the adapter has taken it) lost
     * its last bytes, so the AVBRX reader saw no checksum (-32768 = "NO ANSWER"). Short answers fit in the slack by
     * luck. On a USB adapter: 5 ms plus 1.5 ms per extra 32-byte write, then wait for the transmitter to be empty. */
    if (!port_is_gpio) need_us += 5000 + 1500L * (long)(((n + 1) + 31) / 32 - 1);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    long spent = (long)(t1.tv_sec - t0.tv_sec) * 1000000L + (t1.tv_nsec - t0.tv_nsec) / 1000;
    if (spent < need_us) usleep((useconds_t)(need_us - spent));
    if (!port_is_gpio) {                                   /* TIOCSERGETLSR: TEMT = shift register empty (mos7720, pl2303, ftdi ...) */
        for (int k = 0; k < 30; k++) {
            unsigned int lsr = 0;
            if (ioctl(uart_fd, TIOCSERGETLSR, &lsr) != 0 || (lsr & TIOCSER_TEMT)) break;
            usleep(1000);
        }
    }
    if (basic_trace()) {
        char hex[200];
        clock_gettime(CLOCK_MONOTONIC, &t1);
        basic_hex(hex, sizeof hex, out, n + 1);
        plat_log("BASIC: answer %02X %u bytes at %d baud tx=%s write=%ld us tcdrain=%ld us ready=%ld us",
                 n > 2 ? out[3] : 0, n + 1, bd, hex,
                 ts_us(&t0, &tw), ts_us(&tw, &td), ts_us(&t0, &t1));
    }
    if (avbmode_break(&link_mode)) uart_set_break(uart_fd, 1);
    basic_wait_flush();
}
static void uart_reply(void *ctx, const uint8_t *b, unsigned n)
{
    int fd = *(int *)ctx;
    if (port_down) return;
    if (basic_auto && proto_v1 && link_mode_on && avbmode_mode(&link_mode) == AVBM_BASIC) {
        if (n == 8 && (b[2] == F1_SFXWAIT || b[2] == F1_SFXLIB)) { basic_wait = b[5] ? -1 : b[6]; return; }   /* WAIT SFX / WAIT SFX 'NAME': hold, don't send */
        if (n <= sizeof basic_answer) { memcpy(basic_answer, b, n); basic_answer_n = n; basic_answer_rx_ms = basic_rx_ms; }
        return;
    }
    /* Replies only happen in AUTO/FAST, where the TX is never held in BREAK; make sure anyway */
    if (basic_auto && proto_v1 && avbmode_break(&link_mode)) uart_set_break(fd, 0);
    if (write(fd, b, n) < 0) plat_log("uart write: %s", strerror(errno));
}
static void lm_set_baud(void *ctx, int b) { (void)ctx; if (uart_set_baud(uart_fd, b)) plat_log("uart: baud %d failed", b); }
static void lm_set_break(void *ctx, int on) { (void)ctx; uart_set_break(uart_fd, on); }
static void lm_pulse(void *ctx)
{
    static unsigned skips;
    (void)ctx;
    /* Never pulse while the CoCo may be waiting for a reply: skip if bytes are queued or the
     * RX pin was active in the last 3 ms (a query that the tty has not delivered yet).
     * After 2 s of skips, pulse anyway (stuck-low pin or a CoCo that never stops sending). */
    if ((uart_input_pending(uart_fd) || (port_is_gpio && !uart_rx_quiet(3000))) && ++skips < 8) return;   /* RX guard: GPIO UART only */
    skips = 0;
    uart_pulse(uart_fd, 100);
    ready_pulses++;
}
static int lm_proto(void *ctx, const uint8_t *b, unsigned n)
{
    link_t *l = ctx;
    uint32_t h0 = plat_ms();
    pthread_mutex_lock(&cmd_mx);
    uint32_t ran = l->p1.good + l->p1.shorts, sa = l->p1.stopall;
    int mode = avbmode_mode(&link_mode), switched = 0;
    int native = (mode == AVBM_FAST || mode == AVBM_AUTO) && avbmode_baud(&link_mode) == 38400;
    for (unsigned i = 0; i < n; i++) {
        if (!native) { proto1_feed(&l->p1, b[i], plat_ms()); continue; }
        unsigned len = proto1_feed_uart(&l->p1, b[i], plat_ms());
        if (!len) continue;
        /* UART parser state belongs to this thread. Device callbacks can
         * take cmd_mx, so never call them under the parser lock. */
        pthread_mutex_unlock(&cmd_mx);
        switched = avbmode_control(&link_mode, l->p1.data, len, b+i+1, n-i-1);
        pthread_mutex_lock(&cmd_mx);
        if (switched) break; /* link layer owns the remaining bytes */
    }
    int r = (l->p1.good + l->p1.shorts != ran ? AVBM_PROTO_RAN : 0) | (l->p1.stopall != sa ? AVBM_PROTO_STOPALL : 0);
    pthread_mutex_unlock(&cmd_mx);
    {   uint32_t took = plat_ms() - h0;                /* REV-21 D4: name a slow handler (frame cmd byte) */
        if (took > BASIC_SLOW_HANDLER_MS && avbmode_mode(&link_mode) == AVBM_BASIC)
            plat_log("BASIC: slow handler: frame %02X took %u ms", n > 2 ? b[2] : 0, (unsigned)took);
    }
    /* WAIT SFX: hold here, before the next line already in the buffer runs (a CoCo honours BUSY, but its
     * first character may already be on the way, and a USB adapter delivers bytes in chunks) */
    if (basic_wait != -2) basic_answer_flush();
    return r | switched;
}
static void lm_proto_reset(void *ctx) { link_t *l = ctx; pthread_mutex_lock(&cmd_mx); proto1_reset(&l->p1); pthread_mutex_unlock(&cmd_mx); }
static void lm_log(void *ctx, const char *m) { (void)ctx; plat_log("%s", m); }
/* Screen state at the edges of a BASIC program. RESET is link-level, so without this a program's FADE OUT / TINT / sprites /
 * palette stayed for the next program (AVBSCENE: black second run, 2 Dec 2026).
 *   RESET: VRESET (40 00): clear the scene, sprites, paths, windows, FADE and TINT; restore the bank's mode, palette and map.
 *   new session: FADE IN 0 + TINT OFF only (a program stopped with BREAK never sent RESET; its first lines can be lost). */
static void lm_event(void *ctx, int ev)
{
    static const uint8_t vreset[] = { 0x00 }, fade_in[] = { 0x05, 0x00, 0x00 }, tint_off[] = { 0x0B, 0x00, 0x00, 0x00, 0x00 };
    (void)ctx;
    if (ev == AVBM_EV_RESET) { avbv_send(plat_ms(), 0x40, vreset, sizeof vreset); return; }
    if (ev == AVBM_EV_POWEROFF) { avb_power_request(0); return; }
    if (ev == AVBM_EV_REBOOT) { avb_power_request(1); return; }
    avbv_send(plat_ms(), 0x40, fade_in, sizeof fade_in);
    avbv_send(plat_ms(), 0x40, tint_off, sizeof tint_off);
}

/* ---- 1.3 CoCoMp3: DY frames from the link, replies, music backend ---- */
#define DY_BIT_NS 104000u              /* the CoCo bit-banger's bit: 93 cycles at 0.894886 MHz (9615 baud) */
static void dy_reply(void *ctx, const uint8_t *b, unsigned n)
{
    (void)ctx;
    if (uart_fd < 0 || port_down) return;
    if (dy_inv && dy_gpio_ok && port_is_gpio && uart_send_inverted(uart_fd, b, n, DY_BIT_NS, 2) == 0) return;
    int brk = avbmode_break(&link_mode);          /* normal polarity (-y uart, or no GPIO access) */
    if (brk) uart_set_break(uart_fd, 0);
    if (write(uart_fd, b, n) < 0) plat_log("uart write: %s", strerror(errno));
    if (brk) { tcdrain(uart_fd); uart_set_break(uart_fd, 1); }
}
static void dyb_play(void *c, const char *path, unsigned tag, int loop, uint32_t start)
{ (void)c; proto1_note_user_stop(1 /* stream */); music_play_file(path, tag, loop, start); }
static void dyb_stop(void *c) { (void)c; proto1_note_user_stop(1 /* stream */); music_stop(); }
static void dyb_pause(void *c) { (void)c; music_pause(); }
static void dyb_resume(void *c) { (void)c; music_resume(); }
static int dyb_state(void *c) { (void)c; return music_state(); }
static uint32_t dyb_pos(void *c) { (void)c; return music_pos_ms(); }
static uint32_t dyb_ended(void *c) { (void)c; return music_ended(); }
static void dyb_volume(void *c, unsigned v) { (void)c; mixer_set_music_vol((uint8_t)v); }
static void dyb_log(void *c, const char *m) { (void)c; plat_log("%s", m); }
static int dyb_track_path(void *c, unsigned t, char *o, unsigned n) { (void)c; return music_track_path(t, o, n); }
static unsigned dyb_tag(void *c) { (void)c; return music_track(); }
static const dy_backend_t dy_be = { dyb_play, dyb_stop, dyb_pause, dyb_resume, dyb_state, dyb_pos, dyb_ended,
                                    dyb_volume, dy_reply, dyb_log, dyb_track_path, dyb_tag };
static void lm_dy_frame(void *ctx, const uint8_t *f, unsigned n) { (void)ctx; pthread_mutex_lock(&cmd_mx); dy_frame(dy, f, n); pthread_mutex_unlock(&cmd_mx); }
static void lm_dy_dfp(void *ctx, const uint8_t *f, unsigned n) { (void)ctx; pthread_mutex_lock(&cmd_mx); dy_dfplayer(dy, f, n); pthread_mutex_unlock(&cmd_mx); }
static void lm_dy_mode(void *ctx, int on)
{
    (void)ctx;
    if (on && plat_ms() - dy_scanned_ms > 30000) { dy_scanned_ms = plat_ms(); atomic_store(&dy_rescan_req, 1); }
}

/* The opt-in binary UART starts at 38400. PARMRK distinguishes BREAK and
 * framing faults from valid zero and FF bytes inside sound/video packets. */
static int rate_enabled, rate_high, rate_exit_pending;
static unsigned mirror_probe;
static int rate_mirror; /* latch until rate reset, including mirror hide/show */
static modem_t md;
static printer_t prn;
static unsigned rate_token, confirm_used, tty_mark;
static uint32_t confirm_start;
/* With BASIC mode on (-A on), the request is only taken while the link is AUTO or FAST at 38400
 * (never from BASIC 600/9600 or CoCoMp3 9600). At 115200 the bytes bypass the link modes, exactly
 * as with -A off; a BREAK, a framing error or a missing confirm brings the link back to AUTO 38400. */
static int rate_link_ok(void)
{
    if (!basic_auto) return 1;
    int m = avbmode_mode(&link_mode);
    return (m == AVBM_AUTO || m == AVBM_FAST) && avbmode_baud(&link_mode) == 38400;
}

static int rate_write(int fd, unsigned cmd, const uint8_t *data, unsigned len)
{
    uint8_t frame[16];
    unsigned size = proto1_build(frame, cmd, data, len);
    for (unsigned pos = 0; pos < size;) {
        ssize_t n = write(fd, frame+pos, size-pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        pos += (unsigned)n;
    }
    return 0;
}

static void rate_request(void *ctx, const uint8_t *d, unsigned count)
{
    int fd = *(int *)ctx;
    if (count != 6) return;
    int accept = !rate_high && rate_link_ok() && !memcmp(d, (uint8_t[]){1,0xc2,0,2,0x17}, 5) && d[5];
    uint8_t ack[] = {accept ? 0 : 1, 1, 0xc2, 0, d[5]};
    if (!accept) { ack[1]=0; ack[2]=0x96; }
    if (rate_write(fd,0x2c,ack,sizeof ack) || !accept || tcdrain(fd)) return;
    /* USB completion is not UART FIFO empty (PL2303 has no tx_empty).
     * Allow the entire nine-byte 8N2 ACK to leave the adapter, plus the
     * existing 2 ms switch margin. Keep the wire format and tokens unchanged.
     */
    const unsigned guard_us = (9u * 11u * 1000000u + 38399u) / 38400u + 2000u;
    struct timespec guard = {0, (long)guard_us * 1000L};
    while (nanosleep(&guard, &guard) && errno == EINTR) {}
    plat_log("uart: LINKRATE ACK token=%02x guard=%u us; switching to 115200", d[5], guard_us);
    if (uart_set_baud(fd,115200)) { plat_log("uart: 115200 switch failed"); return; }
    rate_high=1; rate_token=d[5]; confirm_start=plat_ms(); confirm_used=0;
}

/* Separate legacy handshake; existing CoCo3 frames2C/2D stay unchanged. */
static void rate_legacy(void *ctx, const uint8_t *d, unsigned n)
{
    int fd=*(int *)ctx;
    if (n==1 && d[0]==7) {
        uint8_t status=(rate_token || rate_high==1) ? 3 : 0;
        if (rate_write(fd,0x33,&status,1) || status) return;
        if (rate_high==2) rate_exit_pending=1;
        return;
    }
    int ok=n==5 && d[0]==5 && d[1]==2 && d[2]==0xe1 && d[3]==0x00 && d[4]
        && !rate_high && rate_link_ok();
    uint8_t ack[]={ok ? 0 : 3,n==5 ? d[4] : 0};
    if (rate_write(fd,0x33,ack,2) || !ok || tcdrain(fd)) return;
    struct timespec guard={0,4000000L};
    while (nanosleep(&guard,&guard) && errno==EINTR) {}
    if (uart_set_baud(fd,57600)) {
        plat_log("uart: CoCo2 57600 unavailable");
        (void)uart_set_baud(fd,38400); return;
    }
    rate_high=2;rate_token=d[4];confirm_start=plat_ms();confirm_used=0;
    plat_log("uart: CoCo2 switching to 57600");
}

static int rate_exit_request(void *ctx)
{
    (void)ctx;
    if (!rate_high || rate_token) return 3;
    rate_exit_pending = 1;
    return 0;
}

static void rate_reset(link_t *p)
{
    if (uart_set_baud(uart_fd,38400)) plat_log("uart: restoring 38400 failed");
    else plat_log("uart: recovered startup rate 38400");
    rate_high=0; rate_token=0; confirm_used=0; tty_mark=0; rate_exit_pending=0;
    rate_mirror=0; mirror_probe=0;
    proto1_reset(&p->p1);
}

static void rate_byte(link_t *p, uint8_t b)
{
    if (!tty_mark && b==0xff) { tty_mark=1; return; }
    if (tty_mark==1 && !b) { tty_mark=2; return; }
    if (tty_mark==2) { rate_reset(p); return; }
    tty_mark=0;
    if (!rate_token) {
        uint32_t good = p->p1.good;
        if (rate_mirror) {
            pthread_mutex_lock(&cmd_mx);
            proto1_feed_framed(&p->p1,b,plat_ms());
            pthread_mutex_unlock(&cmd_mx);
        } else feed(p,&b,1);
        /* AVBMIR3 sends six bytes (MIRROR ON) immediately after negotiation.
         * Only opt in on that first frame. Games can use the same opcode
         * later and still need unframed audio. Keep the latch across hide. */
        int first_enable = mirror_probe && --mirror_probe == 0;
        if ((rate_high==2 || first_enable) && !rate_mirror && p->p1.good!=good &&
            p->p1.cmd==0x34 && p->p1.len==2 &&
            p->p1.data[0]==0 && p->p1.data[1]==1) {
            rate_mirror=1;
            plat_log("uart: CoCo%d mirror session requires framed commands", rate_high==2 ? 2 : 3);
        }
        if (rate_exit_pending) {
            /* Reply is five bytes at 115200 8N2. USB drain alone is not
             * physical FIFO empty; preserve its full wire time plus margin. */
            if (tcdrain(uart_fd)) { rate_exit_pending=0; return; }
            struct timespec guard = {0, rate_high==2 ? 3058000L : 2478000L};
            while (nanosleep(&guard, &guard) && errno == EINTR) {}
            plat_log("uart: fast PRINT exit acknowledged at %d",rate_high==2 ? 57600 : 115200);
            rate_reset(p);
        }
        return;
    }
    if (rate_high==2) {
        uint8_t want[]={0x7e,2,0x33,6,rate_token,(uint8_t)-(2+0x33+6+rate_token)};
        if (b!=want[confirm_used]) { confirm_used=(b==0x7e); return; }
        if (++confirm_used==sizeof want) {
            uint8_t ack[]={0,rate_token};
            if (rate_write(uart_fd,0x33,ack,2)) { rate_reset(p); return; }
            rate_token=0;plat_log("uart: CoCo2 57600 confirmed");
        }
        return;
    }
    /* Until confirmation, never dispatch a misclocked byte as audio/video. */
    uint8_t want[]={0x7e,2,0x2d,rate_token,rate_token^255,0xd2};
    if (b!=want[confirm_used]) { confirm_used=(b==0x7e); return; }
    if (++confirm_used==sizeof want) {
        uint8_t ack[]={0,1,0xc2,0};
        if (rate_write(uart_fd,0x2d,ack,sizeof ack)) { rate_reset(p); return; }
        mirror_probe = rate_token == 0x51 ? 6 : 0;
        rate_token=0;
        plat_log("uart: 115200 confirmed, CoCo 3 double speed");
    }
}

/* MCS7715 can deliver BREAK as a plain NOP. At 115200 the four-byte
 * 38400 VERSION query then samples as the burst below. A NOP alone
 * must never disconnect an idle client. Only defer a possible burst,
 * at a command boundary, and replay every byte on a near miss. */
static const uint8_t wake_query[] = {0xe0,0xfc,0,0x1c,0xfc};
static struct { uint32_t zero, first; unsigned armed, used; } wake;

static void wake_flush(link_t *p)
{
    unsigned n = wake.used;
    wake.used = wake.armed = 0;
    for (unsigned i = 0; i < n; ++i) rate_byte(p, wake_query[i]);
}

static void high_read(link_t *p, const uint8_t *b, ssize_t n)
{
    if (n <= 0) return;
    if (port_mcs7715 && link_mode.weak && rate_high == 1 && !rate_token && !tty_mark) {
        uint32_t now = plat_ms();
        if (wake.armed) {
            uint32_t gap = now - wake.zero;
            if ((wake.used ? now - wake.first <= 10 : gap >= 110 && gap <= 230)
                && (size_t)n <= sizeof wake_query - wake.used
                && !memcmp(b, wake_query + wake.used, (size_t)n)) {
                if (!wake.used) wake.first = now;
                wake.used += (unsigned)n;
                return;
            }
            wake_flush(p);
        }
        if (n == 1 && !b[0] && now - p->p1.last_ms >= 40 && proto1_at_boundary(&p->p1, now)) {
            wake.armed = 1;
            wake.zero = now;
        }
    }
    for (ssize_t i = 0; i < n && rate_high; ++i) rate_byte(p, b[i]);
}

/* 1.4: break/framing-error reports on this port are lossy (USB adapters: the PL2303 sends the flag apart
 * from the data, so it gets lost or lands on the wrong byte); AVB_SERIAL_BREAKS=exact|lossy overrides */
static void link_breaks_apply(void)
{
    if (!link_mode_on) return;
    const char *e = getenv("AVB_SERIAL_BREAKS");
    int weak = e && !strcmp(e, "exact") ? 0 : e && !strcmp(e, "lossy") ? 1 : !port_is_gpio;
    avbmode_weak(&link_mode, weak);
    plat_log("link: break reports %s%s", weak ? "lossy: USB adapter rules (READY-synchronised BASIC detection, BASIC listening after BASIC idle)" : "exact (GPIO UART rules)",
             e && *e ? " (AVB_SERIAL_BREAKS)" : "");
}
/* 1.4: after a port switch: a fresh link at the startup speed (BASIC/CoCoMp3 settings unchanged) */
static void port_link_reset(link_t *p)
{
    wake.armed = wake.used = 0;
    rate_mirror=0; mirror_probe=0;
    rate_high = 0; rate_token = 0; confirm_used = 0; tty_mark = 0; rate_exit_pending = 0;
    pthread_mutex_lock(&cmd_mx); proto1_reset(&p->p1); pthread_mutex_unlock(&cmd_mx);
    if (link_mode_on) { avbmode_force(&link_mode, AVBM_AUTO, 0); link_breaks_apply(); }  /* 38400, TX released (-Y on: CoCoMp3 9600) */
    else if (uart_set_baud(uart_fd, baud)) plat_log("uart: baud %d failed", baud);
}
/* every loop turn: 1 = no usable port right now (the caller skips its I/O) */
static int port_tick(link_t *p)
{
    if (port_dead || port_down || plat_ms() - port_checked >= PORT_CHECK_MS) {
        if (port_service()) port_link_reset(p);
        if (port_down) { avbv_serial_ready(1); usleep(200000); return 1; }
    }
    avbv_serial_ready(port_down || port_dead || uart_fd<0 ? 1 : port_is_fallback ? 3 : 2);
    return 0;
}

static void rate_loop(link_t *p)
{
    p->p1.link_legacy=rate_legacy; p->p1.link_rate=rate_request; p->p1.link_exit=rate_exit_request;
    plat_log("uart: 38400 startup, negotiated 115200 enabled");
    while (running) {
        if (port_tick(p)) continue;
        struct pollfd pf={.fd=uart_fd,.events=POLLIN};
        if (rate_token && plat_ms()-confirm_start>=500) rate_reset(p);
        if (poll(&pf,1,rate_token?10:100)<=0) continue;
        if (!(pf.revents & POLLIN)) { port_dead = 1; continue; }
        uint8_t data[256];
        ssize_t count=read(uart_fd,data,sizeof data);
        if (count<=0 && errno!=EINTR && errno!=EAGAIN) { port_reader_error(count); if (!port_dead) { plat_log("uart read: %s",strerror(errno)); usleep(100000); } }
        for (ssize_t i=0;i<count;++i) rate_byte(p,data[i]);
    }
}


static int modem_basic_ready_wanted(void)
{
    return link_mode_on && avbmode_modem_basic_ready(&link_mode) && !modem_online(&md);
}
/* mark gap before modem output after READY was held: 2 bit times, at least 3 ms (USB BREAK off is late) */
static unsigned modem_mark_gap_us(void)
{
    int bd = avbmode_baud(&link_mode);
    unsigned us = bd > 0 ? (unsigned)(2 * 1000000L / bd) : 3000;
    return us < 3000 ? 3000 : us;
}
/* wait until the UART transmitter (and a USB adapter) has sent everything written */
static void modem_tx_drain(unsigned n)
{
    int bd = avbmode_baud(&link_mode);
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    tcdrain(uart_fd);
    long need_us = (long)(n * 10 + 2) * 1000000L / (bd > 0 ? bd : 600);
    if (!port_is_gpio) need_us += 5000 + 1500L * (long)((n + 31) / 32 - 1);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    long spent = (long)(t1.tv_sec - t0.tv_sec) * 1000000L + (t1.tv_nsec - t0.tv_nsec) / 1000;
    if (spent < need_us) usleep((useconds_t)(need_us - spent));
    if (!port_is_gpio) {
        for (int k = 0; k < 30; k++) {
            unsigned int lsr = 0;
            if (ioctl(uart_fd, TIOCSERGETLSR, &lsr) != 0 || (lsr & TIOCSER_TEMT)) break;
            usleep(1000);
        }
    }
}
static void lm_modem_serial(void *ctx, const uint8_t *b, unsigned n)
{
    (void)ctx;
    if (uart_fd < 0 || !n) return;
    if (modem_ready_held || modem_tx_lifted) {          /* REV-17f: lift READY, mark gap, then the bytes */
        uart_set_break(uart_fd, 0);
        modem_ready_held = 0; modem_tx_lifted = 1;
        usleep(modem_mark_gap_us());
    }
    unsigned off = 0;
    while (off < n) {
        ssize_t w = write(uart_fd, b + off, n - off);
        if (w < 0) { if (errno == EINTR) continue; break; }
        if (!w) break;
        off += (unsigned)w;
    }
    if (modem_tx_lifted || modem_basic_ready_wanted()) {
        modem_tx_drain(n);                              /* REV-17f: on the wire before READY may be held (again) */
        modem_tx_done_ms = plat_ms();
    }
}
/* REV-17f: called from the UART loop. Holds READY in modem mode entered from BASIC (command mode), and
 * restores it after modem output once the output has been on the wire for MODEM_READY_BACK_MS. */
#define MODEM_READY_BACK_MS 20
static void modem_ready_sync(void)
{
    if (uart_fd < 0 || port_down) return;
    int want = modem_basic_ready_wanted();
    if (!want) {
        /* a call connected while in modem: back to mark idle. After leaving modem the new mode set TX itself. */
        if ((modem_ready_held || modem_tx_lifted) && avbmode_mode(&link_mode) == AVBM_MODEM) uart_set_break(uart_fd, 0);
        modem_ready_held = 0; modem_tx_lifted = 0;
        return;
    }
    if (modem_ready_held) return;
    if (plat_ms() - modem_tx_done_ms < MODEM_READY_BACK_MS) return;   /* modem output just went out (entry OK too) */
    uart_set_break(uart_fd, 1);
    modem_ready_held = 1; modem_tx_lifted = 0;
}
static void lm_modem_log(void *ctx, const char *msg) { (void)ctx; plat_log("%s", msg); }
static void lm_modem(void *ctx, int ev, const uint8_t *d, unsigned n)
{
    (void)ctx;
    char line[MODEM_LINE];
    switch (ev) {
    case AVBM_MEV_ENTER:
        modem_set_baud(&md, avbmode_baud(&link_mode));
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, d ? d : (const uint8_t *)"", n); line[n] = 0;
        modem_enter(&md, line);
        break;
    case AVBM_MEV_RX:
        modem_rx(&md, d, n);
        if (!modem_active(&md)) avbmode_modem_ended(&link_mode, modem_exit_to_auto(&md));
        break;
    case AVBM_MEV_TICK:
        modem_tick(&md, plat_ms());
        if (!modem_active(&md)) avbmode_modem_ended(&link_mode, modem_exit_to_auto(&md));
        break;
    case AVBM_MEV_BREAK:
        modem_break(&md);
        break;
    case AVBM_MEV_LEAVE:
        modem_leave(&md);
        break;
    }
}


static void lm_printer(void *ctx, int ev, const uint8_t *d, unsigned n)
{
    (void)ctx;
    char line[AVBM_LINE_MAX + 8];
    switch (ev) {
    case AVBM_MEV_ENTER:
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, d ? d : (const uint8_t *)"", n); line[n] = 0;
        printer_enter(&prn, line);
        if (!printer_active(&prn)) avbmode_printer_ended(&link_mode);
        break;
    case AVBM_MEV_RX:
        printer_rx(&prn, d, n);
        if (!printer_active(&prn) && printer_exit_req(&prn)) avbmode_printer_ended(&link_mode);
        break;
    case AVBM_MEV_TICK:
        /* PRINTER DEBUG ON / OFF, sent from BASIC (not a periodic tick) */
        if (n == 2) printer_set_debug(&prn, 1);
        else if (n == 3) printer_set_debug(&prn, 0);
        break;
    case AVBM_MEV_BREAK:
        printer_break(&prn);
        break;
    case AVBM_MEV_LEAVE:
        printer_leave(&prn);
        break;
    }
}

static void *uart_thread(void *a)
{
    (void)a;
    static link_t p; link_init(&p, uart_reply, &uart_fd);
    uint8_t b[256];
    set_rt("uart", rt_prio - 5);
    if (rate_enabled && !basic_auto) { rate_loop(&p); return NULL; }
    if (!(basic_auto && proto_v1)) {        /* 1.1 behaviour: protocol bytes only */
        while (running) {
            if (port_tick(&p)) continue;
            struct pollfd pf = { .fd = uart_fd, .events = POLLIN };
            if (poll(&pf, 1, 200) <= 0) continue;
            if (!(pf.revents & POLLIN)) { port_dead = 1; continue; }
            ssize_t n = read(uart_fd, b, sizeof b);
            if (n > 0) feed(&p, b, (size_t)n);
            else if (errno != EINTR && errno != EAGAIN) { port_reader_error(n); if (!port_dead) { plat_log("uart read: %s", strerror(errno)); usleep(100000); } }
        }
        return NULL;
    }
    static const avbmode_ops_t ops = { lm_set_baud, lm_set_break, lm_pulse, lm_proto, lm_proto_reset, lm_log, lm_modem, lm_printer };
    avbmode_init(&link_mode, &ops, &p, plat_ms()); link_mode_on = 1;
    if (rate_enabled) { p.p1.link_legacy=rate_legacy; p.p1.link_rate = rate_request; p.p1.link_exit = rate_exit_request; plat_log("uart: BASIC mode on, negotiated 115200 enabled from AUTO/FAST 38400"); }
    avbmode_config(&link_mode, (unsigned)pulse_ms, (unsigned)fast_idle_s * 1000u, (unsigned)basic_idle_s * 1000u);
    avbmode_pulse_idle(&link_mode, (unsigned)pulse_idle_ms, PULSE_IDLE_AFTER_MS);     /* REV-20 */
    link_breaks_apply();
    avbmode_event_hook(&link_mode, lm_event, NULL);
    if (dy) {
        static const avbmode_dy_ops_t dops = { lm_dy_frame, lm_dy_dfp, lm_dy_mode };
        avbmode_dy(&link_mode, &dops, dy_opt == DY_ON, dy_opt == DY_ON ? 0u : (unsigned)dy_idle_s * 1000u, dy_inv, dy_dfp);
        plat_log("link: CoCoMp3 (DY-SV5W) %s at 9600, card %s: %u tracks in %u folders; replies %s%s%s",
                 dy_opt == DY_ON ? "always on (-Y on)" : "auto-detected", dy_dir, dy_count(dy), dy_folders(dy),
                 dy_inv ? (dy_gpio_ok ? "inverted on the TX GPIO" : "normal polarity (no TX GPIO)") : "normal polarity (-y uart)",
                 dy_dfp ? "; DFPlayer frames too" : "", dy_opt == DY_ON ? "" : "");
    }
    if (!dy || dy_opt != DY_ON) {
        char bi[48];
        if (basic_idle_s) snprintf(bi, sizeof bi, "BASIC idle %d s", basic_idle_s);
        else snprintf(bi, sizeof bi, "BASIC speed sticky (no idle drop)");     /* REV-16 */
        char pi[48] = "";
        if (pulse_ms && pulse_idle_ms > pulse_ms) snprintf(pi, sizeof pi, ", %d ms after %d s without RX", pulse_idle_ms, PULSE_IDLE_AFTER_MS / 1000);
        plat_log("link: AUTO at %d (BASIC text at 600/9600 detected; READY pulse every %d ms%s; %s, FAST idle %d s)",
                 baud, pulse_ms, pi, bi, fast_idle_s);
    }
    unsigned wait = 1;
    uint32_t proc_start = plat_ms(), proc_mid = proc_start, proc_end = proc_start;     /* REV-21 D4: last read+parse spell */
    {   const char *e = getenv("AVB_BASIC_ANSWER_MAX_MS");
        if (e && *e) basic_answer_max_ms = (unsigned)atoi(e);  /* 0 = never drop */
    }
    while (running) {
        if (port_tick(&p)) { wait = 1; continue; }
        if (rate_high) {                    /* 115200, or waiting for its confirm: link modes bypassed */
            struct pollfd hp = { .fd = uart_fd, .events = POLLIN };
            if (rate_token && plat_ms() - confirm_start >= 500) rate_reset(&p);
            else {
                int ready = poll(&hp, 1, wake.used ? 4 : rate_token ? 10 : 100);
                if (ready < 0) continue;
                if (!ready && wake.used == sizeof wake_query) {
                    /* Quiet tail excludes a matching prefix in a longer write.
                     * Run VERSION through the normal parser, including PARMRK
                     * escaping, so the very first request gets a real reply. */
                    static const uint8_t version[] = {0x7e,0,1,0xff,0xff};
                    wake.armed = wake.used = 0;
                    rate_reset(&p);
                    avbmode_reconnect(&link_mode, plat_ms());
                    avbmode_rx(&link_mode, version, sizeof version, plat_ms());
                    plat_log("uart: MCS7715 recovered 38400 VERSION after unmarked BREAK");
                    wait = 1;
                    continue;
                }
                if (!ready) {
                    if (wake.used && plat_ms() - wake.first >= 10) wake_flush(&p);
                    continue;
                }
                if (!(hp.revents & POLLIN)) { port_dead = 1; continue; }
                ssize_t n = read(uart_fd, b, sizeof b);
                if (n <= 0 && errno != EINTR && errno != EAGAIN) { port_reader_error(n); if (!port_dead) { plat_log("uart read: %s", strerror(errno)); usleep(100000); } }
                high_read(&p, b, n);
            }
            if (!rate_high) { wake.armed = wake.used = 0; avbmode_reconnect(&link_mode, plat_ms()); wait = 1; }
            continue;
        }
        struct pollfd pfs[6]; int np = 0, uart_i = 0, want_out = 0;
        pfs[np].fd = uart_fd; pfs[np].events = POLLIN; pfs[np].revents = 0; uart_i = np++;
        if (avbmode_mode(&link_mode) == AVBM_MODEM) {
            int fds[4]; unsigned nf = modem_fds(&md, fds, 4, &want_out);
            if (want_out) pfs[uart_i].events |= POLLOUT;
            for (unsigned i = 0; i < nf && np < 6; i++) { pfs[np].fd = fds[i]; pfs[np].events = POLLIN; pfs[np].revents = 0; np++; }
            if ((int)wait > 10) wait = 10;
        }
        int r = poll(pfs, np, (int)wait);
        if (r > 0 && (pfs[uart_i].revents & POLLIN)) {
            ssize_t n = read(uart_fd, b, sizeof b);
            if (n > 0) {
                /* REV-21 D4: bytes found waiting right after a slow handler may have arrived while it ran:
                 * count their age from the start of that handler (conservative). Time spent sending an
                 * answer does not count (the CoCo is reading it then, it is not asking). */
                uint32_t now = plat_ms();
                basic_rx_ms = (now - proc_end < 5 && proc_mid - proc_start > 100) ? proc_start : now;
                proc_start = now;
                avbmode_rx(&link_mode, b, (unsigned)n, now);
                proc_mid = plat_ms();
                basic_answer_flush();
                proc_end = plat_ms();
            }
            else if (errno != EINTR && errno != EAGAIN) { port_reader_error(n); if (!port_dead) { plat_log("uart read: %s", strerror(errno)); usleep(100000); } }
        } else if (r > 0 && (pfs[uart_i].revents & (POLLERR | POLLHUP | POLLNVAL))) { port_dead = 1; continue; }
        wait = avbmode_tick(&link_mode, plat_ms());
        basic_answer_flush();
        modem_ready_sync();                              /* REV-17f */
    }
    if (!port_down) { uart_set_break(uart_fd, 0); ioctl(uart_fd, TIOCNXCL); }
    return NULL;
}

/* ---- UNIX socket (mixctl / tests) ---- */
static void sock_reply(void *ctx, const uint8_t *b, unsigned n)
{
    if (send(*(int *)ctx, b, n, MSG_NOSIGNAL) < 0) {}
}
static void *client_thread(void *a)
{
    int fd = (int)(intptr_t)a;
    link_t *lp = malloc(sizeof *lp); if (!lp) { close(fd); return NULL; }
    link_init(lp, sock_reply, &fd);
    uint8_t b[256]; ssize_t n;
    while ((n = recv(fd, b, sizeof b, 0)) > 0) feed(lp, b, (size_t)n);
    close(fd); free(lp);
    return NULL;
}
static void *sock_thread(void *a)
{
    (void)a;
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un u = { .sun_family = AF_UNIX };
    snprintf(u.sun_path, sizeof u.sun_path, "%s", sock_path);
    unlink(sock_path);
    if (bind(s, (struct sockaddr *)&u, sizeof u) || listen(s, 4)) { plat_log("socket %s: %s", sock_path, strerror(errno)); return NULL; }
    chmod(sock_path, 0600);
    plat_log("control socket %s", sock_path);
    while (running) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        pthread_t t; pthread_create(&t, NULL, client_thread, (void *)(intptr_t)c); pthread_detach(t);
    }
    return NULL;
}

/* ---- stdin hex test mode: lines like "AA 20 04 FF 01 C0 00 8F" ---- */
static void stdin_reply(void *ctx, const uint8_t *b, unsigned n)
{
    (void)ctx; printf("<");
    for (unsigned i = 0; i < n; i++) printf(" %02X", b[i]);
    printf("\n"); fflush(stdout);
}
static void *stdin_thread(void *a)
{
    (void)a;
    static link_t p; link_init(&p, stdin_reply, NULL);
    char line[1024];
    while (running && fgets(line, sizeof line, stdin)) {
        uint8_t b[512]; size_t n = 0; char *s = line, *e;
        for (;;) {
            unsigned long v = strtoul(s, &e, 16);
            if (e == s || n >= sizeof b) break;
            b[n++] = (uint8_t)v; s = e;
        }
        feed(&p, b, n);
    }
    return NULL;
}

static void load_sfx(void)
{
    char p[512]; unsigned n = 0;
    for (unsigned i = 0; i < MIX_MAX_SFX; i++) {
        uint32_t fr; snprintf(p, sizeof p, "%s/sfx/%03u.wav", base, i);
        if (access(p, R_OK)) continue;
        int16_t *d = wav_load_resampled(p, rate, &fr);
        if (!d) { plat_log("sfx %s: unsupported/bad wav", p); continue; }
        mixer_set_sfx(i, d, fr); n++;
    }
    plat_log("loaded %u sfx from %s/sfx", n, base);
}

static void usage(void)
{
    fprintf(stderr,
        "avbangerd [opts]\n"
        "  -d DEV    serial port: auto (default: first USB serial adapter in /dev/serial/by-id, else ttyUSB*/ttyACM*,\n"
        "            else /dev/serial0; hotplug: switches within ~2 s), or a device path, or a by-id/by-path name.\n"
        "            With -d auto, env AVB_SERIAL=PATH|NAME picks one device (docs/SERIAL.md)   -b BAUD  (default 38400)\n"
        "  -n        no serial port                          -i       read hex frames from stdin\n"
        "  -s PATH   control socket (default /tmp/cocomixer.sock)\n"
        "  -D PCM    ALSA device (default plughw:0)           -r RATE  22050|44100 (default 44100)\n"
        "  -p MS     period ms (default 10)                  -P N     periods in buffer (default 4)\n"
        "  -B DIR    base dir with sfx/ and music/ (default ~/cocomixer)\n"
        "  -v off|on|/NAME   video shared-memory link (default off)\n"
        "  -S SEC    print stats every SEC seconds            -R PRIO  RT priority (default 60)\n"
        "  -L on|off master-bus peak limiter + voice headroom (default on)\n"
        "  -F PATH   GM soundfont for -l legacy live MIDI and for songs when -G '' (default FluidR3_GM.sf2)\n"
        "  -M on|off General MIDI synth (default on)          -V N     MIDI polyphony (default 128)\n"
        "  -G PATH   song bank (default BASE/soundfonts/AppleGS-vlc-compat.dls; '' = use -F)\n"
        "  -m DIR    song dir (default BASE/songs)             -K       accepted for compatibility\n"
        "  -l vlc|legacy  live MIDI profile: vlc (default) = same calibrated engine and bank as songs;\n"
        "            legacy = pre-v0.5 live synth with the -F soundfont (-V applies to legacy only)\n"
        "  -X 1|0.5  wire protocol: 1 = AV_Banger 1.2 (1.0-compatible, default), 0.5 = legacy CoCoMixer 0.5\n"
        "  -C DIR    chip music dir (default BASE/chip)       -E resid|residfp  SID engine (default resid)\n"
        "  -O mono   start with mono (L+R) output             -T N     tracker interpolation taps 1|2|4|8 (default 4)\n"
        "  -Z PCT    tracker stereo separation 0-200 (default 60)\n"
        "  -A on|off 1.2 BASIC text mode + AUTO link on the UART (default on; off = 1.1 behaviour)\n"
        "  -W MS[:IDLE] READY pulse period in AUTO; IDLE after 30 s without RX (default 250:1000; -W MS = MS always; 0 = none)\n"
        "  -I SEC BASIC idle -> AUTO (default 0 = never: sticky speed, REV-16)\n"
        "  -g PIN    RX GPIO used to guard READY pulses (default 15; -1 = none)\n"
        "  -U MAP    1.3 USB outputs 1-4 by port path (default 1-1.2,1-1.3,1-1.4,1-1.5 = Pi 3; off = none)\n"
        "  -H CH[:PCM]  1.3 HDMI output 8: off (default) | on (= 8) | 2 | 6 | 8 channels [on PCM, default hdmi:CARD=vc4hdmi,DEV=0]\n"
        "  -a ADDR   1.3 Bluetooth output 5 (music only, SBC via BlueALSA): off (default) | AA:BB:CC:DD:EE:FF | pcm:ALSA_PCM\n"
        "  -Y MODE   1.3 CoCoMp3 (DY-SV5W) emulation at 9600: auto[:SEC] (default; detected, back to AUTO after SEC idle,\n"
        "            default 60, 0 = never) | on (always CoCoMp3, UART at 9600 from boot) | off (1.2 link only)\n"
        "  -y inv|uart  CoCoMp3 reply polarity: inv (default, like the CoCoMp3 board: bit-banged on the TX GPIO)\n"
        "            | uart (normal UART polarity, for an external inverter or tests)\n"
        "  -Q DIR    CoCoMp3 card (default BASE/mp3; empty or missing = numbered music/NNN tracks)\n"
        "  -k on|off also accept legacy DFPlayer Mini frames (7E FF 06 .. EF) in CoCoMp3 mode (default on)\n");
}

int main(int argc, char **argv)
{
    int c;
    static char defbase[256];
    snprintf(defbase, sizeof defbase, "%s/cocomixer", getenv("HOME") ? getenv("HOME") : ".");
    base = defbase;
    while ((c = getopt(argc, argv, "d:b:nis:D:r:p:P:B:S:R:L:F:M:V:G:m:l:KhX:C:E:O:T:Z:A:W:I:g:U:H:a:Y:y:Q:k:v:")) != -1) switch (c) {
        case 'd': uart_dev = optarg; break;      case 'b': baud = atoi(optarg); break;
        case 'n': no_uart = 1; break;            case 'i': use_stdin = 1; break;
        case 's': sock_path = optarg; break;     case 'D': pcm_dev = optarg; break;
        case 'r': rate = (unsigned)atoi(optarg); break; case 'p': period_ms = (unsigned)atoi(optarg); break;
        case 'P': periods = (unsigned)atoi(optarg); break; case 'B': base = optarg; break;
        case 'S': stats_s = atoi(optarg); break; case 'R': rt_prio = atoi(optarg); break;
        case 'L': limiter = !(strcmp(optarg, "off") == 0 || strcmp(optarg, "0") == 0); break;
        case 'F': sf2 = optarg; break;
        case 'M': midi_on = !(strcmp(optarg, "off") == 0 || strcmp(optarg, "0") == 0); break;
        case 'G': gs_sf2 = optarg; break;      case 'm': song_dir = optarg; break;
        case 'K': keep_fonts = 1; break;
        case 'l': if (!strcmp(optarg, "legacy")) live_legacy = 1; else if (!strcmp(optarg, "vlc")) live_legacy = 0; else { usage(); return 1; } break;
        case 'V': midi_poly = atoi(optarg); if (midi_poly < 16) midi_poly = 16; break;
        case 'X': proto_v1 = !(strcmp(optarg, "0.5") == 0 || strcmp(optarg, "legacy") == 0); break;
        case 'C': chip_dir = optarg; break;
        case 'E': sid_engine = strcmp(optarg, "residfp") != 0; break;
        case 'O': mono = !strcmp(optarg, "mono"); break;
        case 'T': interp = atoi(optarg); break;
        case 'Z': stereo_sep = atoi(optarg); break;
        case 'A': basic_auto = !(strcmp(optarg, "off") == 0 || strcmp(optarg, "0") == 0); break;
        case 'W': {                                /* REV-20: -W MS[:IDLE_MS] */
            char *c = strchr(optarg, ':');
            pulse_ms = atoi(optarg); if (pulse_ms < 0) pulse_ms = 0;
            pulse_idle_ms = c ? atoi(c + 1) : pulse_ms; if (pulse_idle_ms < 0) pulse_idle_ms = 0;
            break; }
        case 'I': basic_idle_s = atoi(optarg); if (basic_idle_s < 0) basic_idle_s = 0; break;
        case 'g': rx_gpio = atoi(optarg); break;
        case 'U': usb_map = optarg; break;      case 'H': hdmi_out = optarg; break;
        case 'a': if (!outputs_bt_valid(optarg)) { fprintf(stderr, "-a: expected off, a Bluetooth address (AA:BB:CC:DD:EE:FF) or pcm:NAME\n"); return 1; }
                  bt_out = optarg; break;
        case 'Y':
            if (!strncmp(optarg, "auto", 4) && (!optarg[4] || optarg[4] == ':')) { dy_opt = DY_AUTO; if (optarg[4]) dy_idle_s = atoi(optarg + 5); if (dy_idle_s < 0) dy_idle_s = 0; }
            else if (!strcmp(optarg, "on")) dy_opt = DY_ON;
            else if (!strcmp(optarg, "off")) dy_opt = DY_OFF;
            else { fprintf(stderr, "-Y: expected auto[:SEC], on or off\n"); return 1; }
            break;
        case 'y':
            if (!strcmp(optarg, "inv")) dy_inv = 1; else if (!strcmp(optarg, "uart")) dy_inv = 0;
            else { fprintf(stderr, "-y: expected inv or uart\n"); return 1; }
            break;
        case 'v': video_option = optarg; break;
        case 'Q': dy_dir = optarg; break;
        case 'k': dy_dfp = !(strcmp(optarg, "off") == 0 || strcmp(optarg, "0") == 0); break;
        default: usage(); return 1;
    }
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGPIPE, SIG_IGN);

    /* open (and lock) the serial port first: a second daemon must exit before it
     * touches ALSA or the control socket of the running one */
    /* COCOMIXER_TEST_MARKED=1 (tests on a pty): the input already carries FF 00 x marks */
    rate_enabled = proto_v1 && baud==38400 && getenv("AVB_LINK115200") && !strcmp(getenv("AVB_LINK115200"),"1");
    int marks = (rate_enabled || (basic_auto && proto_v1)) && !(getenv("COCOMIXER_TEST_MARKED") && !strcmp(getenv("COCOMIXER_TEST_MARKED"), "1"));
    uart_marks = marks;
    const char *gpio_dev = uart_dev;         /* the device the RX guard / CoCoMp3 TX GPIO belong to */
    if (!no_uart) {
        const char *spec = uart_dev, *env = getenv("AVB_SERIAL");
        if (!strcmp(spec, "auto") && env && *env && strcmp(env, "auto")) { spec = env; plat_log("serial: AVB_SERIAL=%s", env); }
        port_auto = !strcmp(spec, "auto");
        if (port_auto) {
            uart_cand_t cand[16]; int n = uart_candidates(cand, 16), r = -1;
            gpio_dev = uart_fallback_path();
            char list[512] = ""; size_t L = 0;
            for (int i = 0; i < n && L < sizeof list - 1; i++)
                L += (size_t)snprintf(list + L, sizeof list - L, "%s%s", i ? ", " : "", cand[i].path);
            plat_log("serial: auto: %d candidate%s%s%s", n, n == 1 ? "" : "s", n ? ": " : "", list);
            for (int i = 0; i < n && r < 0; i++) {
                r = port_use(cand[i].path, cand[i].fallback, i ? "first choice unavailable" : cand[i].fallback ? "no USB serial adapter" : "first USB serial adapter");
                if (r == -2) return 1;               /* another daemon owns it */
            }
            if (r < 0) { port_down = 1; plat_log("serial: no serial port yet; waiting for a USB serial adapter or %s", gpio_dev); }
        } else {
            gpio_dev = port_spec;
            if (uart_resolve(spec, port_spec, sizeof port_spec)) plat_log("serial: %s not found yet", port_spec);
            int r = port_use(port_spec, 0, "explicit -d / AVB_SERIAL");
            if (r == -2) return 1;
            if (r < 0) { port_down = 1; plat_log("serial: waiting for %s", port_spec); }
        }
        port_checked = plat_ms();
    }
    if (!no_uart && basic_auto && proto_v1) {
        proto1_set_caps_extra(CAP_BASIC);
        if (pulse_ms && rx_gpio >= 0) uart_gpio_open(gpio_dev, rx_gpio);
    }

    if (avbv_start(video_option)) { perror("video link"); return 1; }
    if (strcmp(video_option, "off")) mixer_add_aux_bus(avbv_movie_mix, 1, BUSR_STREAM);
    period = rate * period_ms / 1000;
    if (alsa_open(pcm_dev, &rate, &period, periods)) return 1;
    mixer_init(rate);
    mixer_set_limiter(limiter);
    plat_log("limiter %s", limiter ? "on" : "off");
    store_set_dir(NULL);                         /* 1.4 SAVE / LOAD (CAPS2 1000): AVB_SAVE_DIR or /sbdata/save */
    {   static const modem_ops_t mops = { lm_modem_serial, lm_modem_log };
        modem_init(&md, &mops, NULL);
        modem_set_dir(&md, NULL); }              /* REV-17: /sbdata/modem or AVB_MODEM_DIR */
    {   static const printer_ops_t pops = { lm_modem_log };
        printer_init(&prn, &pops, NULL);
        printer_set_dir(&prn, NULL); }           /* CAPS3 0080: /sbdata/print or AVB_PRINT_DIR */
    store_set_games_dir(NULL);                   /* REV-8 GAME 'NAME' (CAPS3 0001): AVB_GAMES_DIR or /sbdata/games */
    plat_log("save: folder %s, game folders %s/NAME", store_dir(), store_games_dir());
    say_init(rate);                              /* 1.4 SAY (CAPS2 2000): flite / espeak-ng as a separate program */
    joy_init();                                  /* 1.4 JOY (CAPS2 8000): USB gamepads and BLE remotes via evdev */
    pair_init();                                 /* CAPS3 0008: PAIR / frame 2A */
    hidin_init();                                /* CAPS3 0020: KEY / MOUSE / frame 2E */
    static char defgs[600], defsongs[600];
    if (!gs_sf2) { snprintf(defgs, sizeof defgs, "%s/soundfonts/AppleGS-vlc-compat.dls", base); gs_sf2 = defgs; }
    {   /* CAPS3 0200: default.txt, or a missing -G bank falls back to banks.txt, then to -F */
        static char startgs[1100];
        if (gs_sf2[0]) { const char *pick = sfbank_startup(gs_sf2, startgs, sizeof startgs); gs_sf2 = pick ? pick : ""; } }
    /* v0.5: live MIDI uses the song engine and the song bank (same rule as song.c: -G, or -F if -G '') */
    const char *live_bank = live_legacy ? sf2 : (gs_sf2[0] ? gs_sf2 : sf2);
    midi_bank_probe_quiet(live_bank); midi_bank_probe_quiet(gs_sf2);   /* REV-9: a .dls bank is not an error (see midi.h) */
    midi_set_profile(live_legacy);
    if (midi_on && midi_init(live_bank, rate, midi_poly) == 0) {   /* v1.3: two routable buses */
        mixer_add_aux_bus(midi_live_render_add, 1, BUSR_MIDI); mixer_add_aux_bus(midi_song_render_add, 1, BUSR_SONG);
    }
    else plat_log("midi: disabled");
    if (!song_dir) { snprintf(defsongs, sizeof defsongs, "%s/songs", base); song_dir = defsongs; }
    song_init(song_dir, sf2, gs_sf2, keep_fonts);
    if (midi_output_rate()) sfbank_init(gs_sf2[0] ? gs_sf2 : sf2);   /* CAPS3 0200: SOUNDFONT n / frame 32 */
    load_sfx();
    sfxlib_init(rate, base);                      /* named library into RAM; no disk I/O at play time */
    /* v1.0: chip music bus (ducked like songs) and live chips (not ducked) */
    static char defchip[600];
    if (!chip_dir) { snprintf(defchip, sizeof defchip, "%s/chip", base); chip_dir = defchip; }
    ev_init();
    proto1_set_rate(rate);
    proto1_power_hook(avb_power_request);
    chipmus_set_sid_engine(sid_engine); lc_set_sid_engine(sid_engine); chipmus_set_tracker_interp(interp); chipmus_set_stereo_sep(stereo_sep);
    chipmus_init(rate, chip_dir);
    mixer_add_aux_bus(chipmus_render_add, 1, BUSR_CHIP);
    lc_init(rate);
    mixer_add_aux_bus(lc_render_add, 0, BUSR_LIVE);
    mixer_set_mono(mono);
    if (proto_v1) outputs_init(rate, period, periods, rt_prio, usb_map, hdmi_out, bt_out);
    if (proto_v1) plat_log("protocol AV_Banger %d.%d", P1_VERSION_MAJ, P1_VERSION_MIN);
    else plat_log("protocol legacy CoCoMixer 0.5");
    char mdir[512]; snprintf(mdir, sizeof mdir, "%s/music", base);
    music_init(rate, mdir);
    plat_log("music dir %s: %u tracks", mdir, music_track_count());
    /* v1.3 CoCoMp3: only with the 1.2/1.3 link on a real UART (not -A off, not -X 0.5) */
    if (dy_opt != DY_OFF && proto_v1 && basic_auto && !no_uart) {
        static char defdy[600];
        if (!dy_dir) { snprintf(defdy, sizeof defdy, "%s/mp3", base); dy_dir = defdy; }
        dy = dy_new(&dy_be, NULL);
        if (dy) { dy_set_lib(dy, dy_scan(dy_dir, &dy_be, NULL)); dy_scanned_ms = plat_ms(); }
        if (dy_inv) dy_gpio_ok = uart_txinv_open(gpio_dev, 14) == 0;
    } else if (dy_opt == DY_ON) plat_log("CoCoMp3: -Y on ignored (needs the serial port, -A on and protocol 1)");

    pthread_t ta, td, tu, ts, ti;
    pthread_create(&td, NULL, decode_thread, NULL);
    pthread_create(&ta, NULL, audio_thread, NULL);
    pthread_create(&ts, NULL, sock_thread, NULL); pthread_detach(ts);
    if (!no_uart) { pthread_create(&tu, NULL, uart_thread, NULL); pthread_detach(tu); }
    if (use_stdin) { pthread_create(&ti, NULL, stdin_thread, NULL); pthread_detach(ti); }
    pthread_t tm; pthread_create(&tm, NULL, monitor_thread, NULL); pthread_detach(tm);

    unsigned tick = 0;
    while (running) {
        sleep(1);
        if (stats_s && ++tick % (unsigned)stats_s == 0) {
            if (strcmp(video_option,"off")) plat_log("video_drops=%u", avbv_drops());
            struct rusage ru; getrusage(RUSAGE_SELF, &ru);
            plat_log("stats: xruns=%u voices=0x%04X music=%d trk=%u starves=%u clips=%u lim_gr=%.1fdB midi=%s/%uv/%uev song=%d/%u pcm_starves=%u chip=%d/%u@%ums starves=%u live=%u/%u outs_under=%u outs_fix=%u cpu_user=%ld.%03lds sys=%ld.%03lds ready_pulses=%lu",
                     alsa_xruns(), mixer_active_mask(), music_state(), music_track(), music_starves(), mixer_clips(), -20.0 * log10((double)mixer_limiter_min_gain()),
                     midi_ready() ? "ready" : midi_enabled() ? "loading" : "off", midi_active_voices(), (unsigned)midi_events(), song_state(), song_num(), song_buffer_underruns(),
                     chipmus_state(), chipmus_num(), chipmus_pos_ms(), chipmus_starves(), lc_writes(), lc_overflows(), outputs_underruns(), outputs_drift_fixes(),
                     (long)ru.ru_utime.tv_sec, (long)ru.ru_utime.tv_usec / 1000, (long)ru.ru_stime.tv_sec, (long)ru.ru_stime.tv_usec / 1000, ready_pulses);
        }
    }
    hidin_shutdown();
    pair_shutdown();
    joy_shutdown();
    plat_log("exit: xruns=%u starves=%u", alsa_xruns(), music_starves());
    if (uart_fd >= 0 && !port_down) ioctl(uart_fd, TIOCNXCL);   /* the port can be reopened at once */
    pthread_join(ta, NULL);
    outputs_shutdown();
    music_stop(); pthread_join(td, NULL);
    chipmus_shutdown();
    lc_shutdown();
    sfbank_shutdown();
    song_shutdown();
    midi_shutdown();
    alsa_close();
    unlink(sock_path);
    return 0;
}
