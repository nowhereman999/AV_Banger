/* modem.h - Hayes-compatible telnet Wi-Fi modem for the AV_Banger UART (REV-17).
 * REV-17b: MODEM n, hang-up stays in command mode, AT+EXIT / RESET leave.
 * GPL-2.0-or-later. Original code; Hayes AT commands and RFC 854 only as published. */
#ifndef AVB_MODEM_H
#define AVB_MODEM_H
#include <stdint.h>

typedef struct {
    void (*serial)(void *ctx, const uint8_t *b, unsigned n); /* bytes toward the CoCo */
    void (*log)(void *ctx, const char *msg);
} modem_ops_t;

enum { MODEM_BOOK = 10, MODEM_HOST = 160, MODEM_LINE = 256, MODEM_BUF = 8192 };

typedef struct {
    modem_ops_t ops; void *ctx;
    char dir[512];
    int baud, echo, verbose, quiet, net, listen_port, flow;   /* net: 0 raw, 1 telnet, 2 auto */
    int s0, s2, s7, s12;                                      /* rings, escape, wait-s, guard 50ths */
    char book[MODEM_BOOK][MODEM_HOST];
    /* runtime */
    int on, online, cmd;                                      /* in modem, has carrier, command mode */
    int sock, listen_fd, listen6;
    uint8_t line[MODEM_LINE]; unsigned nline;
    uint8_t sx[MODEM_BUF]; unsigned nsx, isx;                 /* serial -> tcp */
    uint8_t tx[MODEM_BUF]; unsigned ntx, itx;                 /* tcp  -> serial (and result codes) */
    uint32_t now, last_rx, plus_t; int plus, plus_ok;
    int escape_on;                                            /* last serial was quiet enough to arm +++ */
    /* dial helper thread */
    volatile int dial_abort, dial_done, dial_rc, dial_join;
    int dial_sock; char dial_host[MODEM_HOST]; int dial_port, dial_telnet;
    /* incoming */
    uint32_t ring_t; int rings, pending_fd, xoff;
    /* telnet */
    int iac, iac_cmd, iac_opt, iac_sb, ttype_sent, naws_sent;
    uint8_t sb[64]; unsigned nsb;
    int telnet;                                               /* this connection uses IAC */
    int exit_req;                                             /* AT+EXIT / RESET: leave modem mode */
    int exit_auto;                                            /* 1 = RESET -> AUTO 38400; 0 = AT+EXIT -> previous BASIC */
} modem_t;

void modem_init(modem_t *m, const modem_ops_t *ops, void *ctx);
void modem_set_dir(modem_t *m, const char *dir);   /* NULL: AVB_MODEM_DIR or /sbdata/modem */
void modem_set_baud(modem_t *m, int baud);
void modem_enter(modem_t *m, const char *line);    /* "MODEM", "MODEM n", an AT line, or NULL */
void modem_rx(modem_t *m, const uint8_t *b, unsigned n);
unsigned modem_tick(modem_t *m, uint32_t now_ms);
int  modem_active(const modem_t *m);
int  modem_online(const modem_t *m);
int  modem_exit_to_auto(const modem_t *m);  /* valid after modem_active becomes 0 */
void modem_hangup(modem_t *m, int announce);       /* announce: send NO CARRIER if it was online */
void modem_break(modem_t *m);
void modem_leave(modem_t *m);              /* silent hang-up when avbmode leaves the mode */
/* fds to poll (does not include the UART). *want_out is 1 if the UART should be watched for POLLOUT. */
unsigned modem_fds(const modem_t *m, int *fds, unsigned max, int *want_out);

#endif
