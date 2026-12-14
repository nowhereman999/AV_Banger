/* pair.c - BASIC PAIR / frame 2A (CAPS3 0008). GPL-2.0-or-later.
 * No new packages: BlueZ is driven with bluetoothctl / sd-bus when an adapter
 * is present, and never touched when /sys/class/bluetooth has no hci*. A D-Bus
 * KeyboardDisplay agent (libsystemd, already on the Pi) surfaces passkeys and
 * PINs as PAIR statuses 6-8. During a PAIR window the daemon keeps StartDiscovery
 * running until the user accepts a found device; it then stops discovery before
 * Device1.Pair (the Pi 3 BCM chip fails LE connects with ConnectionAttemptFailed
 * while a scan is still running) and retries Pair once on a transient error.
 * PAIR YES also clears discovery_wanted so a PropertiesChanged on the new bond
 * is not treated as a second "already paired, connecting". live_trust_connect
 * runs only once per window. PAIR status polls never run bluetoothctl (and
 * never call run_argv) while holding the pair mutex: readiness is cached at
 * window start, because bluetoothctl show during connect can stall longer than
 * the CoCo's AVBRX first-byte timeout (~1.1 s) and show up as NO PAIR ANSWER.
 * Opening a window never runs live_probe_ready / backend_load / live_window_start
 * on the UART/BASIC-answer thread: pair_cmd returns status 1 immediately and
 * pair_thread does that work. When a bond is observed, status 2 and sticky are
 * published at once (discovery stays off) from Device1.Pair success or
 * AlreadyExists, from a joy/HID claim whose UNIQ/PHYS matches the offered
 * address, or from pair_thread seeing a new bonded device; live_trust_connect
 * and live_window_stop then run on pair_thread, so Trusted is set without
 * blocking the sd-bus or UART threads. pair_done_cb must not take mx twice
 * (a leftover double-lock stalled every later PAIR poll with -32768).
 * Sticky status 2 is held for PAIR_STICKY_HOLD_SEC (default 8, AVB_PAIR_STICKY_HOLD)
 * so a missed AVBRX frame can still be retried; PAIR 0 / FORGET or PAIR KEYBOARD /
 * MOUSE / PAD / KEYS clears it and a typed window command opens immediately.
 * Discovery itself runs on a long-lived sd-bus connection (not a one-shot bluetoothctl scan).
 * A matching HID candidate that is not already bonded is never auto-bonded: status 10 offers the name
 * (wait up to 1 s if BlueZ has only the address so far), PAIR YES starts Device1.Pair, PAIR NO
 * ignores that address and keeps scanning.
 * PAIR KEYBOARD / MOUSE / PAD / KEYS filter by type; plain PAIR accepts any HID.
 * Keyboards are Appearance 0x03C1 or CoD keyboard; mice 0x03C2 or CoD pointing;
 * generic 0x0180 / gamepad / joystick / remotes are PAD, never keyboard.
 * Phones and audio are ignored. A fake backend (AVB_PAIR_FAKE=dir) is used by
 * tools/test_pair.py. Pairing codes are shown on the CoCo only (no SAY). */
#define _GNU_SOURCE
#include "pair.h"
#include "plat.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef AVB_HAVE_SYSTEMD
#include <systemd/sd-bus.h>
#endif

typedef struct { char addr[18]; char name[64]; int connected; } dev_t_;

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static pthread_t thr;
static volatile int running;
static int status = PAIR_ST_IDLE;
static int sticky = 0;                 /* paired/timeout/failed waiting to be read */
static time_t window_end;
static unsigned window_sec = PAIR_WINDOW_SEC;
static char fake_dir[256];
static int use_fake;
static pid_t agent_pid = -1;
static dev_t_ snap[PAIR_MAX_DEV];
static unsigned nsnap;
static int discovery_wanted;           /* window open: keep StartDiscovery up */
static int discovery_on;
static int pairing_busy;               /* one Device1.Pair at a time */
static int pair_tries;                 /* 0 = first Device1.Pair, 1 = already retried */
static char pair_path[256];            /* Device1 object path, kept for a retry */
static int adapter_ok;                 /* last live_probe_ready(); 0 until probed */
static int trust_connect_done;         /* live_trust_connect once per window */
static int start_wanted;               /* pair_thread should open a window */
static int stop_wanted;                /* pair_thread should stop the live window (RESET / close: off the UART thread) */
static unsigned win_gen;               /* bumped on every open and close: a start that sees a new value aborts */
/* Forgets queued by PAIR FORGET i (live / slow backend): pair_thread runs bluetoothctl remove. */
static char forget_q[8][18];
static char forget_qname[8][64];
static unsigned forget_n;
static volatile int cache_dirty = 1;   /* REV-21 D1: reload the paired-list cache soon */
static int forget_now(const char *addr, const char *name);
static int window_ready;               /* 1 once probe/load/start finished */
static time_t sticky_until;            /* hold PAIRED (status 2) until this time */
static unsigned sticky_hold_sec = PAIR_STICKY_HOLD_SEC;
static int is_transient_pair_error(const char *name, const char *msg);
static char tried_addr[PAIR_MAX_DEV][18];
static unsigned ntried;
static unsigned scan_filter = PAIR_FILTER_ANY;
static int found_type;                 /* classifier bits of the offered device */
static char found_addr[18];
static char found_name[64];
static char found_path[256];
static char offered_addr[18];          /* last offered / YES address (survives publish) */
static char offered_name[64];
static char trust_addr[18];            /* background live_trust_connect */
static int post_pair_work;             /* pair_thread: trust+connect and window stop */
static unsigned last_load_n = ~0u;
static time_t last_load_log;
/* Wait briefly for BlueZ Name/Alias before offering status 10 as a MAC address. */
#define PAIR_NAME_WAIT_MS 1000
static char pending_addr[18];
static char pending_name[64];
static char pending_path[256];
static int pending_kind;
static int pending_on;
static struct timespec pending_since;
static int pair_wanted;                /* disc thread should call Device1.Pair */
static int rescan_wanted;              /* disc thread should scan_existing again */
#ifdef AVB_HAVE_SYSTEMD
static pthread_t disc_thr;
static int disc_thr_on;
static sd_bus *disc_bus;
#endif

/* Passkey / PIN shown to BASIC (statuses 6-7) and host-PIN / confirm waiters. */
static unsigned long pin_code;
static unsigned pin_digits;            /* 4 or 6 */
static int agent_wait;                 /* 1 = RequestPinCode/Passkey, 2 = RequestConfirmation */
static int agent_cancel;
static int reply_kind;                 /* 1 = PIN supplied, 2 = YES, 3 = NO */
static unsigned long reply_pin;

#ifdef AVB_HAVE_SYSTEMD
static pthread_t agent_thr;
static int agent_thr_on;
static sd_bus *agent_bus;
#endif

static int adapter_sysfs(void)
{
    DIR *d = opendir("/sys/class/bluetooth");
    if (!d) return 0;
    struct dirent *e; int ok = 0;
    while ((e = readdir(d)))
        if (!strncmp(e->d_name, "hci", 3)) { ok = 1; break; }
    closedir(d);
    return ok;
}

static unsigned window_secs_locked(void)
{
    if (status != PAIR_ST_LISTENING && status != PAIR_ST_PIN
        && status != PAIR_ST_CONFIRM && status != PAIR_ST_NEEDPIN
        && status != PAIR_ST_FOUND) return 0;
    time_t now = time(NULL);
    if (now == (time_t)-1 || now >= window_end) return 0;
    return (unsigned)(window_end - now);
}

static int is_open_status(int st)
{
    return st == PAIR_ST_LISTENING || st == PAIR_ST_PIN
        || st == PAIR_ST_CONFIRM || st == PAIR_ST_NEEDPIN
        || st == PAIR_ST_FOUND;
}

static void extend_window_locked(void)
{
    time_t now = time(NULL);
    if (now == (time_t)-1) return;
    if (window_end < now + (time_t)window_sec)
        window_end = now + (time_t)window_sec;
}

static void pack_status_locked(int16_t out[4])
{
    out[0] = (int16_t)status;
    out[1] = (int16_t)window_secs_locked();
    out[2] = out[3] = 0;
    if (status == PAIR_ST_PIN || status == PAIR_ST_CONFIRM) {
        unsigned dig = pin_digits ? pin_digits : 6;
        unsigned long c = pin_code;
        int16_t hi = (int16_t)(c / 10000);
        if (dig == 6) hi = (int16_t)(hi | 0x80);
        out[2] = hi;
        out[3] = (int16_t)(c % 10000);
    }
}

static int sticky_status(int st)
{
    return st == PAIR_ST_PAIRED || st == PAIR_ST_TIMEOUT || st == PAIR_ST_FAILED;
}

/* Classify a discovered device.
 *  PAIR_FILTER_KBD / MOUSE / PAD bits (combo keyboard+mouse = both bits)
 * -1 = phone or audio/speaker/headset (never offered)
 *  0 = unknown: wait for more properties (HID UUID alone is not enough). */
static int uuid_has(const char *uuids, const char *frag)
{
    if (!uuids || !frag) return 0;
    size_t n = strlen(frag);
    for (const char *p = uuids; *p; p++) {
        if (!strncasecmp(p, frag, n)) return 1;
    }
    return 0;
}

static int pair_hid_kind(unsigned class, unsigned appearance, const char *uuids)
{
    unsigned major = (class >> 8) & 0x1F;
    unsigned apcat = appearance & 0xFFC0;
    int audio_uuid = uuid_has(uuids, "00001108-0000-1000-8000-00805f9b34fb")  /* Headset */
                  || uuid_has(uuids, "0000110b-0000-1000-8000-00805f9b34fb")  /* Audio Sink */
                  || uuid_has(uuids, "0000110a-0000-1000-8000-00805f9b34fb")  /* Audio Source */
                  || uuid_has(uuids, "0000110d-0000-1000-8000-00805f9b34fb")  /* A2DP */
                  || uuid_has(uuids, "0000111e-0000-1000-8000-00805f9b34fb")  /* Handsfree */
                  || uuid_has(uuids, "00001203-0000-1000-8000-00805f9b34fb"); /* Generic Audio */
    if (major == 0x02 || apcat == 0x0040) return -1;          /* phone */
    if (major == 0x04 || apcat == 0x0840 || audio_uuid) return -1; /* audio / speaker */

    int kbd = 0, mouse = 0, pad = 0;
    if (appearance == 0x03C1) kbd = 1;
    else if (appearance == 0x03C2) mouse = 1;
    else if (appearance == 0x0180 || appearance == 0x03C0
          || appearance == 0x03C3 || appearance == 0x03C4
          || (apcat == 0x03C0 && appearance != 0))
        pad = 1;

    if (major == 0x05) {
        if (class & 0x40) kbd = 1;                            /* CoD peripheral keyboard */
        if (class & 0x80) mouse = 1;                          /* CoD peripheral pointing */
        unsigned sub = (class >> 2) & 0x0F;                   /* joystick/gamepad/remote/… */
        if (!kbd && !mouse) {
            if (sub >= 1) pad = 1;
            else pad = 1;                                     /* generic peripheral */
        }
    }

    if (kbd || mouse) return (kbd ? PAIR_FILTER_KBD : 0) | (mouse ? PAIR_FILTER_MOUSE : 0);
    if (pad) return PAIR_FILTER_PAD;
    /* HID/HOGP UUID with no Appearance and no peripheral class: wait for more properties.
     * Never treat a bare UUID as a keyboard (that is how a generic remote would steal). */
    return 0;
}

static int filter_matches(int kind, unsigned filter)
{
    if (kind <= 0) return 0;
    if (!filter) filter = PAIR_FILTER_ANY;
    return (kind & (int)filter) != 0;
}

static void close_window_locked(int st);
static void publish_result_locked(int st);
static void clear_sticky_locked(void);
static int already_tried(const char *addr);
static int in_snap(const char *addr);
static void live_trust_connect(const char *addr);
static void live_trust_connect_once(const char *addr);
static void live_window_stop(void);
static void mark_tried(const char *addr);
static int publish_paired_locked(const char *addr, const char *name, const char *why);
static void hid_claimed_locked(const char *uniq, const char *phys, const char *name);
static void fake_note_device(const char *addr, const char *name);
static void remember_offered_locked(const char *addr, const char *name);

static int looks_like_mac(const char *s)
{
    unsigned i;
    if (!s || strlen(s) != 17) return 0;
    for (i = 0; i < 17; i++) {
        char c = s[i];
        if (i % 3 == 2) {
            if (c != ':' && c != '-') return 0;
        } else if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')))
            return 0;
    }
    return 1;
}

/* 1 if Name/Alias is a useful device name, not empty and not the Bluetooth address. */
static int name_is_real(const char *name, const char *addr)
{
    (void)addr;
    if (!name || !name[0]) return 0;
    if (looks_like_mac(name)) return 0;
    return 1;
}

