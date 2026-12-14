/* 1.4 USB gamepads on the Pi: Linux evdev (/dev/input/event*), no extra library. GPL-2.0-or-later.
 * A thread looks for pads every second (plug and unplug at any time), reads their events and keeps the
 * latest state. A device counts as a pad when it has ABS_X + ABS_Y and a gamepad / joystick button.
 * The daemon user needs read access to /dev/input/event* (group "input" on Raspberry Pi OS).
 * EACCES is retried (udev often chmods a new Bluetooth HOG node a moment after it appears).
 * Env: AVB_JOY=off (no pads), AVB_JOY_DIR (default /dev/input; tests point it at a folder of FIFOs). */
#define _GNU_SOURCE
#include "joy.h"
#include "remote.h"
#include "pair.h"
#include "plat.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define NBITS(x) ((((x) - 1) / (8 * sizeof(unsigned long))) + 1)
#define TEST(b, a) (((a)[(b) / (8 * sizeof(unsigned long))] >> ((b) % (8 * sizeof(unsigned long)))) & 1)

typedef struct {
    int fd; char path[128]; ino_t ino;
    struct input_absinfo abs[ABS_CNT > 0x40 ? 0x40 : ABS_CNT]; uint64_t have_abs;
    int16_t x, y, rx, ry, lt, rt; uint16_t buttons, edges; uint8_t dpad, hat;    /* edges: pressed since the last JOY n,3 */
    const uint8_t *remap;      /* REV-12: joystick-numbered buttons (BTN_TRIGGER..) -> gamepad bits, NULL = in order */
    int remote;                /* BLE remote-style: arrows / d-pad + Select/OK/Enter as fire, no analog stick */
} pad_t;

/* REV-12: old DirectInput pads (Logitech Dual Action / F310 in D mode 046d:c216, RumblePad 2 046d:c218/c219) report numbered
 * buttons 1-12 (BTN_TRIGGER.. = bits 0-11). SDL's mapping for them is a=b1 b=b2 x=b0 y=b3 lshoulder=b4 rshoulder=b5
 * ltrigger=b6 rtrigger=b7 back=b8 start=b9 lstick=b10 rstick=b11. Result bit = the bit docs/BASIC.md names by position (0 bottom = A, 1 right = B, 3 top = Y, 4 left = X,
 * 6 TL, 7 TR, 8 TL2, 9 TR2, 10 SELECT, 11 START, 13 THUMBL, 14 THUMBR). AVB_JOY_MAP=raw turns the table off. */
static const uint8_t map_dual_action[16] = { 4, 0, 1, 3, 6, 7, 8, 9, 10, 11, 13, 14, 12, 15, 5, 2 };
static const struct { uint16_t vid, pid; const uint8_t *map; } known_pads[] = {
    { 0x046d, 0xc216, map_dual_action }, { 0x046d, 0xc218, map_dual_action }, { 0x046d, 0xc219, map_dual_action },
};

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pad_t pads[JOY_MAX];
static pthread_t thr; static volatile int running;
static char dir[256] = "/dev/input";
static struct { char name[64]; ino_t ino; } skip[32]; static unsigned nskip;
static struct { char name[64]; ino_t ino; } perm[32]; static unsigned nperm; /* EACCES logged, not skipped: udev may chmod the node a moment later */
static uint16_t remote_q[REMOTE_QMAX];
static unsigned remote_qn, remote_qh, remote_qt;

static void remote_push(uint16_t code)
{
    if (!code) return;
    if (remote_qn == REMOTE_QMAX) { remote_qh = (remote_qh + 1) % REMOTE_QMAX; remote_qn--; }
    remote_q[remote_qt] = code; remote_qt = (remote_qt + 1) % REMOTE_QMAX; remote_qn++;
}

static uint16_t remote_pop(void)
{
    uint16_t c;
    if (!remote_qn) return 0;
    c = remote_q[remote_qh]; remote_qh = (remote_qh + 1) % REMOTE_QMAX; remote_qn--;
    return c;
}


static int16_t norm(const pad_t *p, unsigned code, int v, int trigger)
{
    if (code >= 0x40 || !(p->have_abs >> code & 1)) return 0;
    int lo = p->abs[code].minimum, hi = p->abs[code].maximum;
    if (hi <= lo) return 0;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    if (trigger) return (int16_t)(((int64_t)(v - lo) * 255 + (hi - lo) / 2) / (hi - lo));
    int64_t t = ((int64_t)(v - lo) * 254 + (hi - lo) / 2) / (hi - lo) - 127;   /* -127..127, centre 0 */
    return (int16_t)t;
}

