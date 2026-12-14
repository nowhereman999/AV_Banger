/* uart_linux.h - serial port (Circle: replace with CSerialDevice) */
#ifndef UART_LINUX_H
#define UART_LINUX_H
#include <stdint.h>
/* marks=1: deliver framing errors / breaks in-band (PARMRK|INPCK: FF 00 x, data FF = FF FF),
 * needed by the 1.2 BASIC/AUTO link (src/avbmode.h). marks=0: plain raw bytes, as in 1.1. */
int  uart_open(const char *dev, int baud, int marks);   /* returns fd, -1 error, -2 port busy */
int  uart_set_baud(int fd, int baud);                   /* reprogram + drop pending input */
void uart_set_break(int fd, int on);                    /* hold TX in BREAK (space) or release */
void uart_pulse(int fd, unsigned us);                   /* BREAK for ~us microseconds */
int  uart_input_pending(int fd);                        /* bytes already queued in the tty */
/* Optional RX-pin guard for READY pulses (Raspberry Pi GPIO, /dev/gpiomem): */
int  uart_gpio_open(const char *dev, int pin);          /* 0 ok; -1 not available (no guard) */
int  uart_rx_quiet(unsigned us);                        /* 1 if RX stayed high for us (or no guard) */
/* 1.3 CoCoMp3: the CoCoMp3 board drives the CoCo RX with the opposite polarity to a MAX3232 (the
 * CoCo reads its idle line as 0 and a start bit as 1), so DY replies are bit-banged inverted on the
 * TX pin: GPIO switched from its UART function to output for the reply, then restored.
 * /dev/gpiomem read-write (group gpio). */
int  uart_txinv_open(const char *dev, int pin);         /* 0 ok; -1 not available */
int  uart_send_inverted(int fd, const uint8_t *b, unsigned n, unsigned bit_ns, int stop_bits);  /* -1 if not open */
/* 1.4 serial port selection (-d auto, docs/SERIAL.md). Candidates in auto order: every entry of
 * /dev/serial/by-id (name order), then any /dev/ttyUSB* / ttyACM* not already listed (version order:
 * two identical adapters without a serial number share one by-id name), then the GPIO UART
 * /dev/serial0 (fallback = 1). Test-only overrides: AVB_TEST_SERIAL_BYID, AVB_TEST_SERIAL_BYPATH,
 * AVB_TEST_SERIAL_DEVDIR (instead of /dev for ttyUSB/ttyACM) and AVB_TEST_SERIAL_FALLBACK. */
#define UART_PATH 256
typedef struct { char path[UART_PATH]; char real[UART_PATH]; int fallback; } uart_cand_t;
int  uart_candidates(uart_cand_t *c, int max);         /* number found (0 = none at all) */
const char *uart_fallback_path(void);                   /* /dev/serial0 (or the test override) */
/* explicit -d / AVB_SERIAL: a path is used as is; a bare name is looked up in by-id, by-path, then /dev.
 * Returns 0 and the path, or -1 (out gets the by-id guess so the port can still appear later). */
int  uart_resolve(const char *name, char *out, unsigned n);
int  uart_is_gpio_uart(const char *dev);                /* realpath is ttyAMA0 / ttyS0 (Pi GPIO UART) */
/* REV-20: USB vendor/product of a ttyUSB/ttyACM port from sysfs (AVB_TEST_SYSFS overrides /sys); 0 = found */
int  uart_usb_ids(const char *dev, unsigned *vid, unsigned *pid);
/* REV-20: the kernel usb-serial module MOD has the bulk-in stall recovery (its rx_stall_inject parameter exists) */
int  uart_stall_recovery(const char *mod);
int  uart_is_acm(const char *dev);              /* REV-20: ttyACM (cdc_acm recovers bulk-in stalls itself) */
#endif