static void clear_found_locked(void)
{
    found_type = 0;
    found_addr[0] = 0;
    found_name[0] = 0;
    found_path[0] = 0;
    pair_wanted = 0;
    rescan_wanted = 0;
    pending_addr[0] = 0;
    pending_name[0] = 0;
    pending_path[0] = 0;
    pending_kind = 0;
    pending_on = 0;
}

static void offer_found_locked(const char *addr, const char *name, const char *path, int kind)
{
    pending_on = 0;
    pending_addr[0] = 0;
    snprintf(found_addr, sizeof found_addr, "%s", addr);
    snprintf(found_name, sizeof found_name, "%s", name);
    snprintf(offered_addr, sizeof offered_addr, "%s", addr);
    snprintf(offered_name, sizeof offered_name, "%s", name);
    if (path) snprintf(found_path, sizeof found_path, "%s", path);
    else found_path[0] = 0;
    found_type = kind;
    extend_window_locked();
    status = PAIR_ST_FOUND;
    plat_log("pair: found %s (%s), waiting for YES/NO", name, addr);
}

/* Called with mx held. Remember a matching device whose Name is not in yet. */
static void note_pending_locked(const char *addr, const char *name, const char *path, int kind)
{
    snprintf(pending_addr, sizeof pending_addr, "%s", addr);
    snprintf(pending_name, sizeof pending_name, "%s", (name && name[0]) ? name : addr);
    if (path && path[0]) snprintf(pending_path, sizeof pending_path, "%s", path);
    else pending_path[0] = 0;
    pending_kind = kind;
    if (!pending_on) {
        pending_on = 1;
        if (clock_gettime(CLOCK_MONOTONIC, &pending_since) != 0)
            pending_since.tv_sec = pending_since.tv_nsec = 0;
    }
}

/* Called with mx held. If the Name wait expired, offer with whatever we have. */
static void maybe_flush_pending_locked(void)
{
    struct timespec now;
    long ms;
    if (!pending_on || status != PAIR_ST_LISTENING) return;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return;
    ms = (long)(now.tv_sec - pending_since.tv_sec) * 1000L
       + (now.tv_nsec - pending_since.tv_nsec) / 1000000L;
    if (ms < (long)PAIR_NAME_WAIT_MS) return;
    offer_found_locked(pending_addr, pending_name[0] ? pending_name : pending_addr,
                       pending_path[0] ? pending_path : NULL, pending_kind);
}

/* If this addr is already on the FOUND prompt, refresh the name when BlueZ resolves it. */
static int refresh_found_name_locked(const char *addr, const char *name)
{
    if (status != PAIR_ST_FOUND || !addr || strcasecmp(found_addr, addr) || !name_is_real(name, addr))
        return 0;
    if (strcmp(found_name, name)) {
        snprintf(found_name, sizeof found_name, "%s", name);
        plat_log("pair: found name is now %s (%s)", found_name, addr);
    }
    return 1;
}

static void pack_found_locked(int16_t w[16])
{
    unsigned k;
    for (k = 0; k < 16; k++) w[k] = 0;
    w[0] = PAIR_ST_FOUND;
    w[1] = (int16_t)window_secs_locked();
    unsigned L = (unsigned)strlen(found_name);
    if (L > PAIR_NAME_CHARS) L = PAIR_NAME_CHARS;
    w[2] = (int16_t)L;
    for (k = 0; k < L; k++) {
        unsigned wi = 3 + k / 2;
        unsigned ch = (unsigned char)found_name[k];
        if ((k % 2) == 0) w[wi] = (int16_t)(ch << 8);
        else w[wi] = (int16_t)(((unsigned)w[wi] & 0xFF00) | ch);
    }
    w[11] = (int16_t)found_type;
}

/* Map a fake "found" kind (or class=/appearance=/uuid= spec) into classifier inputs. */
static int fake_parse_kind(const char *spec, unsigned *cls, unsigned *ap, char *uuids, size_t ulen)
{
    *cls = 0; *ap = 0; if (ulen) uuids[0] = 0;
    if (!spec || !spec[0]) return 0;
    if (!strcasecmp(spec, "hid") || !strcasecmp(spec, "keyboard")) {
        *ap = 0x03C1; snprintf(uuids, ulen, "00001124-0000-1000-8000-00805f9b34fb"); return 1;
    }
    if (!strcasecmp(spec, "mouse")) {
        *ap = 0x03C2; snprintf(uuids, ulen, "00001124-0000-1000-8000-00805f9b34fb"); return 1;
    }
    if (!strcasecmp(spec, "gamepad") || !strcasecmp(spec, "joystick") || !strcasecmp(spec, "remote")) {
        *cls = 0x00000508; *ap = 0x03C4; return 1;
    }
    if (!strcasecmp(spec, "phone")) { *cls = 0x00000200; *ap = 0x0040; return 1; }
    if (!strcasecmp(spec, "audio") || !strcasecmp(spec, "speaker") || !strcasecmp(spec, "headset")) {
        *cls = 0x00000400; *ap = 0x0840;
        snprintf(uuids, ulen, "0000110b-0000-1000-8000-00805f9b34fb"); return 1;
    }
    /* class=0x..,appearance=0x..,uuid=... (comma-separated) */
    unsigned c = 0, a = 0; char u[512] = "";
    const char *p = spec;
    while (p && *p) {
        while (*p == ',' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (!strncasecmp(p, "class=", 6)) { c = (unsigned)strtoul(p + 6, NULL, 0); }
        else if (!strncasecmp(p, "appearance=", 11)) { a = (unsigned)strtoul(p + 11, NULL, 0); }
        else if (!strncasecmp(p, "uuid=", 5) || !strncasecmp(p, "uuids=", 6)) {
            const char *v = strchr(p, '=') + 1;
            const char *e = strchr(v, ','); size_t n = e ? (size_t)(e - v) : strlen(v);
            if (n >= sizeof u) n = sizeof u - 1;
            memcpy(u, v, n); u[n] = 0;
        }
        p = strchr(p, ',');
        if (p) p++;
    }
    *cls = c; *ap = a; snprintf(uuids, ulen, "%s", u);
    return 1;
}

static void fake_discovery_set(int on)
{
    char p[300]; snprintf(p, sizeof p, "%s/discovery", fake_dir);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%s\n", on ? "on" : "off"); fclose(f); }
    if (on != discovery_on) plat_log("pair: discovery %s", on ? "on" : "off");
    discovery_on = on;
    discovery_wanted = on;
    if (!on) pairing_busy = 0;
}

/* ---- fake backend (tests) ------------------------------------------------ */

static int fake_ready(void)
{
    char p[300];
    unsigned n = 0;
    snprintf(p, sizeof p, "%s/ready_probes", fake_dir);
    FILE *c = fopen(p, "r");
    if (c) { if (fscanf(c, "%u", &n) != 1) n = 0; fclose(c); }
    c = fopen(p, "w");
    if (c) { fprintf(c, "%u\n", n + 1); fclose(c); }
    snprintf(p, sizeof p, "%s/ready", fake_dir);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    int v = 0; if (fscanf(f, "%d", &v) != 1) v = 0;
    fclose(f);
    return v != 0;
}

static int dev_cmp(const void *a, const void *b)
{
    const dev_t_ *x = a; const dev_t_ *y = b;
    int c = strcasecmp(x->name, y->name);
    return c ? c : strcasecmp(x->addr, y->addr);
}

/* Tests: AVB_PAIR_LOAD_DELAY_MS models the live list cost (bluetoothctl show + devices + info per device:
 * about 2.2 s with 3 paired devices on the Pi 3, measured 1 Dec 2026). Applied to every fake list load. */
static unsigned fake_load_delay_ms;

static unsigned fake_load(dev_t_ *out, unsigned max)
{
    if (fake_load_delay_ms) usleep((useconds_t)fake_load_delay_ms * 1000U);
    char p[300]; snprintf(p, sizeof p, "%s/devices", fake_dir);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    unsigned n = 0; char line[256];
    while (n < max && fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        if (!line[0] || line[0] == '#') continue;
        char addr[18], name[64]; int conn = 0;
        /* ADDR \t name \t connected */
        char *t1 = strchr(line, '\t'); if (!t1) continue;
        *t1 = 0; snprintf(addr, sizeof addr, "%.17s", line);
        char *t2 = strchr(t1 + 1, '\t');
        if (t2) { *t2 = 0; conn = atoi(t2 + 1); }
        snprintf(name, sizeof name, "%.63s", t1 + 1);
        if (strlen(addr) != 17) continue;
        memset(&out[n], 0, sizeof out[n]);
        snprintf(out[n].addr, sizeof out[n].addr, "%s", addr);
        snprintf(out[n].name, sizeof out[n].name, "%.63s", name[0] ? name : addr);
        out[n].connected = conn != 0;
        n++;
    }
    fclose(f);
    qsort(out, n, sizeof *out, dev_cmp);
    return n;
}

static int fake_save(const dev_t_ *d, unsigned n)
{
    char p[300]; snprintf(p, sizeof p, "%s/devices", fake_dir);
    FILE *f = fopen(p, "w");
    if (!f) return -1;
    for (unsigned i = 0; i < n; i++)
        fprintf(f, "%s\t%s\t%d\n", d[i].addr, d[i].name, d[i].connected);
    fclose(f);
    return 0;
}

/* Returns 1 if a "paired" event was consumed (caller closes as PAIRED).
 * Passkey / confirm / needpin / failed are applied here and return 0. */
static int fake_event(dev_t_ *added)
{
    char p[300]; snprintf(p, sizeof p, "%s/event", fake_dir);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    char line[256]; if (!fgets(line, sizeof line, f)) { fclose(f); return 0; }
    fclose(f);
    unlink(p);
    char *nl = strchr(line, '\n'); if (nl) *nl = 0;
    if (!line[0]) return 0;
    if (!strncmp(line, "passkey", 7) || !strncmp(line, "confirm", 7)) {
        char *t = strchr(line, '\t');
        unsigned long c = 0; unsigned dig = 6;
        if (t && t[1]) {
            char *end = NULL; c = strtoul(t + 1, &end, 10);
            unsigned raw = (unsigned)((end && end > t + 1) ? (end - (t + 1)) : 6);
            dig = (raw <= 4) ? 4 : 6;
        }
        pin_code = c; pin_digits = dig;
        extend_window_locked();
        status = !strncmp(line, "confirm", 7) ? PAIR_ST_CONFIRM : PAIR_ST_PIN;
        plat_log("pair: fake %s pending (%u digits)", status == PAIR_ST_CONFIRM ? "confirm" : "passkey", dig);
        return 0;
    }
    if (!strcmp(line, "needpin")) {
        extend_window_locked();
        status = PAIR_ST_NEEDPIN;
        agent_wait = 1; reply_kind = 0;
        plat_log("pair: fake host PIN requested");
        return 0;
    }
    if (!strcmp(line, "failed")) {
        return -1;                                         /* caller closes as FAILED */
    }
    if (!strncmp(line, "found", 5)) {
        char addr[18] = "", name[64] = "", spec[256] = "";
        char *t = strchr(line, '\t');
        if (t) {
            char *t2 = strchr(t + 1, '\t');
            if (t2) *t2 = 0;
            snprintf(addr, sizeof addr, "%s", t + 1);
            if (t2) {
                char *t3 = strchr(t2 + 1, '\t');
                if (t3) *t3 = 0;
                snprintf(name, sizeof name, "%s", t2 + 1);
                if (t3 && t3[1]) snprintf(spec, sizeof spec, "%s", t3 + 1);
            }
        }
        if (strlen(addr) != 17) return 0;
        if (refresh_found_name_locked(addr, name)) return 0;
        unsigned cls = 0, ap = 0; char uuids[512] = "";
        fake_parse_kind(spec, &cls, &ap, uuids, sizeof uuids);
        int k = pair_hid_kind(cls, ap, uuids);
        const char *shown = name_is_real(name, addr) ? name : (name[0] ? name : addr);
        if (k < 0) {
            plat_log("pair: ignored %s (%s)", shown, addr);
            return 0;
        }
        if (k == 0) return 0;
        if (!filter_matches(k, scan_filter)) {
            plat_log("pair: skipped %s (%s)", shown, addr);
            return 0;
        }
        if (already_tried(addr)) return 0;
        if (in_snap(addr)) {
            /* Already bonded: never offer status 10. Report PAIRED (caller connects). */
            plat_log("pair: already paired %s (%s), connecting", shown, addr);
            memset(added, 0, sizeof *added);
            snprintf(added->addr, sizeof added->addr, "%s", addr);
            snprintf(added->name, sizeof added->name, "%s", shown);
            added->connected = 1;
            return 1;
        }
        if (status != PAIR_ST_LISTENING) return 0;           /* already offering, or 6/7/8 */
        if (pairing_busy || !discovery_wanted) return 0;     /* PAIR YES: hold offers until bond */
        if (!name_is_real(name, addr)) {
            note_pending_locked(addr, shown, NULL, k);
            return 0;
        }
        offer_found_locked(addr, name, NULL, k);
        return 0;                                           /* do not close as paired */
    }
    if (!strncmp(line, "pair_done", 9)) {
        char *t = strchr(line, '\t');
        const char *why = "Device1.Pair";
        if (t && strstr(t, "AlreadyExists")) why = "AlreadyExists";
        plat_log("pair: Device1.Pair %s", why[0] == 'A' ? "AlreadyExists" : "success");
        if (offered_addr[0] || found_addr[0])
            fake_note_device(offered_addr[0] ? offered_addr : found_addr,
                             offered_name[0] ? offered_name : found_name);
        publish_paired_locked(NULL, NULL, why);
        return 0;
    }
    if (!strncmp(line, "hid", 3)) {
        char addr[32] = "", name[64] = "";
        char *t = strchr(line, '\t');
        if (t) {
            char *t2 = strchr(t + 1, '\t');
            if (t2) *t2 = 0;
            snprintf(addr, sizeof addr, "%s", t + 1);
            if (t2 && t2[1]) snprintf(name, sizeof name, "%s", t2 + 1);
        }
        hid_claimed_locked(addr, NULL, name);
        return 0;
    }
    if (!strncmp(line, "paired", 6)) {
        memset(added, 0, sizeof *added);
        char *t = strchr(line, '\t');
        if (t) {
            char *t2 = strchr(t + 1, '\t');
            if (t2) *t2 = 0;
            snprintf(added->addr, sizeof added->addr, "%s", t + 1);
            snprintf(added->name, sizeof added->name, "%s", (t2 && t2[1]) ? t2 + 1 : added->addr);
        } else {
            snprintf(added->addr, sizeof added->addr, "%s", "AA:BB:CC:DD:EE:FF");
            snprintf(added->name, sizeof added->name, "%s", "FAKE REMOTE");
        }
        added->connected = 1;
        dev_t_ all[PAIR_MAX_DEV]; unsigned n = fake_load(all, PAIR_MAX_DEV);
        int found = 0;
        for (unsigned i = 0; i < n; i++) if (!strcasecmp(all[i].addr, added->addr)) { found = 1; all[i] = *added; break; }
        if (!found && n < PAIR_MAX_DEV) all[n++] = *added;
        fake_save(all, n);
        return 1;
    }
    return 0;
}

/* ---- live BlueZ (bluetoothctl / busctl, only if hci* exists) ------------- */

static int run_argv(char *out, size_t outmax, unsigned timeout_s, char *const argv[])
{
    int fd[2];
    if (pipe(fd)) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return -1; }
    if (pid == 0) {
        close(fd[0]);
        if (fd[1] != 1) { dup2(fd[1], 1); close(fd[1]); }
        dup2(1, 2);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fd[1]);
    fcntl(fd[0], F_SETFL, O_NONBLOCK);
    size_t o = 0;
    time_t t0 = time(NULL);
    int status_w = 0, done = 0, reaped = 0;
    while (!done) {
        char buf[512];
        ssize_t n = read(fd[0], buf, sizeof buf);
        if (n > 0) {
            if (out && o + 1 < outmax) {
                size_t k = (size_t)n;
                if (k > outmax - 1 - o) k = outmax - 1 - o;
                memcpy(out + o, buf, k); o += k;
            }
        } else if (n == 0) done = 1;
        else if (errno != EAGAIN && errno != EWOULDBLOCK) break;
        if (waitpid(pid, &status_w, WNOHANG) == pid) {
            reaped = 1;
            for (;;) {
                ssize_t m = read(fd[0], buf, sizeof buf);
                if (m <= 0) break;
                if (out && o + 1 < outmax) {
                    size_t k = (size_t)m;
                    if (k > outmax - 1 - o) k = outmax - 1 - o;
                    memcpy(out + o, buf, k); o += k;
                }
            }
            done = 1;
            break;
        }
        if (timeout_s && time(NULL) - t0 >= (time_t)timeout_s) {
            kill(pid, SIGTERM);
            usleep(100000);
            if (waitpid(pid, &status_w, WNOHANG) != pid) { kill(pid, SIGKILL); waitpid(pid, &status_w, 0); }
            close(fd[0]);
            if (out) out[o] = 0;
            return -2;
        }
        usleep(20000);
    }
    close(fd[0]);
    if (!reaped) waitpid(pid, &status_w, 0);   /* EOF can come before the exit: always reap (no zombies) */
    if (out) out[o] = 0;
    if (WIFEXITED(status_w)) return WEXITSTATUS(status_w);
    return -1;
}

