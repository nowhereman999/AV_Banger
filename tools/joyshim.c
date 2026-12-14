/* Test only (tools/test_joy.py): LD_PRELOAD shim that makes a FIFO look like an evdev gamepad to src/joy_linux.c,
 * so the real discovery + event code runs without /dev/uinput. GPL-2.0-or-later. The FIFO carries struct
 * input_event records. Axes: X Y RX RY -32768..32767, Z RZ 0..1023, HAT0X/Y -1..1; buttons A..THUMBR, DPAD.
 * A FIFO whose name ends in "9" (event9) looks like a keyboard (not a pad).
 * A FIFO whose name ends in "8" (event8) looks like a Bluetooth QWERTY keyboard
 * (BUS_BLUETOOTH, A-Z, arrows, Enter) — used to check it is not classified as a pad.
 * A FIFO whose name ends in "6" (event6) looks like a mouse (REL_X/Y + buttons).
 * A FIFO whose name ends in "7" (event7) looks like a BLE remote: BUS_BLUETOOTH,
 * arrow keys + KEY_ENTER, no analog axes.
 * An optional sidecar "<fifo>.kind" overrides that (keyboard, remote, stub, mouse,
 * pad): a test can change the caps on the same inode, or replace the FIFO (new inode).
 * REV-21 kinds for the KEY/MOUSE word 3 flags: "kbdmouse" (one Bluetooth node with letters + REL_X/Y and
 * no LEDs, like the MX Master 3), "combo" (USB keyboard + touchpad with a Caps Lock LED), "cec" (REL_X/Y
 * on bus 0x1E, like the Pi's vc4-hdmi).
 * "stub" is a hid-generic-like node with EV_KEY but not enough letters to be a keyboard.
 * EVIOCGBIT / EVIOCGKEY / EVIOCGNAME return the byte (or name) count, like the kernel,
 * not 0: hidin classify() must treat only < 0 as failure. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <linux/input.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <stdio.h>
#include <unistd.h>

static void setbit(void *a, unsigned b, unsigned len) { if (b / 8 < len) ((unsigned char *)a)[b / 8] |= (unsigned char)(1u << (b % 8)); }
/* Kernel evdev EVIOCGBIT / EVIOCGKEY return the number of bytes copied, not 0. */
static int ev_bytes(unsigned len) { return len ? (int)len : 0; }
static int fifo_ends(int fd, char c)
{
    char p[64], l[256]; snprintf(p, sizeof p, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(p, l, sizeof l - 1); if (n <= 0) return 0; l[n] = 0;
    return l[n - 1] == c;
}
enum { K_PAD = 0, K_KBD = 1, K_BTKBD = 2, K_MOUSE = 3, K_REM = 4, K_STUB = 5, K_DA = 6, K_KM = 7, K_COMBO = 8, K_CEC = 9 };
/* Sidecar "<path>.kind" wins; otherwise the last character of the FIFO name. */
static int fifo_kind(int fd)
{
    char p[64], l[512], kpath[540], kind[32];
    snprintf(p, sizeof p, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(p, l, sizeof l - 1);
    if (n <= 0) return K_PAD;
    l[n] = 0;
    snprintf(kpath, sizeof kpath, "%s.kind", l);
    FILE *f = fopen(kpath, "r");
    if (f) {
        if (fgets(kind, sizeof kind, f)) {
            size_t k = strlen(kind);
            while (k && (kind[k - 1] == '\n' || kind[k - 1] == '\r' || kind[k - 1] == ' ')) kind[--k] = 0;
            fclose(f);
            if (!strcmp(kind, "keyboard") || !strcmp(kind, "btkbd")) return K_BTKBD;
            if (!strcmp(kind, "remote")) return K_REM;
            if (!strcmp(kind, "stub")) return K_STUB;
            if (!strcmp(kind, "mouse")) return K_MOUSE;
            if (!strcmp(kind, "pad")) return K_PAD;
            if (!strcmp(kind, "da")) return K_DA;
            if (!strcmp(kind, "kbdmouse")) return K_KM;
            if (!strcmp(kind, "combo")) return K_COMBO;
            if (!strcmp(kind, "cec")) return K_CEC;
        } else fclose(f);
    }
    if (fifo_ends(fd, '9')) return K_KBD;
    if (fifo_ends(fd, '8')) return K_BTKBD;
    if (fifo_ends(fd, '6')) return K_MOUSE;
    if (fifo_ends(fd, '7')) return K_REM;
    if (fifo_ends(fd, '5')) return K_DA;
    return K_PAD;
}
int ioctl(int fd, unsigned long req, ...)
{
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    struct stat st;
    if (!fstat(fd, &st) && S_ISFIFO(st.st_mode) && _IOC_TYPE(req) == 'E') {
        unsigned nr = _IOC_NR(req), len = _IOC_SIZE(req);
        int kind = fifo_kind(fd);
        int km = (kind == K_KM), combo = (kind == K_COMBO), cec = (kind == K_CEC);
        int kbd = (kind == K_KBD || kind == K_BTKBD || km || combo), bt_kbd = (kind == K_BTKBD);
        int mouse = (kind == K_MOUSE || km || combo || cec), da = (kind == K_DA), rem = (kind == K_REM), stub = (kind == K_STUB);
        if (nr == 0x20) { memset(arg, 0, len); setbit(arg, EV_KEY, len);
            if (mouse) setbit(arg, EV_REL, len);
            if (combo) setbit(arg, EV_LED, len);
            if (!kbd && !rem && !mouse && !stub) setbit(arg, EV_ABS, len); return ev_bytes(len); }
        if (nr == 0x20 + EV_KEY) { memset(arg, 0, len);
            if (stub) { setbit(arg, KEY_ENTER, len); return ev_bytes(len); }
            if (kbd) {
                static const unsigned L[] = {
                    KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J,
                    KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T,
                    KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z, KEY_1, KEY_2, KEY_3, KEY_4,
                    KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0, KEY_ENTER, KEY_ESC, KEY_BACKSPACE,
                    KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_TAB, KEY_SPACE, KEY_DELETE,
                    KEY_LEFTSHIFT, KEY_LEFTCTRL, KEY_CAPSLOCK
                };
                for (unsigned i = 0; i < sizeof L / sizeof *L; i++) setbit(arg, L[i], len);
                return ev_bytes(len);
            }
            if (mouse) { setbit(arg, BTN_LEFT, len); setbit(arg, BTN_RIGHT, len); setbit(arg, BTN_MIDDLE, len); return ev_bytes(len); }
            if (rem) { setbit(arg, KEY_UP, len); setbit(arg, KEY_DOWN, len); setbit(arg, KEY_LEFT, len); setbit(arg, KEY_RIGHT, len);
                       setbit(arg, KEY_ENTER, len); return ev_bytes(len); }
            if (da) { for (unsigned b = BTN_TRIGGER; b < BTN_TRIGGER + 12; b++) setbit(arg, b, len); return ev_bytes(len); }
            for (unsigned b = BTN_SOUTH; b <= BTN_THUMBR; b++) setbit(arg, b, len);
            for (unsigned b = BTN_DPAD_UP; b <= BTN_DPAD_RIGHT; b++) setbit(arg, b, len); return ev_bytes(len); }
        if (nr == 0x20 + EV_REL) { memset(arg, 0, len); if (mouse) { setbit(arg, REL_X, len); setbit(arg, REL_Y, len); } return ev_bytes(len); }
        if (nr == 0x20 + EV_ABS) { memset(arg, 0, len); if (rem || kbd || mouse || stub) return ev_bytes(len);
            unsigned a[] = { ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y };
            for (unsigned k = 0; k < 8; k++) setbit(arg, a[k], len); return ev_bytes(len); }
        if (nr >= 0x40 && nr < 0x80) { struct input_absinfo *ai = arg; memset(ai, 0, sizeof *ai); unsigned c = nr - 0x40;
            if (c == ABS_Z || c == ABS_RZ) ai->maximum = 1023;
            else if (c == ABS_HAT0X || c == ABS_HAT0Y) { ai->minimum = -1; ai->maximum = 1; }
            else { ai->minimum = -32768; ai->maximum = 32767; }
            return 0; }
        if (nr == 0x02) { struct input_id *id = arg; memset(id, 0, sizeof *id);
            id->bustype = cec ? 0x1E : (rem || bt_kbd || km) ? BUS_BLUETOOTH : BUS_USB;
            id->vendor = rem ? 0x0955 : (bt_kbd ? 0x05ac : 0x046d);
            id->product = da ? 0xc216 : (rem ? 0x7214 : (bt_kbd ? 0x0255 : (mouse ? 0x0001 : 0x1234)));
            return 0; }   /* EVIOCGID */
        if (nr == 0x18) { memset(arg, 0, len); return ev_bytes(len); }           /* EVIOCGKEY: nothing held; kernel returns byte count */
        if (nr == 0x06) { int n = snprintf(arg, len, stub ? "AVB test hid-generic stub" : rem ? "AVB test remote" : bt_kbd ? "AVB test keyboard" : mouse ? "AVB test mouse" : "AVB test pad"); return n < 0 ? -1 : n; }
        return -1;
    }
    int (*real)(int, unsigned long, ...) = (int (*)(int, unsigned long, ...))dlsym(RTLD_NEXT, "ioctl");
    return real(fd, req, arg);
}
