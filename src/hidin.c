/* hidin.c - BASIC KEY / MOUSE (frame 2E, CAPS3 0020). GPL-2.0-or-later.
 * A thread watches /dev/input/event* (or AVB_HID_DIR) for keyboards and mice.
 * Keyboards are devices with at least 10 of KEY_A..KEY_Z; mice have REL_X+REL_Y.
 * A gamepad is not treated as either. The daemon user needs group "input".
 * Env: AVB_HID=off, AVB_HID_DIR (tests point it at a folder of FIFOs + joyshim). */
#define _GNU_SOURCE
#include "hidin.h"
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

#define HID_MAX 8
/* One internal position 0-510 (evdev REL units, clamped, never wraps). 0-255 = fine / 2, 0-63 = fine / 8, so
 * the full travel is the same for both and the middle lines up: 256 -> 128 and 32. (Before the 1 Dec 2026
 * MOUSE renumber the range was 0-504 and only the 0-63 view existed.) */
#define MOUSE_FINE 510
#define MOUSE_MID  256

typedef struct {
    int fd; char path[128]; ino_t ino;
    int kbd, mouse;
    int flag_kbd, flag_mouse;      /* REV-21 D3: counts for word 3 of KEY / MOUSE (see present_flags) */
} hid_dev_t;

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_t thr;
static volatile int running;
static char dir[256] = "/dev/input";
static hid_dev_t devs[HID_MAX];
/* Log-once lists, not permanent skips. A hid-generic stub or a remote may occupy
 * eventN, then be replaced by a real keyboard at the same name (new or reused inode). */
typedef struct { char name[64]; ino_t ino; } hid_seen_t;
static hid_seen_t skip[32];                    /* classify-fail: logged, retried each scan */
static unsigned nskip;
static hid_seen_t perm[32];                    /* EACCES logged, not skipped */
static unsigned nperm;

static int seen_has(const hid_seen_t *list, unsigned n, const char *name, ino_t ino)
{
    unsigned i;
    for (i = 0; i < n; i++) if (list[i].ino == ino && !strcmp(list[i].name, name)) return 1;
    return 0;
}
static void seen_add(hid_seen_t *list, unsigned *n, unsigned cap, const char *name, ino_t ino)
{
    if (*n >= cap || seen_has(list, *n, name, ino)) return;
    memcpy(list[*n].name, name, 64);
    list[(*n)++].ino = ino;
}
static void seen_drop(hid_seen_t *list, unsigned *n, const char *name, ino_t ino)
{
    unsigned i = 0;
    while (i < *n) {
        if (list[i].ino == ino && !strcmp(list[i].name, name)) list[i] = list[--*n];
        else i++;
    }
}
/* Drop entries whose path is gone or whose inode has changed, so a replacement can be logged. */
static void seen_evict(hid_seen_t *list, unsigned *n)
{
    unsigned i = 0;
    while (i < *n) {
        char path[128];
        struct stat st;
        if ((size_t)snprintf(path, sizeof path, "%.60s/%s", dir, list[i].name) >= sizeof path
            || stat(path, &st) || st.st_ino != list[i].ino)
            list[i] = list[--*n];
        else i++;
    }
}

static uint8_t q[HIDIN_QMAX];
static unsigned qn, qh, qt;            /* count, head, tail */
static int shift, ctrl, alt, caps;
static int mx_fine = MOUSE_MID, my_fine = MOUSE_MID;
static int32_t dx_acc, dy_acc;
static uint16_t mbuttons;