/* May fork bluetoothctl: never call while holding mx. */
static int live_probe_ready(void)
{
    if (!adapter_sysfs()) { adapter_ok = 0; return 0; }
    char out[1024];
    char *av[] = { "bluetoothctl", "show", NULL };
    int rc = run_argv(out, sizeof out, 5, av);
    if (rc == -2) { adapter_ok = 0; return 0; }
    adapter_ok = out[0] && strstr(out, "Controller") != NULL;
    return adapter_ok;
}

/* mx held. Never forks bluetoothctl / run_argv. */
static int ready_locked(void)
{
    if (use_fake) {
        if (is_open_status(status) || sticky) return 1;
        return fake_ready();
    }
    /* A live window (or sticky result) already probed at open. bluetoothctl show
     * during Device1.Connect can stall past the CoCo AVBRX timeout. */
    if (is_open_status(status) || sticky) return 1;
    if (!adapter_sysfs()) return 0;
    return adapter_ok;
}

#ifdef AVB_HAVE_SYSTEMD
/* KeyboardDisplay agent: Display* returns at once (the device types the code);
 * RequestPinCode / RequestPasskey / RequestConfirmation wait for PAIR PIN / YES / NO. */

static void set_display_locked(int st, unsigned long code, unsigned dig)
{
    pin_code = code;
    pin_digits = dig ? dig : 6;
    extend_window_locked();
    if (is_open_status(status) || status == PAIR_ST_IDLE)
        status = st;
    plat_log("pair: %s pending (%u digits)", st == PAIR_ST_CONFIRM ? "confirm" : "passkey", pin_digits);
}

static int wait_reply_locked(int want, unsigned long *pin_out, int *yes_out)
{
    agent_wait = want;
    reply_kind = 0;
    agent_cancel = 0;
    while (!reply_kind && !agent_cancel && running && is_open_status(status) && window_secs_locked() > 0)
        pthread_cond_wait(&cv, &mx);
    int rk = reply_kind;
    if (pin_out) *pin_out = reply_pin;
    if (yes_out) *yes_out = (rk == 2);
    agent_wait = 0;
    reply_kind = 0;
    return rk;
}

/* Path like /org/bluez/hci0/dev_02_00_00_00_00_01 -> 02:00:00:00:00:01 */
static int path_already_paired(const char *path)
{
    if (!path) return 0;
    const char *d = strstr(path, "/dev_");
    if (!d) return 0;
    d += 5;
    char addr[18];
    unsigned n = 0, i = 0;
    while (d[i] && n < 17) {
        char c = d[i++];
        if (c == '_') c = ':';
        addr[n++] = c;
    }
    addr[n] = 0;
    if (n != 17) return 0;
    return in_snap(addr);
}

static int meth_release(sd_bus_message *m, void *ud, sd_bus_error *e)
{
    (void)ud; (void)e;
    return sd_bus_reply_method_return(m, NULL);
}

static int meth_cancel(sd_bus_message *m, void *ud, sd_bus_error *e)
{
    (void)ud; (void)e;
    pthread_mutex_lock(&mx);
    agent_cancel = 1;
    pthread_cond_broadcast(&cv);
    if (status == PAIR_ST_PIN || status == PAIR_ST_CONFIRM || status == PAIR_ST_NEEDPIN)
        status = PAIR_ST_LISTENING;
    pthread_mutex_unlock(&mx);
    plat_log("pair: agent request cancelled");
    return sd_bus_reply_method_return(m, NULL);
}

static int meth_display_pincode(sd_bus_message *m, void *ud, sd_bus_error *e)
{
    const char *path = NULL, *pin = NULL;
    (void)ud; (void)e;
    if (sd_bus_message_read(m, "os", &path, &pin) < 0 || !pin) return -EINVAL;
    unsigned long c = 0; unsigned dig = (unsigned)strlen(pin);
    char *end = NULL; c = strtoul(pin, &end, 10);
    if (dig > 6) dig = 6;
    if (dig < 4) dig = 4;
    pthread_mutex_lock(&mx);
    set_display_locked(PAIR_ST_PIN, c, dig == 5 ? 6 : dig);
    pthread_mutex_unlock(&mx);
    return sd_bus_reply_method_return(m, NULL);
}

static int meth_display_passkey(sd_bus_message *m, void *ud, sd_bus_error *e)
{
    const char *path = NULL; uint32_t pass = 0; uint16_t entered = 0;
    (void)ud; (void)e;
    if (sd_bus_message_read(m, "ouq", &path, &pass, &entered) < 0) return -EINVAL;
    if (entered) return sd_bus_reply_method_return(m, NULL);   /* mid-entry update; keep the first display */
    pthread_mutex_lock(&mx);
    set_display_locked(PAIR_ST_PIN, (unsigned long)pass, 6);
    pthread_mutex_unlock(&mx);
    return sd_bus_reply_method_return(m, NULL);
}

static int meth_request_pincode(sd_bus_message *m, void *ud, sd_bus_error *err)
{
    const char *path = NULL;
    unsigned long pin = 0; int rk;
    (void)ud;
    if (sd_bus_message_read(m, "o", &path) < 0) return -EINVAL;
    pthread_mutex_lock(&mx);
    if (path_already_paired(path)) {
        pthread_mutex_unlock(&mx);
        plat_log("pair: already paired, canceling host PIN request without Reject");
        return sd_bus_error_set(err, "org.bluez.Error.Canceled", "Already paired");
    }
    if (is_open_status(status)) {
        status = PAIR_ST_NEEDPIN;
        extend_window_locked();
        plat_log("pair: host PIN requested");
    }
    rk = wait_reply_locked(1, &pin, NULL);
    int bonded = path_already_paired(path);
    pthread_mutex_unlock(&mx);
    if (rk != 1) {
        /* Canceled, not Rejected, so BlueZ will not drop an existing bond. */
        if (bonded)
            return sd_bus_error_set(err, "org.bluez.Error.Canceled", "Window closed");
        return sd_bus_error_set(err, "org.bluez.Error.Rejected", "No PIN");
    }
    char sbuf[16]; snprintf(sbuf, sizeof sbuf, "%lu", pin);
    return sd_bus_reply_method_return(m, "s", sbuf);
}

static int meth_request_passkey(sd_bus_message *m, void *ud, sd_bus_error *err)
{
    const char *path = NULL;
    unsigned long pin = 0; int rk;
    (void)ud;
    if (sd_bus_message_read(m, "o", &path) < 0) return -EINVAL;
    pthread_mutex_lock(&mx);
    if (path_already_paired(path)) {
        pthread_mutex_unlock(&mx);
        plat_log("pair: already paired, canceling host passkey request without Reject");
        return sd_bus_error_set(err, "org.bluez.Error.Canceled", "Already paired");
    }
    if (is_open_status(status)) {
        status = PAIR_ST_NEEDPIN;
        extend_window_locked();
        plat_log("pair: host passkey requested");
    }
    rk = wait_reply_locked(1, &pin, NULL);
    int bonded = path_already_paired(path);
    pthread_mutex_unlock(&mx);
    if (rk != 1) {
        if (bonded)
            return sd_bus_error_set(err, "org.bluez.Error.Canceled", "Window closed");
        return sd_bus_error_set(err, "org.bluez.Error.Rejected", "No passkey");
    }
    return sd_bus_reply_method_return(m, "u", (uint32_t)pin);
}

static int meth_request_confirmation(sd_bus_message *m, void *ud, sd_bus_error *err)
{
    const char *path = NULL; uint32_t pass = 0; int yes = 0, rk;
    (void)ud;
    if (sd_bus_message_read(m, "ou", &path, &pass) < 0) return -EINVAL;
    pthread_mutex_lock(&mx);
    set_display_locked(PAIR_ST_CONFIRM, (unsigned long)pass, 6);
    if (path_already_paired(path)) {
        pthread_mutex_unlock(&mx);
        plat_log("pair: already paired, accepting confirm without Reject");
        return sd_bus_reply_method_return(m, NULL);
    }
    rk = wait_reply_locked(2, NULL, &yes);
    int bonded = path_already_paired(path);
    pthread_mutex_unlock(&mx);
    if (rk != 2) {
        if (bonded)
            return sd_bus_error_set(err, "org.bluez.Error.Canceled", "Window closed");
        return sd_bus_error_set(err, "org.bluez.Error.Rejected", "Not confirmed");
    }
    return sd_bus_reply_method_return(m, NULL);
}

