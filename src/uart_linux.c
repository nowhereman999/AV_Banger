#define _GNU_SOURCE
#include "uart_linux.h"
#include "plat.h"
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <limits.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <dirent.h>
#include <stdio.h>
#include <linux/serial.h>

static speed_t bconst(int b)
{
    switch (b) {
    case 300: return B300; case 600: return B600;
    case 1200: return B1200; case 2400: return B2400; case 4800: return B4800;
    case 9600: return B9600; case 19200: return B19200; case 38400: return B38400;
    case 57600: return B57600; case 115200: return B115200; case 230400: return B230400;
    default: return 0;
    }
}

int uart_open(const char *dev, int baud, int marks)
{
    struct termios t;
    speed_t sp = bconst(baud);
    if (!sp) { plat_log("uart: unsupported baud %d", baud); return -1; }
    int fd = open(dev, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        int busy = (errno == EBUSY);                       /* TIOCEXCL held by the running daemon */
        plat_log("uart: open %s: %s%s", dev, strerror(errno), busy ? " (another avbangerd owns it; use systemctl)" : "");
        return busy ? -2 : -1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) < 0 || ioctl(fd, TIOCEXCL) < 0) {   /* one daemon per port */
        plat_log("uart: %s is in use by another process (%s); is avbanger.service (or the old cocomixer.service) running?", dev, strerror(errno));
        close(fd); return -2;
    }
    tcgetattr(fd, &t);
    cfmakeraw(&t);
    t.c_cflag &= ~(PARENB | CRTSCTS | CSIZE);
    t.c_cflag |= CS8 | CLOCAL | CREAD | CSTOPB; /* 8N2 out (gives the bit-banger re-arm time); receive accepts 8N1 */
    if (marks) {                             /* framing errors and breaks in-band: FF 00 x (break: FF 00 00) */
        t.c_iflag &= ~(IGNBRK | BRKINT | IGNPAR | ISTRIP);
        t.c_iflag |= INPCK | PARMRK;
    }
    t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0;     /* wake on every byte */
    cfsetispeed(&t, sp); cfsetospeed(&t, sp);
    tcsetattr(fd, TCSANOW, &t);
    tcflush(fd, TCIOFLUSH);
    struct serial_struct ss;                 /* USB adapters (ftdi_sio: 16 ms latency timer -> 1 ms); ignored elsewhere */
    if (ioctl(fd, TIOCGSERIAL, &ss) == 0 && !(ss.flags & ASYNC_LOW_LATENCY)) { ss.flags |= ASYNC_LOW_LATENCY; ioctl(fd, TIOCSSERIAL, &ss); }
    plat_log("uart: %s %d 8N1 in / 8N2 out%s", dev, baud, marks ? ", framing errors marked" : "");
    return fd;
}

int uart_set_baud(int fd, int baud)
{
    struct termios t; speed_t sp = bconst(baud);
    if (!sp || tcgetattr(fd, &t)) return -1;
    cfsetispeed(&t, sp); cfsetospeed(&t, sp);
    int r = tcsetattr(fd, TCSANOW, &t);
    tcflush(fd, TCIFLUSH);
    return r;
}

/* tests only (XRoar READY harness): AVB_TEST_BREAK_FD=N gets one byte per BREAK change, '1' on / '0' off */
static void test_break_note(int on)
{
    static int tfd = -2;
    if (tfd == -2) { const char *e = getenv("AVB_TEST_BREAK_FD"); tfd = e && *e ? atoi(e) : -1; }
    if (tfd >= 0) { char c = on ? '1' : '0'; if (write(tfd, &c, 1) < 0) tfd = -1; }
}
void uart_set_break(int fd, int on)
{
    test_break_note(on);
    if (ioctl(fd, on ? TIOCSBRK : TIOCCBRK) < 0) {
        static int warned;
        if (!warned++) plat_log("uart: break %s: %s", on ? "on" : "off", strerror(errno));
    }
}

static uint64_t now_us(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

void uart_pulse(int fd, unsigned us)
{
    uart_set_break(fd, 1);
    uint64_t t0 = now_us();
    while (now_us() - t0 < us) {}             /* ~100 us: BASIC polls READY every 6-11 us */
    uart_set_break(fd, 0);
}

int uart_input_pending(int fd)
{
    int n = 0;
    return ioctl(fd, FIONREAD, &n) < 0 ? 0 : n;
}

/* ---- RX pin guard: BCM283x GPLEV0 through /dev/gpiomem (no root needed: group gpio) ---- */
static volatile uint32_t *gpio;
static int gpio_pin = -1;

int uart_gpio_open(const char *dev, int pin)
{
    char rp[PATH_MAX];
    if (pin < 0 || pin > 31) return -1;
    if (!realpath(dev, rp) || (strcmp(rp, "/dev/ttyAMA0") && strcmp(rp, "/dev/ttyS0"))) {
        plat_log("uart: %s is not the GPIO UART: READY pulses without RX guard", dev);
        return -1;
    }
    int fd = open("/dev/gpiomem", O_RDONLY | O_SYNC);
    if (fd < 0) { plat_log("uart: /dev/gpiomem: %s (add the gpio group): READY pulses without RX guard", strerror(errno)); return -1; }
    void *m = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) { plat_log("uart: gpiomem mmap: %s: READY pulses without RX guard", strerror(errno)); return -1; }
    gpio = (volatile uint32_t *)m; gpio_pin = pin;
    if (!((gpio[13] >> pin) & 1)) plat_log("uart: GPIO%d (RX) reads low now (CoCo off or sending)", pin);
    plat_log("uart: READY pulses guarded by GPIO%d (RX)", pin);
    return 0;
}