/* Linux keycode -> unshifted / shifted ASCII. Letters use caps xor shift. */
static const struct { uint16_t code; char p, s; } keymap[] = {
    { KEY_A, 'a', 'A' }, { KEY_B, 'b', 'B' }, { KEY_C, 'c', 'C' }, { KEY_D, 'd', 'D' },
    { KEY_E, 'e', 'E' }, { KEY_F, 'f', 'F' }, { KEY_G, 'g', 'G' }, { KEY_H, 'h', 'H' },
    { KEY_I, 'i', 'I' }, { KEY_J, 'j', 'J' }, { KEY_K, 'k', 'K' }, { KEY_L, 'l', 'L' },
    { KEY_M, 'm', 'M' }, { KEY_N, 'n', 'N' }, { KEY_O, 'o', 'O' }, { KEY_P, 'p', 'P' },
    { KEY_Q, 'q', 'Q' }, { KEY_R, 'r', 'R' }, { KEY_S, 's', 'S' }, { KEY_T, 't', 'T' },
    { KEY_U, 'u', 'U' }, { KEY_V, 'v', 'V' }, { KEY_W, 'w', 'W' }, { KEY_X, 'x', 'X' },
    { KEY_Y, 'y', 'Y' }, { KEY_Z, 'z', 'Z' },
    { KEY_1, '1', '!' }, { KEY_2, '2', '@' }, { KEY_3, '3', '#' }, { KEY_4, '4', '$' },
    { KEY_5, '5', '%' }, { KEY_6, '6', '^' }, { KEY_7, '7', '&' }, { KEY_8, '8', '*' },
    { KEY_9, '9', '(' }, { KEY_0, '0', ')' },
    { KEY_MINUS, '-', '_' }, { KEY_EQUAL, '=', '+' },
    { KEY_LEFTBRACE, '[', '{' }, { KEY_RIGHTBRACE, ']', '}' },
    { KEY_BACKSLASH, '\\', '|' }, { KEY_SEMICOLON, ';', ':' },
    { KEY_APOSTROPHE, '\'', '"' }, { KEY_GRAVE, '`', '~' },
    { KEY_COMMA, ',', '<' }, { KEY_DOT, '.', '>' }, { KEY_SLASH, '/', '?' },
    { KEY_SPACE, 32, 32 },
    { KEY_ENTER, 13, 13 }, { KEY_KPENTER, 13, 13 },
    { KEY_ESC, 3, 3 },                                        /* BREAK */
    { KEY_BACKSPACE, 8, 8 }, { KEY_LEFT, 8, 8 },
    { KEY_RIGHT, 9, 9 }, { KEY_TAB, 9, 9 },
    { KEY_DOWN, 10, 10 },
    { KEY_UP, 94, 94 },                                       /* CoCo up-arrow is CHR$(94) */
    { KEY_DELETE, 12, 12 },                                   /* CLEAR */
};

static int letter_count(const unsigned long *key)
{
    int n = 0, i;
    static const unsigned letters[] = {
        KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J,
        KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T,
        KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z
    };
    for (i = 0; i < 26; i++) if (TEST(letters[i], key)) n++;
    return n;
}

static int classify(int fd, int *is_kbd, int *is_mouse)
{
    unsigned long ev[NBITS(EV_MAX + 1)] = { 0 }, key[NBITS(KEY_MAX + 1)] = { 0 }, rel[NBITS(REL_MAX + 1)] = { 0 };
    *is_kbd = *is_mouse = 0;
    /* EVIOCGBIT returns the byte count on success (not 0). Only < 0 is failure. */
    if (ioctl(fd, EVIOCGBIT(0, sizeof ev), ev) < 0) return 0;
    if (TEST(EV_KEY, ev) && ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key) >= 0)
        *is_kbd = letter_count(key) >= 10;
    if (TEST(EV_REL, ev) && ioctl(fd, EVIOCGBIT(EV_REL, sizeof rel), rel) >= 0)
        *is_mouse = TEST(REL_X, rel) && TEST(REL_Y, rel);
    return *is_kbd || *is_mouse;
}

/* REV-21 D3: which claimed devices count as "a keyboard / a mouse is connected" (word 3 of KEY and MOUSE).
 * Capabilities and bus only, never names, so any brand works:
 *  - only USB and Bluetooth devices count. The Pi's own vc4-hdmi CEC input (bus 0x1E) has REL_X/REL_Y and
 *    is claimed as a "mouse" on every start; it must not make AVBMOUSE say MOUSE CONNECTED.
 *  - a keyboard+mouse node without LEDs is a mouse with extra keys (the MX Master 3 is ONE node,
 *    "keyboard+mouse", on the Pi): it sets bit 1 only. A combo keyboard with a touchpad has a
 *    Caps Lock LED and sets both. A plain keyboard sets bit 0. */
static void flag_kinds(int fd, int is_kbd, int is_mouse, int *fk, int *fm)
{
    struct input_id id; memset(&id, 0, sizeof id);
    int bus_ok = 1;
    if (ioctl(fd, EVIOCGID, &id) == 0) bus_ok = id.bustype == BUS_USB || id.bustype == BUS_BLUETOOTH;
    unsigned long ev[NBITS(EV_MAX + 1)] = { 0 };
    int led = ioctl(fd, EVIOCGBIT(0, sizeof ev), ev) >= 0 && TEST(EV_LED, ev);
    *fm = bus_ok && is_mouse;
    *fk = bus_ok && is_kbd && (!is_mouse || led);
}