static int meth_request_authorization(sd_bus_message *m, void *ud, sd_bus_error *err)
{
    const char *path = NULL;
    (void)ud;
    if (sd_bus_message_read(m, "o", &path) < 0) return -EINVAL;
    pthread_mutex_lock(&mx);
    int ok = is_open_status(status) || path_already_paired(path);
    int bonded = path_already_paired(path);
    pthread_mutex_unlock(&mx);
    if (!ok) return sd_bus_error_set(err, "org.bluez.Error.Rejected", "Not pairing");
    if (bonded) plat_log("pair: already paired, authorizing without Reject");
    return sd_bus_reply_method_return(m, NULL);
}

static int meth_authorize_service(sd_bus_message *m, void *ud, sd_bus_error *err)
{
    const char *path = NULL, *uuid = NULL;
    (void)ud;
    if (sd_bus_message_read(m, "os", &path, &uuid) < 0) return -EINVAL;
    pthread_mutex_lock(&mx);
    int ok = is_open_status(status) || path_already_paired(path);
    int bonded = path_already_paired(path);
    pthread_mutex_unlock(&mx);
    if (!ok) return sd_bus_error_set(err, "org.bluez.Error.Rejected", "Not pairing");
    if (bonded) plat_log("pair: already paired, authorizing service without Reject");
    return sd_bus_reply_method_return(m, NULL);
}

static const sd_bus_vtable agent_vt[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Release", "", "", meth_release, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestPinCode", "o", "s", meth_request_pincode, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DisplayPinCode", "os", "", meth_display_pincode, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestPasskey", "o", "u", meth_request_passkey, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DisplayPasskey", "ouq", "", meth_display_passkey, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestConfirmation", "ou", "", meth_request_confirmation, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestAuthorization", "o", "", meth_request_authorization, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AuthorizeService", "os", "", meth_authorize_service, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Cancel", "", "", meth_cancel, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

static void *agent_thread(void *a)
{
    (void)a;
    sd_bus *b = NULL;
    if (sd_bus_open_system(&b) < 0) { plat_log("pair: cannot open system bus for the agent"); return NULL; }
    if (sd_bus_add_object_vtable(b, NULL, "/org/avbanger/agent", "org.bluez.Agent1", agent_vt, NULL) < 0) {
        plat_log("pair: cannot export the BlueZ agent");
        sd_bus_unref(b); return NULL;
    }
    if (sd_bus_call_method(b, "org.bluez", "/org/bluez", "org.bluez.AgentManager1",
                           "RegisterAgent", NULL, NULL, "os", "/org/avbanger/agent", "KeyboardDisplay") < 0) {
        plat_log("pair: RegisterAgent failed");
        sd_bus_unref(b); return NULL;
    }
    sd_bus_call_method(b, "org.bluez", "/org/bluez", "org.bluez.AgentManager1",
                       "RequestDefaultAgent", NULL, NULL, "o", "/org/avbanger/agent");
    pthread_mutex_lock(&mx); agent_bus = b; pthread_mutex_unlock(&mx);
    plat_log("pair: KeyboardDisplay agent ready");
    while (running) {
        int r = sd_bus_process(b, NULL);
        if (r < 0) break;
        if (r > 0) continue;
        if (sd_bus_wait(b, 200000) < 0) break;
    }
    sd_bus_call_method(b, "org.bluez", "/org/bluez", "org.bluez.AgentManager1",
                       "UnregisterAgent", NULL, NULL, "o", "/org/avbanger/agent");
    pthread_mutex_lock(&mx); agent_bus = NULL; pthread_mutex_unlock(&mx);
    sd_bus_flush(b);
    sd_bus_unref(b);
    return NULL;
}

static int start_dbus_agent(void)
{
    if (agent_thr_on) return 0;
    if (pthread_create(&agent_thr, NULL, agent_thread, NULL)) return -1;
    agent_thr_on = 1;
    return 0;
}

static void stop_dbus_agent(void)
{
    if (!agent_thr_on) return;
    /* wake sd_bus_wait by closing? thread also watches `running`. */
    pthread_mutex_lock(&mx);
    agent_cancel = 1;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
    /* Leave the agent registered until pair_shutdown so a second window is fast.
     * Unregister happens when running == 0 (agent_thread exits). */
}
#endif

static void stop_ctl_agent(void)
{
    if (agent_pid > 0) {
        kill(agent_pid, SIGTERM);
        usleep(100000);
        if (waitpid(agent_pid, NULL, WNOHANG) != agent_pid)
            { kill(agent_pid, SIGKILL); waitpid(agent_pid, NULL, 0); }
        agent_pid = -1;
    }
}

static int start_ctl_agent(void)
{
    stop_ctl_agent();
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int nfd = open("/dev/null", O_RDWR);
        if (nfd >= 0) { dup2(nfd, 0); dup2(nfd, 1); dup2(nfd, 2); if (nfd > 2) close(nfd); }
        execlp("bluetoothctl", "bluetoothctl", "--agent", "KeyboardDisplay", (char *)NULL);
        _exit(127);
    }
    agent_pid = pid;
    return 0;
}

static void bt_cmd(const char *a, const char *b, const char *c)
{
    char *av[6]; unsigned n = 0;
    av[n++] = "bluetoothctl";
    if (a) av[n++] = (char *)a;
    if (b) av[n++] = (char *)b;
    if (c) av[n++] = (char *)c;
    av[n] = NULL;
    char discard[256];
    run_argv(discard, sizeof discard, 8, av);
}

static int parse_mac_at(const char *s, char out[18])
{
    unsigned i;
    char n[12];
    if (!s) return 0;
    for (i = 0; i < 17; i++) {
        char c = s[i];
        if (!c) return 0;
        if (i % 3 == 2) {
            if (c != ':' && c != '-') return 0;
        } else {
            if (c >= 'a' && c <= 'f') c = (char)(c - 32);
            if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return 0;
            n[(i / 3) * 2 + (i % 3)] = c;
        }
    }
    snprintf(out, 18, "%c%c:%c%c:%c%c:%c%c:%c%c:%c%c",
             n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7], n[8], n[9], n[10], n[11]);
    return 1;
}

static int extract_mac(const char *s, char out[18])
{
    if (!s || !s[0]) return 0;
    for (const char *p = s; *p; p++)
        if (parse_mac_at(p, out)) return 1;
    return 0;
}

static int mac_equal(const char *a, const char *b)
{
    char na[18], nb[18];
    if (!extract_mac(a, na) || !extract_mac(b, nb)) return 0;
    return strcasecmp(na, nb) == 0;
}

static void remember_offered_locked(const char *addr, const char *name)
{
    if (addr && addr[0]) {
        char mac[18];
        if (extract_mac(addr, mac)) snprintf(offered_addr, sizeof offered_addr, "%s", mac);
        else snprintf(offered_addr, sizeof offered_addr, "%s", addr);
    }
    if (name && name[0]) snprintf(offered_name, sizeof offered_name, "%s", name);
}

/* mx held. Publish status 2 while a window is still open; queue background
 * trust+connect and window stop. Returns 1 if status 2 was set now. */
static int publish_paired_locked(const char *addr, const char *name, const char *why)
{
    cache_dirty = 1;                       /* REV-21 D1: the paired list changed */
    char a[18] = "", nm[64] = "";
    if (addr && addr[0]) remember_offered_locked(addr, name);
    if (offered_addr[0]) snprintf(a, sizeof a, "%s", offered_addr);
    else if (found_addr[0]) {
        remember_offered_locked(found_addr, found_name);
        snprintf(a, sizeof a, "%s", offered_addr);
    }
    if (name && name[0]) snprintf(nm, sizeof nm, "%s", name);
    else if (offered_name[0]) snprintf(nm, sizeof nm, "%s", offered_name);
    else if (found_name[0]) snprintf(nm, sizeof nm, "%s", found_name);
    else if (a[0]) snprintf(nm, sizeof nm, "%s", a);
    if (a[0]) snprintf(trust_addr, sizeof trust_addr, "%s", a);

    if (status == PAIR_ST_PAIRED && sticky) {
        if (a[0] && !trust_connect_done) {
            post_pair_work = 1;
            pthread_cond_broadcast(&cv);
        }
        plat_log("pair: paired %s (%s) already published (%s)", nm[0] ? nm : "?", a[0] ? a : "?", why ? why : "");
        return 0;
    }
    if (!is_open_status(status)) {
        plat_log("pair: not publishing status 2 (%s): status is %d", why ? why : "", status);
        return 0;
    }
    plat_log("pair: paired %s (%s) via %s", nm[0] ? nm : "?", a[0] ? a : "?", why ? why : "bond");
    publish_result_locked(PAIR_ST_PAIRED);
    if (use_fake) {
        char path[300];
        snprintf(path, sizeof path, "%s/window", fake_dir);
        unlink(path);
        fake_discovery_set(0);
    }
    post_pair_work = 1;
    pthread_cond_broadcast(&cv);
    return 1;
}

static void fake_note_device(const char *addr, const char *name)
{
    dev_t_ all[PAIR_MAX_DEV], one;
    unsigned n;
    if (!use_fake || !addr || strlen(addr) != 17) return;
    memset(&one, 0, sizeof one);
    snprintf(one.addr, sizeof one.addr, "%s", addr);
    snprintf(one.name, sizeof one.name, "%s", (name && name[0]) ? name : addr);
    one.connected = 1;
    n = fake_load(all, PAIR_MAX_DEV);
    int found = 0;
    for (unsigned i = 0; i < n; i++)
        if (!strcasecmp(all[i].addr, one.addr)) { found = 1; all[i] = one; break; }
    if (!found && n < PAIR_MAX_DEV) all[n++] = one;
    fake_save(all, n);
}

static void hid_claimed_locked(const char *uniq, const char *phys, const char *name)
{
    char mac[18] = "";
    if (!extract_mac(uniq, mac)) extract_mac(phys, mac);
    if (!mac[0]) return;
    if (!offered_addr[0] || !mac_equal(mac, offered_addr)) return;
    plat_log("pair: hid claim matches offered %s (%s)",
             offered_name[0] ? offered_name : mac, mac);
    if (use_fake) fake_note_device(offered_addr, offered_name[0] ? offered_name : name);
    publish_paired_locked(mac, name && name[0] ? name : offered_name, "hid claim");
}

void pair_hid_claimed(const char *uniq, const char *phys, const char *name)
{
    pthread_mutex_lock(&mx);
    hid_claimed_locked(uniq, phys, name);
    pthread_mutex_unlock(&mx);
}

#ifdef AVB_HAVE_SYSTEMD
/* Long-lived StartDiscovery + Device1.Pair. Never call Pair on the agent
 * thread (it would deadlock waiting for DisplayPasskey). */

static int already_tried(const char *addr)
{
    for (unsigned i = 0; i < ntried; i++)
        if (!strcasecmp(tried_addr[i], addr)) return 1;
    return 0;
}

static void mark_tried(const char *addr)
{
    if (!addr || already_tried(addr) || ntried >= PAIR_MAX_DEV) return;
    snprintf(tried_addr[ntried], sizeof tried_addr[0], "%s", addr);
    ntried++;
}

static int in_snap(const char *addr)
{
    for (unsigned i = 0; i < nsnap; i++)
        if (!strcasecmp(snap[i].addr, addr)) return 1;
    return 0;
}

static int find_adapter_path(sd_bus *b, char *out, size_t n)
{
    /* Prefer hci0, which is the production adapter. */
    if (n) snprintf(out, n, "/org/bluez/hci0");
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *rep = NULL;
    if (sd_bus_get_property(b, "org.bluez", "/org/bluez/hci0", "org.bluez.Adapter1",
                            "Address", &err, &rep, "s") >= 0) {
        sd_bus_message_unref(rep); sd_bus_error_free(&err); return 0;
    }
    sd_bus_error_free(&err); if (rep) sd_bus_message_unref(rep);
    /* Fall back to the first Adapter1 in GetManagedObjects. */
    err = SD_BUS_ERROR_NULL; rep = NULL;
    if (sd_bus_call_method(b, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager",
                           "GetManagedObjects", &err, &rep, NULL) < 0) {
        sd_bus_error_free(&err); return -1;
    }
    int rc = -1;
    if (sd_bus_message_enter_container(rep, 'a', "{oa{sa{sv}}}") >= 0) {
        while (rc < 0 && sd_bus_message_enter_container(rep, 'e', "oa{sa{sv}}") > 0) {
            const char *path = NULL;
            sd_bus_message_read(rep, "o", &path);
            if (sd_bus_message_enter_container(rep, 'a', "{sa{sv}}") >= 0) {
                while (sd_bus_message_enter_container(rep, 'e', "sa{sv}") > 0) {
                    const char *iface = NULL;
                    sd_bus_message_read(rep, "s", &iface);
                    if (rc < 0 && iface && !strcmp(iface, "org.bluez.Adapter1") && path) {
                        snprintf(out, n, "%s", path); rc = 0;
                    }
                    sd_bus_message_skip(rep, "a{sv}");
                    sd_bus_message_exit_container(rep);
                }
                sd_bus_message_exit_container(rep);
            }
            sd_bus_message_exit_container(rep);
        }
        sd_bus_message_exit_container(rep);
    }
    sd_bus_message_unref(rep); sd_bus_error_free(&err);
    return rc;
}