static void apply(pad_t *p, const struct input_event *e)
{
    if (e->type == EV_KEY) {
        int bit = -1;
        if (e->code >= BTN_SOUTH && e->code <= BTN_THUMBR) bit = e->code - BTN_SOUTH;          /* 0x130-0x13E */
        else if (e->code >= BTN_TRIGGER && e->code <= BTN_DEAD) { bit = e->code - BTN_TRIGGER; if (p->remap && bit < 16) bit = p->remap[bit]; }   /* 0x120-0x12F */
        else if (e->code >= BTN_DPAD_UP && e->code <= BTN_DPAD_RIGHT) {
            uint8_t m = (uint8_t)(1u << (e->code - BTN_DPAD_UP));                            /* up down left right */
            if (e->value) p->dpad |= m; else p->dpad &= (uint8_t)~m;
        } else if (e->code == KEY_UP || e->code == KEY_DOWN || e->code == KEY_LEFT || e->code == KEY_RIGHT) {
            uint8_t m = e->code == KEY_UP ? 1 : e->code == KEY_DOWN ? 2 : e->code == KEY_LEFT ? 4 : 8;
            if (e->value) p->dpad |= m; else p->dpad &= (uint8_t)~m;
        } else if (e->code == KEY_ENTER || e->code == KEY_KPENTER || e->code == KEY_SELECT || e->code == KEY_OK) {
            bit = 0;                                                                /* fire / A */
        }
        if (bit >= 0 && bit < 16) {
            if (e->value) p->buttons |= (uint16_t)(1u << bit); else p->buttons &= (uint16_t)~(1u << bit);
            if (e->value == 1) p->edges |= (uint16_t)(1u << bit);          /* REV-13: a press is kept until JOY n,3 reads it */
        }
    } else if (e->type == EV_ABS) {
        switch (e->code) {
        case ABS_X: p->x = norm(p, ABS_X, e->value, 0); break;
        case ABS_Y: p->y = norm(p, ABS_Y, e->value, 0); break;
        case ABS_RX: p->rx = norm(p, ABS_RX, e->value, 0); break;
        case ABS_RY: p->ry = norm(p, ABS_RY, e->value, 0); break;
        case ABS_Z: case ABS_BRAKE: p->lt = norm(p, e->code, e->value, 1); break;
        case ABS_RZ: case ABS_GAS: p->rt = norm(p, e->code, e->value, 1); break;
        case ABS_HAT0X: p->hat = (uint8_t)((p->hat & 3) | (e->value < 0 ? 4 : e->value > 0 ? 8 : 0)); break;
        case ABS_HAT0Y: p->hat = (uint8_t)((p->hat & 12) | (e->value < 0 ? 1 : e->value > 0 ? 2 : 0)); break;
        }
    }
}