int uart_rx_quiet(unsigned us)
{
    if (!gpio) return 1;
    uint64_t t0 = now_us();
    do { if (!((gpio[13] >> gpio_pin) & 1)) return 0; } while (now_us() - t0 < us);   /* GPLEV0 */
    return 1;
}

/* ---- 1.3 CoCoMp3 inverted TX: bit-bang on the TX pin through /dev/gpiomem (read-write) ---- */
static volatile uint32_t *txg;
static int txg_pin = -1;
static unsigned txg_late;

int uart_txinv_open(const char *dev, int pin)
{
    char rp[PATH_MAX];
    if (pin < 0 || pin > 27) return -1;
    if (!realpath(dev, rp) || (strcmp(rp, "/dev/ttyAMA0") && strcmp(rp, "/dev/ttyS0"))) {
        plat_log("uart: %s is not the GPIO UART: CoCoMp3 replies use normal polarity (see -y)", dev);
        return -1;
    }
    int fd = open("/dev/gpiomem", O_RDWR | O_SYNC);
    if (fd < 0) { plat_log("uart: /dev/gpiomem read-write: %s: CoCoMp3 replies use normal polarity", strerror(errno)); return -1; }
    void *m = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) { plat_log("uart: gpiomem mmap: %s: CoCoMp3 replies use normal polarity", strerror(errno)); return -1; }
    volatile uint32_t *g = m;
    unsigned fsel = (g[pin / 10] >> ((pin % 10) * 3)) & 7;
    if (fsel != 4 && fsel != 2) {             /* ALT0 = PL011 TXD0, ALT5 = mini UART TXD1 */
        plat_log("uart: GPIO%d is not in a UART function (FSEL %u): CoCoMp3 replies use normal polarity", pin, fsel);
        munmap(m, 4096); return -1;
    }
    txg = g; txg_pin = pin;
    plat_log("uart: CoCoMp3 replies bit-banged inverted on GPIO%d", pin);
    return 0;
}