static int read_variant_collect(sd_bus_message *m, unsigned *cls, unsigned *ap,
                                char *addr, size_t alen, char *name, size_t nlen,
                                char *uuids, size_t ulen, int *paired)
{
    const char *key = NULL;
    if (sd_bus_message_read(m, "s", &key) < 0 || !key) return -1;
    const char *contents = NULL;
    char type = 0;
    if (sd_bus_message_peek_type(m, &type, &contents) < 0 || type != 'v')
        return sd_bus_message_skip(m, "v");
    if (sd_bus_message_enter_container(m, 'v', contents) < 0) return -1;
    if (!strcmp(key, "Class") && contents && contents[0] == 'u') {
        uint32_t v = 0; sd_bus_message_read(m, "u", &v); if (cls) *cls = v;
    } else if (!strcmp(key, "Appearance") && contents && (contents[0] == 'q' || contents[0] == 'u')) {
        if (contents[0] == 'q') { uint16_t v = 0; sd_bus_message_read(m, "q", &v); if (ap) *ap = (unsigned)v; }
        else { uint32_t v = 0; sd_bus_message_read(m, "u", &v); if (ap) *ap = v; }
    } else if (!strcmp(key, "Address") && contents && contents[0] == 's') {
        const char *s = NULL; sd_bus_message_read(m, "s", &s);
        if (s && addr) snprintf(addr, alen, "%s", s);
    } else if ((!strcmp(key, "Name") || !strcmp(key, "Alias")) && contents && contents[0] == 's') {
        const char *s = NULL; sd_bus_message_read(m, "s", &s);
        if (s && name && (!name[0] || !strcmp(key, "Name"))) snprintf(name, nlen, "%s", s);
    } else if (!strcmp(key, "Paired") && contents && contents[0] == 'b') {
        int v = 0; sd_bus_message_read(m, "b", &v); if (paired) *paired = v;
    } else if (!strcmp(key, "UUIDs") && contents && !strcmp(contents, "as")) {
        if (sd_bus_message_enter_container(m, 'a', "s") >= 0) {
            const char *u; size_t o = (uuids && ulen) ? strlen(uuids) : 0;
            while (sd_bus_message_read(m, "s", &u) > 0 && uuids && ulen) {
                size_t n = strlen(u);
                if (o && o + 1 < ulen) { uuids[o++] = ' '; uuids[o] = 0; }
                if (o + n + 1 < ulen) { memcpy(uuids + o, u, n + 1); o += n; }
            }
            sd_bus_message_exit_container(m);
        }
    } else if (contents) {
        sd_bus_message_skip(m, contents);
    }
    sd_bus_message_exit_container(m);
    return 0;
}

static int pair_done_cb(sd_bus_message *m, void *ud, sd_bus_error *e)
{
    (void)ud; (void)e;
    /* Do not lock mx here and again in a branch: mx is not recursive, and the
     * leftover double-lock (658e9e0 onward) deadlocked the callback when
     * Device1.Pair finished, so every later PAIR poll blocked past AVBRX. */
    if (sd_bus_message_is_method_error(m, NULL)) {
        const sd_bus_error *err = sd_bus_message_get_error(m);
        const char *n = (err && err->name) ? err->name : "error";
        const char *msg = (err && err->message) ? err->message : "";
        if (strstr(n, "AlreadyExists")) {
            plat_log("pair: Device1.Pair AlreadyExists%s%s", msg[0] ? ": " : "", msg);
            pthread_mutex_lock(&mx);
            pairing_busy = 0;
            if (use_fake) fake_note_device(offered_addr[0] ? offered_addr : found_addr,
                                           offered_name[0] ? offered_name : found_name);
            publish_paired_locked(NULL, NULL, "AlreadyExists");
            pthread_mutex_unlock(&mx);
            return 0;
        }
        pthread_mutex_lock(&mx);
        int retry = (pair_tries == 0 && is_transient_pair_error(n, msg) && pair_path[0]
                     && is_open_status(status));
        if (retry) {
            pair_tries = 1;
            pairing_busy = 1;
            pthread_mutex_unlock(&mx);
            plat_log("pair: Device1.Pair failed (%s); retrying once", n);
            if (sd_bus_call_method_async(sd_bus_message_get_bus(m), NULL, "org.bluez", pair_path,
                                         "org.bluez.Device1", "Pair", pair_done_cb, NULL, NULL) >= 0)
                return 0;
            plat_log("pair: retry call failed");
            pthread_mutex_lock(&mx);
        } else {
            pthread_mutex_unlock(&mx);
            plat_log("pair: Device1.Pair failed (%s%s%s)", n, msg[0] ? ": " : "", msg);
            pthread_mutex_lock(&mx);
        }
        pairing_busy = 0;
        if (is_open_status(status)) close_window_locked(PAIR_ST_FAILED);
        pthread_mutex_unlock(&mx);
        return 0;
    }
    plat_log("pair: Device1.Pair success");
    pthread_mutex_lock(&mx);
    pairing_busy = 0;
    if (use_fake) fake_note_device(offered_addr[0] ? offered_addr : found_addr,
                                   offered_name[0] ? offered_name : found_name);
    publish_paired_locked(NULL, NULL, "Device1.Pair");
    pthread_mutex_unlock(&mx);
    return 0;
}

static void consider_device(sd_bus *b, const char *path, const char *addr, const char *name,
                            unsigned cls, unsigned appearance, const char *uuids, int paired)
{
    if (!b || !path || !addr || strlen(addr) != 17) return;
    const char *nm = name_is_real(name, addr) ? name : ((name && name[0]) ? name : addr);
    pthread_mutex_lock(&mx);
    if (refresh_found_name_locked(addr, name)) { pthread_mutex_unlock(&mx); return; }
    if (!is_open_status(status) || !discovery_wanted) { pthread_mutex_unlock(&mx); return; }
    if (paired || in_snap(addr)) {
        int k = pair_hid_kind(cls, appearance, uuids);
        int take = (k > 0 && filter_matches(k, scan_filter) && !already_tried(addr)
                    && is_open_status(status));
        if (take) mark_tried(addr);
        if (!take) { pthread_mutex_unlock(&mx); return; }
        plat_log("pair: already paired %s (%s), connecting", nm, addr);
        if (is_open_status(status)) publish_paired_locked(addr, nm, "already paired");
        pthread_mutex_unlock(&mx);
        return;
    }
    int k = pair_hid_kind(cls, appearance, uuids);
    if (k < 0) {
        int first = !already_tried(addr);
        if (first) mark_tried(addr);
        pthread_mutex_unlock(&mx);
        if (first) plat_log("pair: ignored %s (%s)", nm, addr);
        return;
    }
    if (k == 0) { pthread_mutex_unlock(&mx); return; }
    if (!filter_matches(k, scan_filter) ) {
        int first = !already_tried(addr);
        if (first) mark_tried(addr);
        pthread_mutex_unlock(&mx);
        if (first) plat_log("pair: skipped %s (%s)", nm, addr);
        return;
    }
    if (status != PAIR_ST_LISTENING || pairing_busy || already_tried(addr)) {
        pthread_mutex_unlock(&mx);
        return;
    }
    if (!name_is_real(name, addr)) {
        note_pending_locked(addr, nm, path, k);
        pthread_mutex_unlock(&mx);
        return;
    }
    offer_found_locked(addr, nm, path, k);
    pthread_mutex_unlock(&mx);
}

static void consider_path(sd_bus *b, const char *path)
{
    if (!path || strncmp(path, "/org/bluez/", 11)) return;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *rep = NULL;
    if (sd_bus_call_method(b, "org.bluez", path, "org.freedesktop.DBus.Properties",
                           "GetAll", &err, &rep, "s", "org.bluez.Device1") < 0) {
        sd_bus_error_free(&err); return;
    }
    char addr[18] = "", name[64] = "", uuids[1024] = "";
    unsigned cls = 0, ap = 0; int paired = 0;
    if (sd_bus_message_enter_container(rep, 'a', "{sv}") >= 0) {
        while (sd_bus_message_enter_container(rep, 'e', "sv") > 0) {
            read_variant_collect(rep, &cls, &ap, addr, sizeof addr, name, sizeof name,
                                 uuids, sizeof uuids, &paired);
            sd_bus_message_exit_container(rep);
        }
        sd_bus_message_exit_container(rep);
    }
    sd_bus_message_unref(rep); sd_bus_error_free(&err);
    if (addr[0]) consider_device(b, path, addr, name, cls, ap, uuids, paired);
}

static int on_iface_added(sd_bus_message *m, void *ud, sd_bus_error *e)
{
    const char *path = NULL;
    (void)ud; (void)e;
    if (sd_bus_message_read(m, "o", &path) < 0 || !path) return 0;
    int is_dev = 0;
    char addr[18] = "", name[64] = "", uuids[1024] = "";
    unsigned cls = 0, ap = 0; int paired = 0;
    if (sd_bus_message_enter_container(m, 'a', "{sa{sv}}") < 0) return 0;
    while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
        const char *iface = NULL;
        sd_bus_message_read(m, "s", &iface);
        if (iface && !strcmp(iface, "org.bluez.Device1")) {
            is_dev = 1;
            if (sd_bus_message_enter_container(m, 'a', "{sv}") >= 0) {
                while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
                    read_variant_collect(m, &cls, &ap, addr, sizeof addr, name, sizeof name,
                                         uuids, sizeof uuids, &paired);
                    sd_bus_message_exit_container(m);
                }
                sd_bus_message_exit_container(m);
            }
        } else {
            sd_bus_message_skip(m, "a{sv}");
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    if (is_dev) {
        if (addr[0]) consider_device(disc_bus ? disc_bus : sd_bus_message_get_bus(m),
                                     path, addr, name, cls, ap, uuids, paired);
        else consider_path(disc_bus ? disc_bus : sd_bus_message_get_bus(m), path);
    }
    return 0;
}

static int on_props(sd_bus_message *m, void *ud, sd_bus_error *e)
{
    const char *iface = NULL, *path;
    (void)ud; (void)e;
    path = sd_bus_message_get_path(m);
    if (sd_bus_message_read(m, "s", &iface) < 0) return 0;
    if (!iface || strcmp(iface, "org.bluez.Device1")) return 0;
    consider_path(disc_bus ? disc_bus : sd_bus_message_get_bus(m), path);
    return 0;
}

static void scan_existing(sd_bus *b)
{
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *rep = NULL;
    if (sd_bus_call_method(b, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager",
                           "GetManagedObjects", &err, &rep, NULL) < 0) {
        sd_bus_error_free(&err); return;
    }
    if (sd_bus_message_enter_container(rep, 'a', "{oa{sa{sv}}}") >= 0) {
        while (sd_bus_message_enter_container(rep, 'e', "oa{sa{sv}}") > 0) {
            const char *path = NULL;
            sd_bus_message_read(rep, "o", &path);
            int is_dev = 0;
            char addr[18] = "", name[64] = "", uuids[1024] = "";
            unsigned cls = 0, ap = 0; int paired = 0;
            if (sd_bus_message_enter_container(rep, 'a', "{sa{sv}}") >= 0) {
                while (sd_bus_message_enter_container(rep, 'e', "sa{sv}") > 0) {
                    const char *iface = NULL;
                    sd_bus_message_read(rep, "s", &iface);
                    if (iface && !strcmp(iface, "org.bluez.Device1")) {
                        is_dev = 1;
                        if (sd_bus_message_enter_container(rep, 'a', "{sv}") >= 0) {
                            while (sd_bus_message_enter_container(rep, 'e', "sv") > 0) {
                                read_variant_collect(rep, &cls, &ap, addr, sizeof addr, name, sizeof name,
                                                     uuids, sizeof uuids, &paired);
                                sd_bus_message_exit_container(rep);
                            }
                            sd_bus_message_exit_container(rep);
                        }
                    } else {
                        sd_bus_message_skip(rep, "a{sv}");
                    }
                    sd_bus_message_exit_container(rep);
                }
                sd_bus_message_exit_container(rep);
            }
            if (is_dev && addr[0]) consider_device(b, path, addr, name, cls, ap, uuids, paired);
            sd_bus_message_exit_container(rep);
        }
        sd_bus_message_exit_container(rep);
    }
    sd_bus_message_unref(rep); sd_bus_error_free(&err);
}