static int mods_word(void)
{
    return (shift ? 1 : 0) | (ctrl ? 2 : 0) | (alt ? 4 : 0) | (caps ? 8 : 0);
}

static int map_key(unsigned code)
{
    unsigned i;
    if (ctrl && (code == KEY_C)) return 3;                    /* Ctrl+C = BREAK */
    if (ctrl && (code == KEY_L)) return 12;                   /* Ctrl+L = CLEAR */
    for (i = 0; i < sizeof keymap / sizeof *keymap; i++) {
        if (keymap[i].code != code) continue;
        char p = keymap[i].p, s = keymap[i].s;
        if (p >= 'a' && p <= 'z') return (shift ^ caps) ? s : p;
        return shift ? s : p;
    }
    return 0;
}

static void q_push(uint8_t c)
{
    if (!c) return;
    if (qn == HIDIN_QMAX) { qh = (qh + 1) % HIDIN_QMAX; qn--; }  /* drop oldest */
    q[qt] = c; qt = (qt + 1) % HIDIN_QMAX; qn++;
}

static int q_pop(void)
{
    int c;
    if (!qn) return 0;
    c = q[qh]; qh = (qh + 1) % HIDIN_QMAX; qn--;
    return c;
}

static int clamp63(int v)
{
    if (v < 0) return 0;
    if (v > 63) return 63;
    return v;
}