static uint64_t now_ns(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

int uart_send_inverted(int fd, const uint8_t *b, unsigned n, unsigned bit_ns, int stop_bits)
{
    if (!txg) return -1;
    tcdrain(fd);
    unsigned reg = (unsigned)txg_pin / 10, sh = ((unsigned)txg_pin % 10) * 3;
    uint32_t mask = 1u << txg_pin, saved = txg[reg];
    txg[10] = mask;                                        /* GPCLR0: low = the idle level (like BREAK) */
    txg[reg] = (saved & ~(7u << sh)) | (1u << sh);         /* output */
    uint64_t t = now_ns();
    for (unsigned i = 0; i < n; i++) {
        unsigned bits = 1u | (unsigned)(uint8_t)~b[i] << 1;   /* start = high, data inverted, stop = low */
        int nb = 9 + stop_bits;
        for (int k = 0; k < nb; k++) {
            if ((bits >> k) & 1) txg[7] = mask; else txg[10] = mask;   /* GPSET0 / GPCLR0 */
            t += bit_ns;
            if (now_ns() > t - bit_ns / 2) txg_late++;
            while (now_ns() < t) {}
        }
    }
    txg[10] = mask;
    txg[reg] = saved;                                      /* back to the UART (still in BREAK) */
    if (txg_late) { plat_log("uart: CoCoMp3 reply: %u late bits (CPU busy?)", txg_late); txg_late = 0; }
    return 0;
}

/* ---- 1.4 serial port selection ---- */
static const char *envor(const char *k, const char *d) { const char *v = getenv(k); return v && *v ? v : d; }
const char *uart_fallback_path(void) { return envor("AVB_TEST_SERIAL_FALLBACK", "/dev/serial0"); }

int uart_is_gpio_uart(const char *dev)
{
    char rp[PATH_MAX];
    return realpath(dev, rp) && (!strcmp(rp, "/dev/ttyAMA0") || !strcmp(rp, "/dev/ttyS0"));
}
static int read_hex(const char *p, unsigned *v)
{
    FILE *f = fopen(p, "r"); int ok = f && fscanf(f, "%x", v) == 1;
    if (f) fclose(f);
    return ok;
}
int uart_usb_ids(const char *dev, unsigned *vid, unsigned *pid)
{
    char rp[PATH_MAX], d[PATH_MAX], p[PATH_MAX + 16];
    if (!realpath(dev, rp)) return -1;
    const char *name = strrchr(rp, '/'); name = name ? name + 1 : rp;
    if (strncmp(name, "ttyUSB", 6) && strncmp(name, "ttyACM", 6)) {      /* tests: a pty behind a link named ttyUSBn */
        name = strrchr(dev, '/'); name = name ? name + 1 : dev;
        if (strncmp(name, "ttyUSB", 6) && strncmp(name, "ttyACM", 6)) return -1;
    }
    const char *sys = envor("AVB_TEST_SYSFS", "/sys");
    if (strlen(sys) + strlen(name) + 20 >= sizeof p) return -1;
    strcpy(p, sys); strcat(p, "/class/tty/"); strcat(p, name); strcat(p, "/device");
    if (!realpath(p, d)) return -1;
    for (int up = 0; up < 4; up++) {                /* interface dir, then the USB device dir with idVendor */
        snprintf(p, sizeof p, "%s/idVendor", d);
        if (read_hex(p, vid)) { snprintf(p, sizeof p, "%s/idProduct", d); return read_hex(p, pid) ? 0 : -1; }
        char *s = strrchr(d, '/'); if (!s || s == d) break;
        *s = 0;
    }
    return -1;
}
int uart_is_acm(const char *dev)
{
    char rp[PATH_MAX];
    if (!realpath(dev, rp)) return 0;
    const char *name = strrchr(rp, '/'); name = name ? name + 1 : rp;
    return !strncmp(name, "ttyACM", 6);
}
int uart_stall_recovery(const char *mod)
{
    char p[256]; struct stat st;
    snprintf(p, sizeof p, "%s/module/%s/parameters/rx_stall_inject", envor("AVB_TEST_SYSFS", "/sys"), mod);
    return stat(p, &st) == 0;
}
static int is_chardev(const char *p, char *real, unsigned n)
{
    char rp[PATH_MAX]; struct stat st;
    if (!realpath(p, rp) || stat(rp, &st) || !S_ISCHR(st.st_mode) || strlen(rp) >= n) return 0;
    memcpy(real, rp, strlen(rp) + 1);
    return 1;
}
static int dot_filter(const struct dirent *e) { return e->d_name[0] != '.'; }
static int tty_filter(const struct dirent *e) { return !strncmp(e->d_name, "ttyUSB", 6) || !strncmp(e->d_name, "ttyACM", 6); }
static int add_cand(uart_cand_t *c, int n, int max, const char *path, int fallback)
{
    char real[UART_PATH];
    if (n >= max || !is_chardev(path, real, sizeof real)) return n;
    for (int i = 0; i < n; i++) if (!strcmp(c[i].real, real)) return n;      /* same device twice */
    snprintf(c[n].path, sizeof c[n].path, "%s", path); snprintf(c[n].real, sizeof c[n].real, "%s", real);
    c[n].fallback = fallback;
    return n + 1;
}
int uart_candidates(uart_cand_t *c, int max)
{
    int n = 0; struct dirent **l; char p[PATH_MAX];
    const char *byid = envor("AVB_TEST_SERIAL_BYID", "/dev/serial/by-id"), *dev = envor("AVB_TEST_SERIAL_DEVDIR", "/dev");
    int k = scandir(byid, &l, dot_filter, alphasort);
    for (int i = 0; i < k; i++) { snprintf(p, sizeof p, "%s/%s", byid, l[i]->d_name); n = add_cand(c, n, max, p, 0); free(l[i]); }
    if (k > 0) free(l);
    k = scandir(dev, &l, tty_filter, versionsort);
    for (int i = 0; i < k; i++) { snprintf(p, sizeof p, "%s/%s", dev, l[i]->d_name); n = add_cand(c, n, max, p, 0); free(l[i]); }
    if (k > 0) free(l);
    return add_cand(c, n, max, uart_fallback_path(), 1);
}
int uart_resolve(const char *name, char *out, unsigned n)
{
    char real[UART_PATH];
    if (strchr(name, '/')) { snprintf(out, n, "%s", name); return is_chardev(out, real, sizeof real) ? 0 : -1; }
    const char *dirs[] = { envor("AVB_TEST_SERIAL_BYID", "/dev/serial/by-id"), envor("AVB_TEST_SERIAL_BYPATH", "/dev/serial/by-path"),
                           envor("AVB_TEST_SERIAL_DEVDIR", "/dev") };
    for (unsigned i = 0; i < 3; i++) {
        snprintf(out, n, "%s/%s", dirs[i], name);
        if (is_chardev(out, real, sizeof real)) return 0;
    }
    snprintf(out, n, "%s/%s", dirs[0], name);
    return -1;
}