static int adapter_discovery(sd_bus *b, const char *method)
{
    char path[128];
    if (find_adapter_path(b, path, sizeof path) < 0) return -1;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    int rc = sd_bus_call_method(b, "org.bluez", path, "org.bluez.Adapter1",
                                method, &err, NULL, NULL);
    if (rc < 0) {
        /* InProgress / NotReady are not fatal for a repeated start. */
        const char *n = err.name ? err.name : "";
        if (strstr(n, "InProgress") || strstr(n, "NotReady") || strstr(n, "Failed"))
            rc = (strstr(n, "InProgress") && !strcmp(method, "StartDiscovery")) ? 0 : rc;
        if (rc < 0) plat_log("pair: %s failed (%s)", method, n[0] ? n : "error");
    }
    sd_bus_error_free(&err);
    return rc < 0 ? -1 : 0;
}

static void disc_apply_wanted(sd_bus *b)
{
    pthread_mutex_lock(&mx);
    int want = discovery_wanted, on = discovery_on;
    int do_rescan = rescan_wanted;
    int do_pair = pair_wanted;
    int busy = pairing_busy;
    char pth[256];
    snprintf(pth, sizeof pth, "%s", found_path[0] ? found_path : pair_path);
    if (do_rescan) rescan_wanted = 0;
    if (do_pair) pair_wanted = 0;
    pthread_mutex_unlock(&mx);
    /* While Device1.Pair is about to run or is in flight, do not StartDiscovery
     * and stop a scan that is already running. The Pi 3 BCM chip fails LE
     * connects with ConnectionAttemptFailed if discovery is still on. */
    if (do_pair || busy) {
        pthread_mutex_lock(&mx);
        discovery_wanted = 0;
        pthread_mutex_unlock(&mx);
        if (on) {
            adapter_discovery(b, "StopDiscovery");
            pthread_mutex_lock(&mx); discovery_on = 0; pthread_mutex_unlock(&mx);
            plat_log("pair: discovery off (pairing)");
        }
    } else if (want && !on) {
        if (adapter_discovery(b, "StartDiscovery") == 0) {
            pthread_mutex_lock(&mx); discovery_on = 1; pthread_mutex_unlock(&mx);
            plat_log("pair: discovery on");
            scan_existing(b);
        }
    } else if (!want && on) {
        adapter_discovery(b, "StopDiscovery");
        pthread_mutex_lock(&mx); discovery_on = 0; pthread_mutex_unlock(&mx);
        plat_log("pair: discovery off");
    }
    if (do_pair && pth[0]) {
        pthread_mutex_lock(&mx);
        pair_tries = 0;
        snprintf(pair_path, sizeof pair_path, "%s", pth);
        pthread_mutex_unlock(&mx);
        if (sd_bus_call_method_async(b, NULL, "org.bluez", pth, "org.bluez.Device1",
                                     "Pair", pair_done_cb, NULL, NULL) < 0) {
            plat_log("pair: pair failed (call)");
            pthread_mutex_lock(&mx);
            pairing_busy = 0;
            if (is_open_status(status)) close_window_locked(PAIR_ST_FAILED);
            pthread_mutex_unlock(&mx);
        }
    }
    if (do_rescan && want && !do_pair && !busy) scan_existing(b);
}

static void *disc_thread(void *a)
{
    (void)a;
    sd_bus *b = NULL;
    if (sd_bus_open_system(&b) < 0) { plat_log("pair: cannot open system bus for discovery"); return NULL; }
    sd_bus_match_signal(b, NULL, "org.bluez", NULL,
                        "org.freedesktop.DBus.ObjectManager", "InterfacesAdded", on_iface_added, NULL);
    sd_bus_match_signal(b, NULL, "org.bluez", NULL,
                        "org.freedesktop.DBus.Properties", "PropertiesChanged", on_props, NULL);
    pthread_mutex_lock(&mx); disc_bus = b; pthread_mutex_unlock(&mx);
    while (running) {
        disc_apply_wanted(b);
        int r = sd_bus_process(b, NULL);
        if (r < 0) break;
        if (r > 0) continue;
        if (sd_bus_wait(b, 200000) < 0) break;
    }
    pthread_mutex_lock(&mx);
    int on = discovery_on;
    discovery_wanted = 0; discovery_on = 0;
    pthread_mutex_unlock(&mx);
    if (on) { adapter_discovery(b, "StopDiscovery"); plat_log("pair: discovery off"); }
    pthread_mutex_lock(&mx); disc_bus = NULL; pthread_mutex_unlock(&mx);
    sd_bus_flush(b);
    sd_bus_unref(b);
    return NULL;
}

static int start_disc_thread(void)
{
    if (disc_thr_on) return 0;
    if (pthread_create(&disc_thr, NULL, disc_thread, NULL)) return -1;
    disc_thr_on = 1;
    return 0;
}
#endif /* AVB_HAVE_SYSTEMD */

static void live_window_start(unsigned sec)
{
    (void)sec;
    ntried = 0; pairing_busy = 0; pair_tries = 0; pair_path[0] = 0;
    trust_connect_done = 0;
    post_pair_work = 0;
    offered_addr[0] = 0; offered_name[0] = 0; trust_addr[0] = 0;
    last_load_n = ~0u; last_load_log = 0;
    clear_found_locked();
#ifdef AVB_HAVE_SYSTEMD
    if (start_dbus_agent() == 0) {
        /* D-Bus agent is the default; do not also start bluetoothctl --agent. */
    } else {
        plat_log("pair: D-Bus agent failed, falling back to bluetoothctl (no PIN on the CoCo)");
        start_ctl_agent();
    }
#else
    plat_log("pair: built without libsystemd; PIN codes cannot be shown on the CoCo");
    start_ctl_agent();
#endif
    bt_cmd("power", "on", NULL);
    bt_cmd("pairable", "on", NULL);
    bt_cmd("discoverable", "on", NULL);
#ifdef AVB_HAVE_SYSTEMD
    /* Long-lived StartDiscovery on the discovery thread; do not use bluetoothctl scan. */
    if (start_disc_thread() != 0)
        plat_log("pair: discovery thread failed");
    pthread_mutex_lock(&mx); discovery_wanted = 1; pthread_mutex_unlock(&mx);
#endif
}

static void live_window_stop(void)
{
#ifdef AVB_HAVE_SYSTEMD
    /* The discovery thread stops StartDiscovery; do not touch disc_bus here. */
    pthread_mutex_lock(&mx); discovery_wanted = 0; pthread_mutex_unlock(&mx);
#endif
    bt_cmd("discoverable", "off", NULL);
    bt_cmd("pairable", "off", NULL);
    stop_ctl_agent();
#ifdef AVB_HAVE_SYSTEMD
    /* Keep the D-Bus agent registered; just cancel a pending request. */
    stop_dbus_agent();
#endif
}

static unsigned live_load(dev_t_ *out, unsigned max)
{
    char buf[4096];
    char *av[] = { "bluetoothctl", "devices", "Paired", NULL };
    if (run_argv(buf, sizeof buf, 8, av) < 0 && !buf[0]) return 0;
    unsigned n = 0;
    for (char *s = buf; *s && n < max; ) {
        char *nl = strchr(s, '\n'); if (nl) *nl = 0;
        if (!strncmp(s, "Device ", 7)) {
            char addr[18], name[64];
            if (sscanf(s + 7, "%31s", addr) == 1 && strlen(addr) == 17) {
                const char *nm = s + 7 + 17;
                while (*nm == ' ') nm++;
                snprintf(name, sizeof name, "%.63s", *nm ? nm : addr);
                memset(&out[n], 0, sizeof out[n]);
                snprintf(out[n].addr, sizeof out[n].addr, "%s", addr);
                snprintf(out[n].name, sizeof out[n].name, "%s", name);
                n++;
            }
        }
        if (!nl) break;
        s = nl + 1;
    }
    for (unsigned i = 0; i < n; i++) {
        char info[1024];
        char *iv[] = { "bluetoothctl", "info", out[i].addr, NULL };
        if (run_argv(info, sizeof info, 5, iv) == 0 && strstr(info, "Connected: yes"))
            out[i].connected = 1;
    }
    qsort(out, n, sizeof *out, dev_cmp);
    return n;
}

static int live_forget(const char *addr)
{
    char *av[] = { "bluetoothctl", "remove", (char *)addr, NULL };
    char out[256];
    return run_argv(out, sizeof out, 8, av) == 0 ? 0 : -1;
}

static int live_new_pair(const dev_t_ *now, unsigned nnow, dev_t_ *added)
{
    for (unsigned i = 0; i < nnow; i++) {
        int seen = 0;
        for (unsigned j = 0; j < nsnap; j++)
            if (!strcasecmp(now[i].addr, snap[j].addr)) { seen = 1; break; }
        if (!seen) { *added = now[i]; return 1; }
    }
    return 0;
}

static void live_trust_connect(const char *addr)
{
    bt_cmd("trust", addr, NULL);
    bt_cmd("connect", addr, NULL);
}

/* ---- common list / window ------------------------------------------------ */

static int backend_ready(void)         /* never call with mx held: may run bluetoothctl */
{
    if (use_fake) return fake_ready();
    return live_probe_ready();
}

/* mx must not be held. Only one trust+connect per PAIR window. */
static void live_trust_connect_once(const char *addr)
{
    pthread_mutex_lock(&mx);
    if (trust_connect_done) { pthread_mutex_unlock(&mx); return; }
    trust_connect_done = 1;
    pthread_mutex_unlock(&mx);
    live_trust_connect(addr);
}

static unsigned backend_load(dev_t_ *out, unsigned max)
{
    if (use_fake) return fake_load(out, max);
    if (!adapter_sysfs()) return 0;
    return live_load(out, max);
}


static unsigned fake_take_ms(const char *name)
{
    char path[300];
    unsigned v = 0;
    if (!use_fake || !name) return 0;
    snprintf(path, sizeof path, "%s/%s", fake_dir, name);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (fscanf(f, "%u", &v) != 1) v = 0;
    fclose(f);
    unlink(path);
    return v;
}

/* ---- REV-21 D1: paired-list cache -----------------------------------------------------------------
 * PAIR 0 / PAIR i / PAIR FORGET i used to run bluetoothctl show + devices Paired + info per device on the
 * UART thread: about 2.2 s with 3 devices on the Pi 3, longer than the AVBRX wait (1.17 s at 0.89 MHz), so
 * the CoCo timed out, resent, and read later answers as the replies to newer questions. The pair thread
 * now loads the list (on start, when HID devices come and go, after pair/forget, every PAIR_CACHE_SEC,
 * and on every window poll) and the answers are copied from memory. A cheap backend (the fake one
 * without AVB_PAIR_LOAD_DELAY_MS) still loads on demand so tests see file edits at once. */
#define PAIR_CACHE_SEC 15
static pthread_mutex_t cache_mx = PTHREAD_MUTEX_INITIALIZER;
static dev_t_ cache_dev[PAIR_MAX_DEV];
static unsigned cache_n;
static int cache_valid;                /* one load has finished */
static int cache_ready = 0;            /* backend ready at that load */
static time_t cache_time;

static int cache_on_demand(void) { return use_fake && !fake_load_delay_ms; }

static void cache_store(const dev_t_ *d, unsigned n, int ready)
{
    pthread_mutex_lock(&cache_mx);
    if (n > PAIR_MAX_DEV) n = PAIR_MAX_DEV;
    if (n) memcpy(cache_dev, d, n * sizeof d[0]);
    cache_n = n; cache_ready = ready; cache_valid = 1; cache_time = time(NULL);
    pthread_mutex_unlock(&cache_mx);
}

static void cache_refresh(void)        /* never with mx or cache_mx held: may fork bluetoothctl */
{
    cache_dirty = 0;
    dev_t_ all[PAIR_MAX_DEV];
    int ready = backend_ready();
    unsigned n = ready ? backend_load(all, PAIR_MAX_DEV) : 0;
    cache_store(all, n, ready);
}

static void cache_drop(const char *addr)
{
    pthread_mutex_lock(&cache_mx);
    unsigned w = 0;
    for (unsigned j = 0; j < cache_n; j++)
        if (strcasecmp(cache_dev[j].addr, addr)) cache_dev[w++] = cache_dev[j];
    cache_n = w;
    pthread_mutex_unlock(&cache_mx);
}

/* Copy of the list; returns 1 if the backend is ready. Never with mx held. */
static int cache_get(dev_t_ *out, unsigned *n)
{
    if (cache_on_demand() || !cache_valid) cache_refresh();   /* !cache_valid: only before the first load */
    pthread_mutex_lock(&cache_mx);
    *n = cache_n;
    if (cache_n) memcpy(out, cache_dev, cache_n * sizeof out[0]);
    int r = cache_ready;
    pthread_mutex_unlock(&cache_mx);
    return r;
}

/* Read the fake ready flag without incrementing ready_probes (pair_cmd peek). */
static int fake_ready_value(void)
{
    char path[300];
    snprintf(path, sizeof path, "%s/ready", fake_dir);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int v = 0; if (fscanf(f, "%d", &v) != 1) v = 0;
    fclose(f);
    return v != 0;
}

static void clear_sticky_locked(void)
{
    sticky = 0;
    sticky_until = 0;
    if (!is_open_status(status))
        status = PAIR_ST_IDLE;
}