static int is_pad(int fd, pad_t *p)
{
    unsigned long ev[NBITS(EV_MAX + 1)] = { 0 }, key[NBITS(KEY_MAX + 1)] = { 0 }, ab[NBITS(ABS_MAX + 1)] = { 0 };
    if (ioctl(fd, EVIOCGBIT(0, sizeof ev), ev) < 0 || !TEST(EV_KEY, ev)) return 0;
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key) < 0) return 0;
    if (TEST(EV_ABS, ev) && ioctl(fd, EVIOCGBIT(EV_ABS, sizeof ab), ab) < 0) return 0;
    int stick = TEST(EV_ABS, ev) && TEST(ABS_X, ab) && TEST(ABS_Y, ab);
    int button = 0;
    for (unsigned b = BTN_JOYSTICK; b <= BTN_THUMBR; b++) if (TEST(b, key)) { button = 1; break; }
    /* A full keyboard (10+ letter keys) is not a pad, even if it has arrows and Enter
     * and BUS_BLUETOOTH (that used to steal a JOY slot from an Apple wireless keyboard). */
    {   int letters = 0;
        static const unsigned L[] = {
            KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J,
            KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T,
            KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z
        };
        for (unsigned i = 0; i < 26; i++) if (TEST(L[i], key)) letters++;
        if (letters >= 10) return 0;
    }
    int arrows = TEST(KEY_UP, key) && TEST(KEY_DOWN, key) && TEST(KEY_LEFT, key) && TEST(KEY_RIGHT, key);
    int hatbtn = TEST(BTN_DPAD_UP, key) && TEST(BTN_DPAD_RIGHT, key);
    int fire = TEST(KEY_ENTER, key) || TEST(KEY_KPENTER, key) || TEST(KEY_SELECT, key) || TEST(KEY_OK, key) || TEST(BTN_SOUTH, key);
    int remote = (arrows || hatbtn) && fire;
    if (remote && !stick) {
        struct input_id id; memset(&id, 0, sizeof id);
        if (ioctl(fd, EVIOCGID, &id) != 0 || id.bustype != BUS_BLUETOOTH) return 0;
        p->remap = NULL; p->remote = 1; p->have_abs = 0;
        p->x = p->y = p->rx = p->ry = p->lt = p->rt = 0; p->buttons = 0; p->dpad = p->hat = 0;
        unsigned long held[NBITS(KEY_MAX + 1)] = { 0 };
        if (ioctl(fd, EVIOCGKEY(sizeof held), held) >= 0) {
            static const unsigned rkeys[] = { KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER, KEY_KPENTER, KEY_SELECT, KEY_OK,
                                              BTN_DPAD_UP, BTN_DPAD_DOWN, BTN_DPAD_LEFT, BTN_DPAD_RIGHT, BTN_SOUTH };
            for (unsigned k = 0; k < sizeof rkeys / sizeof *rkeys; k++)
                if (TEST(rkeys[k], held)) { struct input_event e = { .type = EV_KEY, .code = (uint16_t)rkeys[k], .value = 1 }; apply(p, &e); }
        }
        p->edges = 0;
        return 1;
    }
    if (!stick || !button) return 0;
    p->remap = NULL; p->remote = 0;
    {
        struct input_id id; const char *mp = getenv("AVB_JOY_MAP");
        int has_gp = 0; for (unsigned b = BTN_SOUTH; b <= BTN_THUMBR; b++) if (TEST(b, key)) { has_gp = 1; break; }
        if (!has_gp && !(mp && !strcmp(mp, "raw")) && ioctl(fd, EVIOCGID, &id) == 0)
            for (unsigned k = 0; k < sizeof known_pads / sizeof *known_pads; k++)
                if (id.vendor == known_pads[k].vid && id.product == known_pads[k].pid) p->remap = known_pads[k].map;
    }
    p->have_abs = 0;
    for (unsigned c = 0; c < 0x40 && c <= ABS_MAX; c++)
        if (TEST(c, ab) && ioctl(fd, EVIOCGABS(c), &p->abs[c]) == 0) p->have_abs |= 1ull << c;
    /* start from the current state: sticks where they are now, buttons as held */
    p->x = p->y = p->rx = p->ry = p->lt = p->rt = 0; p->buttons = 0; p->dpad = p->hat = 0;
    static const unsigned codes[] = { ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_GAS, ABS_BRAKE, ABS_HAT0X, ABS_HAT0Y };
    for (unsigned k = 0; k < sizeof codes / sizeof *codes; k++)
        if (p->have_abs >> codes[k] & 1) { struct input_event e = { .type = EV_ABS, .code = (uint16_t)codes[k], .value = p->abs[codes[k]].value }; apply(p, &e); }
    unsigned long held[NBITS(KEY_MAX + 1)] = { 0 };
    if (ioctl(fd, EVIOCGKEY(sizeof held), held) >= 0)
        for (unsigned b = BTN_JOYSTICK; b <= BTN_DPAD_RIGHT; b++)
            if (TEST(b, held)) { struct input_event e = { .type = EV_KEY, .code = (uint16_t)b, .value = 1 }; apply(p, &e); }
    p->edges = 0;            /* buttons already held when the pad appeared are not presses */
    return 1;
}