/* No console keystrokes during a local setup or maintenance login. */
static int console_private(void)
{
    if (access("/run/avb-local-setup", F_OK) == 0) return 1;
    int fd = open("/sys/class/tty/tty0/active", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0; /* headless systems without virtual consoles */
    char tty[16];
    ssize_t n = read(fd, tty, sizeof tty);
    close(fd);
    return n != 5 || memcmp(tty, "tty1\n", 5) != 0;
}

static void apply(hid_dev_t *d, const struct input_event *e)
{
    if (e->type == EV_KEY) {
        /* Console login and configuration input must never reach BASIC KEY. */
        if (d->kbd && console_private()) {
            qn = qh = qt = shift = ctrl = alt = caps = 0;
            return;
        }
        int on = e->value != 0;
        if (e->code == KEY_LEFTSHIFT || e->code == KEY_RIGHTSHIFT) { shift = on; return; }
        if (e->code == KEY_LEFTCTRL || e->code == KEY_RIGHTCTRL) { ctrl = on; return; }
        if (e->code == KEY_LEFTALT || e->code == KEY_RIGHTALT) { alt = on; return; }
        if (e->code == KEY_CAPSLOCK && e->value == 1) { caps = !caps; return; }
        if (d->mouse && e->value != 2) {
            if (e->code == BTN_LEFT) { if (on) mbuttons |= 1; else mbuttons &= (uint16_t)~1u; }
            else if (e->code == BTN_RIGHT) { if (on) mbuttons |= 2; else mbuttons &= (uint16_t)~2u; }
            else if (e->code == BTN_MIDDLE) { if (on) mbuttons |= 4; else mbuttons &= (uint16_t)~4u; }
        }
        if (d->kbd && e->value == 1) {                        /* press only, no typematic */
            int a = map_key(e->code);
            if (a) q_push((uint8_t)a);
        }
    } else if (e->type == EV_REL && d->mouse) {
        if (e->code == REL_X) { dx_acc += e->value; mx_fine += e->value; }
        else if (e->code == REL_Y) { dy_acc += e->value; my_fine += e->value; }
        if (mx_fine < 0) mx_fine = 0;
        if (mx_fine > MOUSE_FINE) mx_fine = MOUSE_FINE;
        if (my_fine < 0) my_fine = 0;
        if (my_fine > MOUSE_FINE) my_fine = MOUSE_FINE;
    }
}

static void scan(void)
{
    DIR *d = opendir(dir);
    if (!d) return;
    seen_evict(skip, &nskip);
    seen_evict(perm, &nperm);
    struct dirent *e;
    static char names[64][64]; unsigned nn = 0;
    while ((e = readdir(d)) && nn < 64) {
        const char *nm = e->d_name, *q;
        if (strncmp(nm, "event", 5) || !nm[5] || strlen(nm) >= 64) continue;
        for (q = nm + 5; *q; q++) if (*q < '0' || *q > '9') break;
        if (*q) continue;                                   /* event3.kind is not an evdev node */
        memcpy(names[nn++], nm, strlen(nm) + 1);
    }
    closedir(d);
    for (unsigned a = 1; a < nn; a++)
        for (unsigned b = a; b > 0 && atoi(names[b - 1] + 5) > atoi(names[b] + 5); b--) {
            char t[64]; memcpy(t, names[b], 64); memcpy(names[b], names[b - 1], 64); memcpy(names[b - 1], t, 64);
        }
    for (unsigned k = 0; k < nn; k++) {
        char path[128]; struct stat st;
        if ((size_t)snprintf(path, sizeof path, "%.60s/%s", dir, names[k]) >= sizeof path) continue;
        if (stat(path, &st)) continue;
        int known = 0;
        for (unsigned i = 0; i < HID_MAX; i++)
            if (devs[i].fd >= 0 && devs[i].ino == st.st_ino && !strcmp(devs[i].path, path)) known = 1;
        if (known) continue;
        int slot = -1;
        for (unsigned i = 0; i < HID_MAX; i++) if (devs[i].fd < 0) { slot = (int)i; break; }
        if (slot < 0) return;
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            /* Do not skip EACCES: udev may still be setting group input / 0660. */
            if (errno == EACCES) {
                unsigned i, logged = 0;
                for (i = 0; i < nperm; i++) if (perm[i].ino == st.st_ino && !strcmp(perm[i].name, names[k])) logged = 1;
                if (!logged && nperm < 32) {
                    plat_log("hid: %s: not readable yet (waiting for udev / group input)", path);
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
        int is_kbd = 0, is_mouse = 0;
        if (!classify(fd, &is_kbd, &is_mouse)) {
            close(fd);
            if (!seen_has(skip, nskip, names[k], st.st_ino)) {
                plat_log("hid: %s: not a keyboard or mouse", path);
                seen_add(skip, &nskip, 32, names[k], st.st_ino);
            }
            continue;
        }
        seen_drop(skip, &nskip, names[k], st.st_ino);
        char name[80] = "?";
        if (ioctl(fd, EVIOCGNAME(sizeof name), name) < 0) strcpy(name, "?");
        int fk = 0, fm = 0;
        flag_kinds(fd, is_kbd, is_mouse, &fk, &fm);
        pthread_mutex_lock(&mx);
        devs[slot].fd = fd;
        memcpy(devs[slot].path, path, sizeof devs[slot].path);
        devs[slot].ino = st.st_ino;
        devs[slot].kbd = is_kbd;
        devs[slot].mouse = is_mouse;
        devs[slot].flag_kbd = fk; devs[slot].flag_mouse = fm;
        pthread_mutex_unlock(&mx);
        plat_log("hid: %s = %s (%s)%s", path, name,
                 is_kbd && is_mouse ? "keyboard+mouse" : is_kbd ? "keyboard" : "mouse",
                 !fk && !fm ? "; not counted as connected (KEY/MOUSE word 3)" :
                 is_kbd && is_mouse && !fk ? "; counted as a mouse (KEY/MOUSE word 3)" : "");
        {
            char uniq[64] = "", phys[64] = "";
            ioctl(fd, EVIOCGUNIQ(sizeof uniq), uniq);
            ioctl(fd, EVIOCGPHYS(sizeof phys), phys);
            pair_hid_claimed(uniq, phys, name);
        }
        pair_list_changed();                   /* REV-21: Connected changed in the paired list */
    }
}

static void drop_dev(unsigned i)
{
    if (devs[i].fd < 0) return;
    plat_log("hid: %s gone", devs[i].path);
    close(devs[i].fd);
    devs[i].fd = -1;
    pair_list_changed();                       /* REV-21: Connected changed in the paired list */
}

/* REV-21 D3: word 3 of every KEY / MOUSE answer. bit 0 = a keyboard is connected, bit 1 = a mouse is
 * connected (see flag_kinds). mx held. */
static int16_t present_locked(void)
{
    int16_t f = 0;
    for (unsigned i = 0; i < HID_MAX; i++) {
        if (devs[i].fd < 0) continue;
        if (devs[i].flag_kbd) f |= HIDIN_HAVE_KBD;
        if (devs[i].flag_mouse) f |= HIDIN_HAVE_MOUSE;
    }
    return f;
}

static void *hid_thread(void *a)
{
    (void)a;
    unsigned since = 1000;
    while (running) {
        if (since >= 1000) { since = 0; scan(); }
        struct pollfd pf[HID_MAX]; int idx[HID_MAX]; unsigned n = 0;
        pthread_mutex_lock(&mx);
        for (unsigned i = 0; i < HID_MAX; i++)
            if (devs[i].fd >= 0) { pf[n].fd = devs[i].fd; pf[n].events = POLLIN; idx[n++] = (int)i; }
        pthread_mutex_unlock(&mx);
        int r = poll(pf, n, 20);
        since += 20;
        if (r <= 0) continue;
        pthread_mutex_lock(&mx);
        for (unsigned k = 0; k < n; k++) {
            if (!(pf[k].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            int i = idx[k];
            if (devs[i].fd < 0) continue;
            for (;;) {
                struct input_event ev;
                ssize_t nrd = read(devs[i].fd, &ev, sizeof ev);
                if (nrd == sizeof ev) apply(&devs[i], &ev);
                else if (nrd < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
                else { drop_dev((unsigned)i); break; }
            }
        }
        pthread_mutex_unlock(&mx);
    }
    return NULL;
}

void hidin_init(void)
{
    unsigned i;
    const char *e = getenv("AVB_HID");
    for (i = 0; i < HID_MAX; i++) devs[i].fd = -1;
    qn = qh = qt = 0; shift = ctrl = alt = caps = 0;
    mx_fine = MOUSE_MID; my_fine = MOUSE_MID; dx_acc = dy_acc = 0; mbuttons = 0;
    nskip = 0;
    nperm = 0;
    if (e && !strcmp(e, "off")) { plat_log("hid: off"); return; }
    e = getenv("AVB_HID_DIR");
    if (e && *e) snprintf(dir, sizeof dir, "%s", e);
    running = 1;
    if (pthread_create(&thr, NULL, hid_thread, NULL)) { running = 0; return; }
    plat_log("hid: watching %s for keyboards and mice", dir);
}

void hidin_shutdown(void)
{
    unsigned i;
    if (!running) return;
    running = 0; pthread_join(thr, NULL);
    for (i = 0; i < HID_MAX; i++) if (devs[i].fd >= 0) close(devs[i].fd);
}

void hidin_key(int16_t out[4])
{
    pthread_mutex_lock(&mx);
    out[0] = (int16_t)q_pop();
    out[1] = (int16_t)qn;
    out[2] = (int16_t)mods_word();
    out[3] = present_locked();
    pthread_mutex_unlock(&mx);
}

void hidin_mouse(unsigned part, int16_t out[4])
{
    pthread_mutex_lock(&mx);
    if (part == HIDIN_MOUSE_CENTER) {                         /* MOUSE 1: recenter, then read like MOUSE */
        mx_fine = MOUSE_MID; my_fine = MOUSE_MID;
        dx_acc = dy_acc = 0;
        part = HIDIN_MOUSE_255;
    }
    if (part == HIDIN_MOUSE_DELTA) {                          /* MOUSE 2 */
        int32_t dx = dx_acc, dy = dy_acc;
        dx_acc = dy_acc = 0;
        if (dx > 32767) dx = 32767;
        if (dx < -32767) dx = -32767;
        if (dy > 32767) dy = 32767;
        if (dy < -32767) dy = -32767;
        out[0] = (int16_t)dx; out[1] = (int16_t)dy;
    } else if (part == HIDIN_MOUSE_63) {                      /* MOUSE 0 */
        out[0] = (int16_t)clamp63(mx_fine / 8);
        out[1] = (int16_t)clamp63(my_fine / 8);
    } else {                                                  /* MOUSE (bare): 0-255 */
        int x = mx_fine / 2, y = my_fine / 2;
        out[0] = (int16_t)(x < 0 ? 0 : x > 255 ? 255 : x);
        out[1] = (int16_t)(y < 0 ? 0 : y > 255 ? 255 : y);
    }
    out[2] = (int16_t)mbuttons; out[3] = present_locked();
    pthread_mutex_unlock(&mx);
}