static int sticky_hold_expired_locked(void)
{
    if (status != PAIR_ST_PAIRED || !sticky || sticky_until == 0) return 1;
    time_t now = time(NULL);
    return now == (time_t)-1 || now >= sticky_until;
}

/* Publish a terminal status immediately (before trust/connect or window stop). */
static void publish_result_locked(int st)
{
    win_gen++;
    discovery_wanted = 0;
    start_wanted = 0;
    window_ready = 0;
    agent_cancel = 1;
    pthread_cond_broadcast(&cv);
    status = st;
    sticky = sticky_status(st);
    if (st == PAIR_ST_PAIRED) {
        time_t now = time(NULL);
        sticky_until = (now == (time_t)-1) ? 0 : now + (time_t)sticky_hold_sec;
    } else {
        sticky_until = 0;
    }
    window_end = 0;
    pin_code = 0; pin_digits = 0;
    agent_wait = 0;
    pairing_busy = 0;
    pair_tries = 0;
    pair_path[0] = 0;
    trust_connect_done = 0;
    clear_found_locked();
}

static void close_window_locked(int st)
{
    int was_open = is_open_status(status);
    int live = !use_fake;
    if (st == PAIR_ST_TIMEOUT) plat_log("pair: timeout");
    publish_result_locked(st);
    if (!was_open) return;
    if (!live) {
        char p[300]; snprintf(p, sizeof p, "%s/window", fake_dir);
        unlink(p);
        fake_discovery_set(0);
        return;
    }
    /* REV-21 D2: never stop the live window on the caller's thread (RESET and PAIR polls run on the UART
     * thread; live_window_stop forks bluetoothctl and took 1.4 s on the Pi). pair_thread does it. */
    stop_wanted = 1;
    pthread_cond_broadcast(&cv);
}

/* mx held on entry; always returns with mx released. Probe/load/start stay off the UART thread. */
static void start_window_work(void)
{
    unsigned sec = window_sec;
    int fake = use_fake;
    unsigned gen = win_gen;                 /* REV-21 D2: a RESET or close bumps it; then do not start */
    start_wanted = 0;
    pthread_mutex_unlock(&mx);

    unsigned delay_ms = fake ? fake_take_ms("start_delay_ms") : 0;
    if (delay_ms) usleep((useconds_t)delay_ms * 1000U);

    if (fake) {
        if (!fake_ready()) {
            pthread_mutex_lock(&mx);
            if (status == PAIR_ST_LISTENING && !window_ready) {
                status = PAIR_ST_IDLE;
                sticky = 0;
            }
            pthread_mutex_unlock(&mx);
            return;
        }
        char path[300];
        snprintf(path, sizeof path, "%s/window", fake_dir);
        FILE *f = fopen(path, "w");
        if (f) { fprintf(f, "open\n"); fclose(f); }
        dev_t_ now[PAIR_MAX_DEV];
        unsigned n = fake_load(now, PAIR_MAX_DEV);
        pthread_mutex_lock(&mx);
        if (n) memcpy(snap, now, n * sizeof now[0]);
        nsnap = n;
        ntried = 0; pairing_busy = 0; trust_connect_done = 0;
        post_pair_work = 0;
        offered_addr[0] = 0; offered_name[0] = 0; trust_addr[0] = 0;
        last_load_n = ~0u; last_load_log = 0;
        clear_found_locked();
        if (!is_open_status(status) || gen != win_gen) {
            unlink(path);
            plat_log("pair: window closed (RESET or result) before discovery started; not starting it");
            pthread_mutex_unlock(&mx);
            return;
        }
        fake_discovery_set(1);
        window_ready = 1;
        pthread_mutex_unlock(&mx);
        return;
    }

    if (!live_probe_ready()) {
        pthread_mutex_lock(&mx);
        if (status == PAIR_ST_LISTENING && !window_ready) {
            status = PAIR_ST_IDLE;
            sticky = 0;
        }
        pthread_mutex_unlock(&mx);
        return;
    }
    dev_t_ now[PAIR_MAX_DEV];
    unsigned n = backend_load(now, PAIR_MAX_DEV);
    plat_log("pair: backend_load start n=%u", n);
    cache_store(now, n, 1);
    pthread_mutex_lock(&mx);
    int still = is_open_status(status) && gen == win_gen;
    pthread_mutex_unlock(&mx);
    if (!still) { plat_log("pair: window closed (RESET or result) before discovery started; not starting it"); return; }
    live_window_start(sec);
    pthread_mutex_lock(&mx);
    if (!is_open_status(status) || gen != win_gen) {     /* closed while starting: stop it again now */
        pthread_mutex_unlock(&mx);
        plat_log("pair: window closed while starting; stopping discovery");
        live_window_stop();
        return;
    }
    if (n) memcpy(snap, now, n * sizeof now[0]);
    nsnap = n;
    last_load_n = n;
    window_ready = 1;
    pthread_mutex_unlock(&mx);
}

static void *pair_thread(void *a)
{
    (void)a;
    while (running) {
        pthread_mutex_lock(&mx);
        if (!running) { pthread_mutex_unlock(&mx); break; }
        if (!start_wanted) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 200000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&cv, &mx, &ts);
            if (!running) { pthread_mutex_unlock(&mx); break; }
        }
        if (stop_wanted) {                  /* REV-21 D2: RESET / close asked for the live window to stop */
            stop_wanted = 0;
            pthread_mutex_unlock(&mx);
            if (!use_fake) live_window_stop();
            continue;
        }
        if (start_wanted) {
            start_window_work();   /* releases mx */
            continue;
        }
        if (forget_n) {                     /* REV-21 D1: PAIR FORGET i answered at once; remove here */
            char addr[18], name[64];
            snprintf(addr, sizeof addr, "%s", forget_q[0]);
            snprintf(name, sizeof name, "%s", forget_qname[0]);
            for (unsigned k = 1; k < forget_n; k++) {
                memcpy(forget_q[k - 1], forget_q[k], sizeof forget_q[0]);
                memcpy(forget_qname[k - 1], forget_qname[k], sizeof forget_qname[0]);
            }
            forget_n--;
            pthread_mutex_unlock(&mx);
            forget_now(addr, name);
            cache_refresh();
            continue;
        }
        if (post_pair_work) {
            char addr[18];
            snprintf(addr, sizeof addr, "%s", trust_addr);
            post_pair_work = 0;
            unsigned delay_ms = use_fake ? fake_take_ms("post_pair_delay_ms") : 0;
            int live = !use_fake;
            pthread_mutex_unlock(&mx);
            if (delay_ms) usleep((useconds_t)delay_ms * 1000U);
            if (live) {
                if (addr[0]) live_trust_connect_once(addr);
                live_window_stop();
            } else {
                pthread_mutex_lock(&mx);
                char path[300]; snprintf(path, sizeof path, "%s/window", fake_dir);
                unlink(path);
                fake_discovery_set(0);
                pthread_mutex_unlock(&mx);
            }
            continue;
        }
        if (!is_open_status(status) || !window_ready) {
            /* REV-21 D1: keep the paired-list cache fresh off the UART thread (HID add/remove, pair, forget
             * mark it dirty; otherwise every PAIR_CACHE_SEC). A cheap backend (fake, no delay) loads on demand. */
            int due = !cache_on_demand() && (cache_dirty || !cache_valid || time(NULL) >= cache_time + PAIR_CACHE_SEC);
            pthread_mutex_unlock(&mx);
            if (due) cache_refresh();
            continue;
        }
        dev_t_ added; int got = 0, fail = 0;
        dev_t_ now[PAIR_MAX_DEV]; unsigned nnow = 0;
        if (use_fake) {
            int ev = fake_event(&added);
            if (ev == 1) got = 1;
            else if (ev == -1) fail = 1;
        } else {
            pthread_mutex_unlock(&mx);
            nnow = backend_load(now, PAIR_MAX_DEV);
            cache_store(now, nnow, 1);
            pthread_mutex_lock(&mx);
            if (is_open_status(status) && window_ready)
                got = live_new_pair(now, nnow, &added);
            /* Bounded: log when the count changes, a new pair appears, or every 2 s. */
            time_t nowt = time(NULL);
            int changed = (nnow != last_load_n) || got;
            int due = (last_load_log == 0 || nowt == (time_t)-1 || nowt >= last_load_log + 2);
            if (changed || due) {
                last_load_n = nnow;
                last_load_log = nowt;
                int listed = 0;
                if (offered_addr[0]) {
                    for (unsigned i = 0; i < nnow; i++)
                        if (mac_equal(now[i].addr, offered_addr)) { listed = 1; break; }
                }
                if (got)
                    plat_log("pair: backend_load n=%u new=%s", nnow, added.addr);
                else
                    plat_log("pair: backend_load n=%u (no new pair)%s", nnow,
                             listed ? ", offered address is listed" : "");
            }
        }
        if (fail) {
            plat_log("pair: failed");
            close_window_locked(PAIR_ST_FAILED);
            pthread_mutex_unlock(&mx);
            continue;
        }
        if (got) {
            publish_paired_locked(added.addr, added.name, "devices Paired");
            pthread_mutex_unlock(&mx);
            continue;
        }
        if (is_open_status(status) && window_secs_locked() == 0)
            close_window_locked(PAIR_ST_TIMEOUT);
        else if (is_open_status(status))
            maybe_flush_pending_locked();
        pthread_mutex_unlock(&mx);
    }
    return NULL;
}

void pair_init(void)
{
    const char *e = getenv("AVB_PAIR_WINDOW");
    if (e && *e) {
        unsigned v = (unsigned)atoi(e);
        if (v >= 1 && v <= 600) window_sec = v;
    }
    e = getenv("AVB_PAIR_FAKE");
    if (e && *e) { snprintf(fake_dir, sizeof fake_dir, "%s", e); use_fake = 1; }
    e = getenv("AVB_PAIR_LOAD_DELAY_MS");
    if (e && *e) { int v = atoi(e); if (v > 0 && v <= 20000) fake_load_delay_ms = (unsigned)v; }
    e = getenv("AVB_PAIR_STICKY_HOLD");
    if (e && *e) {
        int v = atoi(e);
        if (v >= 0 && v <= 60) sticky_hold_sec = (unsigned)v;
    }
    status = PAIR_ST_IDLE; sticky = 0; agent_pid = -1;
    pin_code = 0; pin_digits = 0; agent_wait = 0; agent_cancel = 0; reply_kind = 0;
    start_wanted = 0; window_ready = 0; sticky_until = 0;
    running = 1;
    if (pthread_create(&thr, NULL, pair_thread, NULL)) { running = 0; return; }
    if (use_fake) plat_log("pair: fake backend %s, window %u s", fake_dir, window_sec);
    else if (!adapter_sysfs()) plat_log("pair: no Bluetooth adapter (hci0); PAIR reports not ready");
    else plat_log("pair: Bluetooth adapter present, window %u s", window_sec);
}

void pair_shutdown(void)
{
    if (!running) return;
    running = 0;
#ifdef AVB_HAVE_SYSTEMD
    pthread_mutex_lock(&mx);
    agent_cancel = 1;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
#endif
    pthread_join(thr, NULL);
#ifdef AVB_HAVE_SYSTEMD
    if (agent_thr_on) { pthread_join(agent_thr, NULL); agent_thr_on = 0; }
    if (disc_thr_on) { pthread_join(disc_thr, NULL); disc_thr_on = 0; }
#endif
    pthread_mutex_lock(&mx);
    if (is_open_status(status)) close_window_locked(PAIR_ST_IDLE);
    int stop = stop_wanted; stop_wanted = 0;
    pthread_mutex_unlock(&mx);
    if (stop && !use_fake) live_window_stop();         /* pair_thread has exited: stop it here */
    stop_ctl_agent();
}

void pair_cmd(int16_t out[16], unsigned *nw, unsigned filter)
{
    unsigned k;
    for (k = 0; k < 16; k++) out[k] = 0;
    if (nw) *nw = 4;
    out[0] = PAIR_ST_NOBT;
    pthread_mutex_lock(&mx);
    /* PAIR KEYBOARD/MOUSE/PAD/KEYS: drop a held status 2 and open a new window. */
    if (filter && sticky)
        clear_sticky_locked();
    if (is_open_status(status) || sticky) {
        if (!ready_locked()) { status = PAIR_ST_IDLE; sticky = 0; sticky_until = 0; out[0] = PAIR_ST_NOBT; pthread_mutex_unlock(&mx); return; }
    }
    if (is_open_status(status)) {
        unsigned left = window_secs_locked();
        if (!left) {
            close_window_locked(PAIR_ST_TIMEOUT);
            pack_status_locked(out);
            clear_sticky_locked();
        } else if (status == PAIR_ST_FOUND) {
            pack_found_locked(out);
            if (nw) *nw = 16;
        } else {
            pack_status_locked(out);
        }
        pthread_mutex_unlock(&mx);
        return;
    }
    if (sticky) {
        pack_status_locked(out);
        out[1] = 0;
        /* Hold status 2 so a missed CoCo frame can still be retried. */
        if (sticky_hold_expired_locked())
            clear_sticky_locked();
        pthread_mutex_unlock(&mx);
        return;
    }
    /* idle: request a window and return LISTENING immediately (no bluetoothctl here). */
    if (!filter) filter = PAIR_FILTER_ANY;
    scan_filter = filter;
    if (use_fake) {
        if (!fake_ready_value()) { out[0] = PAIR_ST_NOBT; pthread_mutex_unlock(&mx); return; }
    } else if (!adapter_sysfs()) {
        status = PAIR_ST_IDLE; sticky = 0; sticky_until = 0;
        out[0] = PAIR_ST_NOBT;
        pthread_mutex_unlock(&mx);
        return;
    }
    start_wanted = 1;
    window_ready = 0;
    nsnap = 0;
    ntried = 0; pairing_busy = 0; trust_connect_done = 0;
    clear_found_locked();
    status = PAIR_ST_LISTENING;
    window_end = time(NULL) + (time_t)window_sec;
    sticky = 0; sticky_until = 0;
    pack_status_locked(out);
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
}