static void scan(void)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    static char names[64][64]; unsigned nn = 0;
    while ((e = readdir(d)) && nn < 64)
        if (!strncmp(e->d_name, "event", 5) && strlen(e->d_name) < 64) memcpy(names[nn++], e->d_name, strlen(e->d_name) + 1);
    closedir(d);
    /* lowest event number first, so pad 0 is the first one plugged in at start-up */
    for (unsigned a = 1; a < nn; a++) for (unsigned b = a; b > 0 && atoi(names[b - 1] + 5) > atoi(names[b] + 5); b--) {
        char t[64]; memcpy(t, names[b], 64); memcpy(names[b], names[b - 1], 64); memcpy(names[b - 1], t, 64);
    }
    for (unsigned k = 0; k < nn; k++) {
        char path[128]; struct stat st;
        if ((size_t)snprintf(path, sizeof path, "%.60s/%s", dir, names[k]) >= sizeof path) continue;
        if (stat(path, &st)) continue;
        int known = 0;
        for (unsigned i = 0; i < JOY_MAX; i++) if (pads[i].fd >= 0 && pads[i].ino == st.st_ino && !strcmp(pads[i].path, path)) known = 1;
        for (unsigned i = 0; i < nskip; i++) if (skip[i].ino == st.st_ino && !strcmp(skip[i].name, names[k])) known = 1;
        if (known) continue;
        int slot = -1;
        for (unsigned i = 0; i < JOY_MAX; i++) if (pads[i].fd < 0) { slot = (int)i; break; }
        if (slot < 0) return;
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            /* Do not skip EACCES: a just-created uhid/HOG node is often root:root 600
             * until udev sets group input / 0660. The scan repeats every second. */
            if (errno == EACCES) {
                unsigned i, logged = 0;
                for (i = 0; i < nperm; i++) if (perm[i].ino == st.st_ino && !strcmp(perm[i].name, names[k])) logged = 1;
                if (!logged && nperm < 32) {
                    plat_log("joy: %s: not readable yet (waiting for udev / group input)", path);
                    memcpy(perm[nperm].name, names[k], 64); perm[nperm++].ino = st.st_ino;
                }
            }
            continue;
        }
        {   unsigned i = 0;
            while (i < nperm) {
                if (perm[i].ino == st.st_ino && !strcmp(perm[i].name, names[k])) perm[i] = perm[--nperm];
                else i++;
            }
        }
        pad_t np; memset(&np, 0, sizeof np);
        if (!is_pad(fd, &np)) {
            close(fd);
            if (nskip < 32) { memcpy(skip[nskip].name, names[k], 64); skip[nskip++].ino = st.st_ino; }
            continue;
        }
        char name[80] = "?";
        if (ioctl(fd, EVIOCGNAME(sizeof name), name) < 0) strcpy(name, "?");
        np.fd = fd; memcpy(np.path, path, sizeof np.path); np.ino = st.st_ino;
        pthread_mutex_lock(&mx); pads[slot] = np; pthread_mutex_unlock(&mx);
        plat_log("joy: pad %d = %s (%s)%s", slot, path, name, np.remap ? ", buttons mapped to the gamepad layout (numbered-button pad)" : "");
        {
            char uniq[64] = "", phys[64] = "";
            ioctl(fd, EVIOCGUNIQ(sizeof uniq), uniq);
            ioctl(fd, EVIOCGPHYS(sizeof phys), phys);
            pair_hid_claimed(uniq, phys, name);
        }
    }
}

static void *joy_thread(void *a)
{
    (void)a;
    unsigned since = 1000;
    while (running) {
        if (since >= 1000) { since = 0; scan(); }
        struct pollfd pf[JOY_MAX]; int idx[JOY_MAX]; unsigned n = 0;
        for (unsigned i = 0; i < JOY_MAX; i++) if (pads[i].fd >= 0) { pf[n].fd = pads[i].fd; pf[n].events = POLLIN; idx[n++] = (int)i; }
        int r = poll(pf, n, 20);
        since += 20;
        if (r <= 0) continue;
        for (unsigned k = 0; k < n; k++) {
            if (!pf[k].revents) continue;
            pad_t *p = &pads[idx[k]];
            struct input_event ev[32];
            ssize_t got = read(p->fd, ev, sizeof ev);
            if (got > 0) {
                pthread_mutex_lock(&mx);
                for (ssize_t j = 0; j < got / (ssize_t)sizeof *ev; j++) {
                    apply(p, &ev[j]);
                    /* REMOTE queue: presses only, and only on a remote-style pad (not a USB gamepad). */
                    if (p->remote && ev[j].type == EV_KEY && ev[j].value == 1)
                        remote_push(ev[j].code);
                }
                pthread_mutex_unlock(&mx);
            } else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {      /* unplugged */
                plat_log("joy: pad %d (%s) gone", idx[k], p->path);
                pthread_mutex_lock(&mx); close(p->fd); p->fd = -1; pthread_mutex_unlock(&mx);
            }
        }
    }
    return NULL;
}