static void pack_entry(int16_t w[16], const dev_t_ *d, unsigned i, unsigned count, int st)
{
    unsigned k;
    for (k = 0; k < 16; k++) w[k] = 0;
    w[0] = (int16_t)st;
    if (st == PAIR_ST_IDLE && d) {
        unsigned L = (unsigned)strlen(d->name);
        if (L > PAIR_NAME_CHARS) L = PAIR_NAME_CHARS;
        w[1] = (int16_t)L;
        for (k = 0; k < L; k++) {
            unsigned wi = 2 + k / 2;
            unsigned ch = (unsigned char)d->name[k];
            if ((k % 2) == 0) w[wi] = (int16_t)(ch << 8);
            else w[wi] = (int16_t)(((unsigned)w[wi] & 0xFF00) | ch);
        }
        w[10] = (int16_t)i;
        w[11] = (int16_t)count;
        unsigned mac[6] = { 0 };
        sscanf(d->addr, "%x:%x:%x:%x:%x:%x", &mac[0], &mac[1], &mac[2], &mac[3], &mac[4], &mac[5]);
        w[12] = (int16_t)((mac[0] << 8) | mac[1]);
        w[13] = (int16_t)((mac[2] << 8) | mac[3]);
        w[14] = (int16_t)((mac[4] << 8) | mac[5]);
        w[15] = (int16_t)(d->connected ? 1 : 0);
    } else {
        w[10] = (int16_t)i;
        w[11] = (int16_t)count;
        w[0] = (int16_t)st;
    }
}

void pair_list(unsigned i, int16_t out[16], unsigned *nw)
{
    unsigned k; for (k = 0; k < 16; k++) out[k] = 0;
    *nw = 4;
    pthread_mutex_lock(&mx);
    clear_sticky_locked();
    offered_addr[0] = 0; offered_name[0] = 0;
    post_pair_work = 0; trust_addr[0] = 0;
    pthread_mutex_unlock(&mx);
    /* REV-21 D1: answered from the in-memory cache (no bluetoothctl on the UART thread). */
    dev_t_ all[PAIR_MAX_DEV];
    unsigned n = 0;
    if (!cache_get(all, &n)) { out[0] = PAIR_ST_NOBT; return; }
    if (i == 0) { out[0] = 0; out[1] = (int16_t)n; *nw = 4; return; }
    *nw = 16;
    if (i < 1 || i > n) { pack_entry(out, NULL, i, n, PAIR_ST_NOENT); return; }
    pack_entry(out, &all[i - 1], i, n, 0);
}

/* Remove one paired device now (pair_thread, or the caller for a cheap fake backend). */
static int forget_now(const char *addr, const char *known_name)
{
    dev_t_ all[PAIR_MAX_DEV];
    char name[64] = "";
    if (known_name) snprintf(name, sizeof name, "%s", known_name);
    int rc;
    if (use_fake) {
        unsigned n = fake_load(all, PAIR_MAX_DEV), j, w = 0;
        for (j = 0; j < n; j++) {
            if (!strcasecmp(all[j].addr, addr)) { snprintf(name, sizeof name, "%s", all[j].name); continue; }
            all[w++] = all[j];
        }
        rc = fake_save(all, w);
    } else {
        rc = live_forget(addr);
    }
    plat_log("pair: forget %s (%s)%s", name[0] ? name : addr, addr, rc == 0 ? "" : " failed");
    return rc;
}

void pair_forget(unsigned i, int16_t out[4])
{
    out[0] = PAIR_ST_NOENT; out[1] = out[2] = out[3] = 0;
    pthread_mutex_lock(&mx);
    clear_sticky_locked();
    pthread_mutex_unlock(&mx);
    dev_t_ all[PAIR_MAX_DEV];
    unsigned n = 0;
    if (!cache_get(all, &n)) { out[0] = PAIR_ST_NOBT; return; }
    if (i < 1 || i > n) { out[0] = PAIR_ST_NOENT; out[2] = (int16_t)n; return; }
    char addr[18];
    snprintf(addr, sizeof addr, "%s", all[i - 1].addr);
    if (cache_on_demand()) {                           /* cheap backend: forget now, answer the real result */
        int rc = forget_now(addr, all[i - 1].name);
        cache_get(all, &n);
        out[0] = rc == 0 ? 0 : PAIR_ST_NOENT;
        out[2] = (int16_t)n;
        return;
    }
    /* REV-21 D1: answer at once (bluetoothctl remove + a reload took 2-3 s on the UART thread); drop the entry
     * from the cache now and let pair_thread remove it from BlueZ. A failure is logged. */
    pthread_mutex_lock(&mx);
    if (forget_n >= 8) {                                  /* 8 removals still waiting: refuse, nothing changed */
        pthread_mutex_unlock(&mx);
        plat_log("pair: forget %s refused: 8 removals still waiting", addr);
        out[2] = (int16_t)n;
        return;
    }
    snprintf(forget_q[forget_n], sizeof forget_q[0], "%s", addr);
    snprintf(forget_qname[forget_n], sizeof forget_qname[0], "%s", all[i - 1].name);
    forget_n++;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mx);
    cache_drop(addr);
    out[0] = 0;
    out[2] = (int16_t)(n - 1);
}

static void reply_to_agent_locked(int kind, unsigned long pin, int16_t out[4])
{
    if (kind == 2 || kind == 3) {                             /* YES / NO */
        if (status != PAIR_ST_CONFIRM) { pack_status_locked(out); return; }
        reply_kind = kind;
        pthread_cond_broadcast(&cv);
        if (kind == 3) {                                      /* NO: fail the window */
            close_window_locked(PAIR_ST_FAILED);
            pack_status_locked(out);
            return;
        }
        status = PAIR_ST_LISTENING;                           /* YES: stay in the window */
        pack_status_locked(out);
        return;
    }
    if (kind == 1) {                                          /* PIN */
        if (status != PAIR_ST_NEEDPIN) { pack_status_locked(out); return; }
        reply_pin = pin;
        reply_kind = 1;
        pthread_cond_broadcast(&cv);
        status = PAIR_ST_LISTENING;
        pack_status_locked(out);
        return;
    }
    pack_status_locked(out);
}

/* Transient Device1.Pair failures worth one retry after discovery is stopped.
 * ConnectionAttemptFailed (sometimes org.bluez.Error.Failed with that message)
 * is what the Pi 3 BCM chip returns when LE Pair runs during a scan. */
static int is_transient_pair_error(const char *name, const char *msg)
{
    if (!name) name = "";
    if (!msg) msg = "";
    if (strstr(name, "AlreadyExists") || strstr(name, "Authentication")
        || strstr(name, "Canceled") || strstr(name, "Rejected")
        || strstr(name, "InvalidArguments"))
        return 0;
    if (strstr(name, "ConnectionAttemptFailed") || strstr(name, "NotReady")
        || strstr(name, "InProgress") || strstr(name, "Busy"))
        return 1;
    if (strstr(msg, "Connection attempt failed") || strstr(msg, "ConnectionAttemptFailed")
        || strstr(msg, "le-connection") || strstr(msg, "br-connection-canceled"))
        return 1;
    if (strstr(name, "org.bluez.Error.Failed")
        && (strstr(msg, "onnect") || strstr(msg, "ailed") || !msg[0]))
        return 1;
    return 0;
}

/* mx held. Stop fake discovery (must not use fake_discovery_set: that clears pairing_busy)
 * and honour AVB_PAIR_FAKE/pair_error: "once:ERROR" fails the first attempt only. */
static void fake_begin_pair_locked(void)
{
    char p[300], err[192] = "";
    int once = 0, attempt;
    if (discovery_on) {
        snprintf(p, sizeof p, "%s/discovery", fake_dir);
        FILE *f = fopen(p, "w");
        if (f) { fprintf(f, "off\n"); fclose(f); }
        discovery_on = 0;
        discovery_wanted = 0;
        plat_log("pair: discovery off (pairing)");
    }
    pair_tries = 0;
    for (attempt = 0; attempt < 2; attempt++) {
        err[0] = 0; once = 0;
        snprintf(p, sizeof p, "%s/pair_error", fake_dir);
        FILE *f = fopen(p, "r");
        if (f) {
            if (fgets(err, sizeof err, f)) {
                char *nl = strchr(err, '\n'); if (nl) *nl = 0;
                if (!strncasecmp(err, "once:", 5)) {
                    once = 1;
                    memmove(err, err + 5, strlen(err + 5) + 1);
                }
            }
            fclose(f);
            if (once) unlink(p);
        }
        if (!err[0]) return;                                 /* no injected error: wait for a paired event */
        plat_log("pair: pair failed (%s)", err);
        if (attempt == 0 && is_transient_pair_error(err, err)) {
            pair_tries = 1;
            plat_log("pair: retry after %s", err);
            continue;
        }
        pairing_busy = 0;
        if (is_open_status(status)) close_window_locked(PAIR_ST_FAILED);
        return;
    }
}

void pair_yes(int16_t out[4])
{
    out[0] = PAIR_ST_NOBT; out[1] = out[2] = out[3] = 0;
    pthread_mutex_lock(&mx);
    if (!ready_locked()) { out[0] = PAIR_ST_NOBT; pthread_mutex_unlock(&mx); return; }
    if (status == PAIR_ST_FOUND) {
        plat_log("pair: pairing %s (%s)", found_name[0] ? found_name : found_addr, found_addr);
        pairing_busy = 1;
        pair_tries = 0;
        discovery_wanted = 0;
        if (use_fake)
            pair_wanted = 0;
        else
            pair_wanted = found_path[0] ? 1 : 0;
        status = PAIR_ST_LISTENING;
        if (use_fake) {
            fake_begin_pair_locked();
            pack_status_locked(out);
            pthread_mutex_unlock(&mx);
            return;
        }
        pack_status_locked(out);
        if (!pair_wanted) {
            pairing_busy = 0;
            close_window_locked(PAIR_ST_FAILED);
            pack_status_locked(out);
        }
        pthread_mutex_unlock(&mx);
        return;
    }
    reply_to_agent_locked(2, 0, out);
    pthread_mutex_unlock(&mx);
}

void pair_no(int16_t out[4])
{
    out[0] = PAIR_ST_NOBT; out[1] = out[2] = out[3] = 0;
    pthread_mutex_lock(&mx);
    if (!ready_locked()) { out[0] = PAIR_ST_NOBT; pthread_mutex_unlock(&mx); return; }
    if (status == PAIR_ST_FOUND) {
        plat_log("pair: declined %s (%s)", found_name[0] ? found_name : found_addr, found_addr);
        if (found_addr[0]) mark_tried(found_addr);
        clear_found_locked();
        status = PAIR_ST_LISTENING;
        rescan_wanted = 1;
        pack_status_locked(out);
        pthread_mutex_unlock(&mx);
        return;
    }
    reply_to_agent_locked(3, 0, out);
    pthread_mutex_unlock(&mx);
}

void pair_pin(unsigned long pin, int16_t out[4])
{
    out[0] = PAIR_ST_NOBT; out[1] = out[2] = out[3] = 0;
    pthread_mutex_lock(&mx);
    if (!ready_locked()) { out[0] = PAIR_ST_NOBT; pthread_mutex_unlock(&mx); return; }
    reply_to_agent_locked(1, pin, out);
    pthread_mutex_unlock(&mx);
}

void pair_on_reset(void)
{
    pthread_mutex_lock(&mx);
    if (status == PAIR_ST_IDLE && !sticky) {
        pthread_mutex_unlock(&mx);
        return;
    }
    plat_log("pair: RESET, closing window");
    close_window_locked(PAIR_ST_IDLE);   /* REV-21 D2: live stop runs on pair_thread; returns at once */
    pthread_mutex_unlock(&mx);
}

void pair_list_changed(void)
{
    cache_dirty = 1;
}