void joy_init(void)
{
    for (unsigned i = 0; i < JOY_MAX; i++) pads[i].fd = -1;
    const char *e = getenv("AVB_JOY");
    if (e && !strcmp(e, "off")) { plat_log("joy: off (AVB_JOY=off)"); return; }
    if ((e = getenv("AVB_JOY_DIR")) && *e) snprintf(dir, sizeof dir, "%s", e);
    running = 1;
    if (pthread_create(&thr, NULL, joy_thread, NULL)) { running = 0; return; }
    plat_log("joy: watching %s for gamepads and remotes", dir);
}

void joy_shutdown(void)
{
    if (!running) return;
    running = 0; pthread_join(thr, NULL);
    for (unsigned i = 0; i < JOY_MAX; i++) if (pads[i].fd >= 0) { close(pads[i].fd); pads[i].fd = -1; }
}

unsigned joy_count(void)
{
    unsigned c = 0;
    pthread_mutex_lock(&mx);
    for (unsigned i = 0; i < JOY_MAX; i++) c += pads[i].fd >= 0;
    pthread_mutex_unlock(&mx);
    return c;
}

/* REV-13 part 3: one stick or d-pad step for a loop that runs a few times a second. The stick (-127..127) is scaled to
 * -speed..speed with a dead zone of 16 (a stick at rest reads +-1..3 on some pads; beyond the zone a step is at least 1),
 * the d-pad (or hat) is a full step and wins over the stick. */
static int16_t step_of(int v, int speed)
{
    if (v > -16 && v < 16) return 0;
    int t = v * speed / 127;
    if (!t) t = v > 0 ? 1 : -1;
    return (int16_t)t;
}

int joy_read(unsigned n, unsigned part, int16_t out[4])
{
    unsigned speed = part >> 8; part &= 0xFF;
    out[0] = -32768; out[1] = out[2] = out[3] = 0;
    if (part == 2) { out[0] = (int16_t)joy_count(); return 1; }
    if (n >= JOY_MAX || part > 3) return 0;
    if (!speed) speed = 8; else if (speed > 127) speed = 127;
    pthread_mutex_lock(&mx);
    const pad_t *p = &pads[n]; int ok = p->fd >= 0;
    if (ok && part == 0) {
        int16_t x = p->x, y = p->y; uint8_t d = (uint8_t)(p->dpad | p->hat);
        if (p->remote || !(p->have_abs >> ABS_X & 1)) {
            x = (d & 8) ? 127 : (d & 4) ? -127 : 0;
            y = (d & 2) ? 127 : (d & 1) ? -127 : 0;
        }
        out[0] = x; out[1] = y; out[2] = (int16_t)p->buttons; out[3] = (int16_t)d;
    }
    if (ok && part == 1) { out[0] = p->rx; out[1] = p->ry; out[2] = p->lt; out[3] = p->rt; }
    if (ok && part == 3) {
        uint8_t d = (uint8_t)(p->dpad | p->hat);
        int16_t dx = step_of(p->x, (int)speed), dy = step_of(p->y, (int)speed);
        if (d & 8) dx = (int16_t)speed; else if (d & 4) dx = (int16_t)-(int)speed;
        if (d & 2) dy = (int16_t)speed; else if (d & 1) dy = (int16_t)-(int)speed;
        out[0] = dx; out[1] = dy; out[2] = (int16_t)pads[n].edges; out[3] = (int16_t)p->buttons;
        pads[n].edges = 0;
    }
    pthread_mutex_unlock(&mx);
    return ok;
}

void remote_read(int16_t out[4])
{
    unsigned i, nrem = 0;
    pthread_mutex_lock(&mx);
    for (i = 0; i < JOY_MAX; i++)
        if (pads[i].fd >= 0 && pads[i].remote) nrem++;
    out[0] = (int16_t)remote_pop();
    out[1] = (int16_t)remote_qn;
    out[2] = 0;
    out[3] = (int16_t)nrem;
    pthread_mutex_unlock(&mx);
}

