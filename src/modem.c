/* modem.c - Hayes-compatible telnet Wi-Fi modem (REV-17 / REV-17b). GPL-2.0-or-later.
 * Original implementation of the published Hayes AT command set and RFC 854.
 * No code is taken from Zimodem, RetroWiFiModem, WiModem232 or tcpser. */
#include "modem.h"
#include "modem_rates.h"
#include <stdarg.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define IAC  255
#define DONT 254
#define DO   253
#define WONT 252
#define WILL 251
#define SB   250
#define SE   240
#define T_ECHO 1
#define T_SGA  3
#define T_TTYPE 24
#define T_NAWS 31
#define T_BIN  0
#define T_SEND 1
#define T_IS   0

static void say(modem_t *m, const char *fmt, ...)
{
    if (!m->ops.log) return;
    char b[240]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    m->ops.log(m->ctx, b);
}
static void factory(modem_t *m)
{
    m->echo = 1; m->verbose = 1; m->quiet = 0; m->net = 2; m->listen_port = 0; m->flow = 0;
    m->s0 = 0; m->s2 = 43; m->s7 = 30; m->s12 = 50;
    memset(m->book, 0, sizeof m->book);
}
static int mkdir_p(const char *d)
{
    if (!d || !*d) return -1;
    if (!mkdir(d, 0755) || errno == EEXIST) return 0;
    return -1;
}
static char *cfg_path(modem_t *m, char *o, unsigned n)
{
    snprintf(o, n, "%s/config", m->dir[0] ? m->dir : "/sbdata/modem");
    return o;
}
static void load_cfg(modem_t *m)
{
    factory(m);
    char path[600], line[MODEM_HOST + 16];
    FILE *f = fopen(cfg_path(m, path, sizeof path), "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == 0) continue;
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        if (!strncmp(line, "E=", 2)) m->echo = atoi(line + 2) != 0;
        else if (!strncmp(line, "V=", 2)) m->verbose = atoi(line + 2) != 0;
        else if (!strncmp(line, "Q=", 2)) m->quiet = atoi(line + 2) != 0;
        else if (!strncmp(line, "NET=", 4)) { int v = atoi(line + 4); if (v >= 0 && v <= 2) m->net = v; }
        else if (!strncmp(line, "LISTEN=", 7)) { int v = atoi(line + 7); if (v >= 0 && v <= 65535) m->listen_port = v; }
        else if (!strncmp(line, "K=", 2)) m->flow = atoi(line + 2) == 4 ? 4 : 0;
        else if (!strncmp(line, "S0=", 3)) m->s0 = atoi(line + 3);
        else if (!strncmp(line, "S2=", 3)) m->s2 = atoi(line + 3) & 255;
        else if (!strncmp(line, "S7=", 3)) { int v = atoi(line + 3); m->s7 = v < 1 ? 1 : v > 255 ? 255 : v; }
        else if (!strncmp(line, "S12=", 4)) m->s12 = atoi(line + 4);
        else if (line[0] == 'Z' && line[1] >= '0' && line[1] <= '9' && line[2] == '=') {
            int i = line[1] - '0'; { size_t n = strlen(line + 3); if (n >= MODEM_HOST) n = MODEM_HOST - 1; memcpy(m->book[i], line + 3, n); m->book[i][n] = 0; }
        }
    }
    fclose(f);
}
static int save_cfg(modem_t *m)
{
    if (mkdir_p(m->dir[0] ? m->dir : "/sbdata/modem")) return -1;
    char path[600], tmp[620];
    cfg_path(m, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "# AV_Banger Wi-Fi modem (AT&W)\nE=%d\nV=%d\nQ=%d\nNET=%d\nLISTEN=%d\nK=%d\nS0=%d\nS2=%d\nS7=%d\nS12=%d\n",
            m->echo, m->verbose, m->quiet, m->net, m->listen_port, m->flow, m->s0, m->s2, m->s7, m->s12);
    for (int i = 0; i < MODEM_BOOK; i++) if (m->book[i][0]) fprintf(f, "Z%d=%s\n", i, m->book[i]);
    if (fclose(f) || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

static void out_raw(modem_t *m, const uint8_t *b, unsigned n)
{
    if (!n) return;
    /* append to the serial-out ring; drop the oldest if full (never block) */
    for (unsigned i = 0; i < n; i++) {
        if (m->ntx == MODEM_BUF) { m->itx = (m->itx + 1) % MODEM_BUF; m->ntx--; }
        m->tx[(m->itx + m->ntx) % MODEM_BUF] = b[i];
        m->ntx++;
    }
}
static void flush_serial(modem_t *m)
{
    if (!m->ntx || !m->ops.serial) return;
    uint8_t chunk[512]; unsigned n = 0;
    while (n < sizeof chunk && n < m->ntx) { chunk[n] = m->tx[(m->itx + n) % MODEM_BUF]; n++; }
    m->ops.serial(m->ctx, chunk, n);
    m->itx = (m->itx + n) % MODEM_BUF; m->ntx -= n;
}
static void out_str(modem_t *m, const char *s) { out_raw(m, (const uint8_t *)s, (unsigned)strlen(s)); }

static int connect_num(int baud)
{
    return modem_connect_code(baud);
}
static void result(modem_t *m, int code, const char *word)
{
    if (m->quiet) return;
    if (!m->verbose) {
        char b[16]; snprintf(b, sizeof b, "%d\r", code);
        out_str(m, b);
        return;
    }
    out_str(m, "\r\n");
    out_str(m, word);
    out_str(m, "\r\n");
}
static void res_ok(modem_t *m) { result(m, 0, "OK"); }
static void res_err(modem_t *m) { result(m, 4, "ERROR"); }
static void res_connect(modem_t *m)
{
    if (m->quiet) return;
    if (!m->verbose) { char b[16]; snprintf(b, sizeof b, "%d\r", connect_num(m->baud)); out_str(m, b); return; }
    char b[40]; snprintf(b, sizeof b, "\r\nCONNECT %d\r\n", m->baud > 0 ? m->baud : 9600);
    out_str(m, b);
}

static void close_sock(int *fd) { if (*fd >= 0) { close(*fd); *fd = -1; } }
static int set_nb(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    return fl < 0 ? -1 : fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void iac_send(modem_t *m, int cmd, int opt)
{
    uint8_t b[3] = { IAC, (uint8_t)cmd, (uint8_t)opt };
    if (m->sock < 0) return;
    if (send(m->sock, b, 3, MSG_NOSIGNAL) < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {}
}
static void iac_open(modem_t *m)
{
    m->iac = m->iac_cmd = m->iac_sb = m->ttype_sent = m->naws_sent = 0; m->nsb = 0;
    if (!m->telnet || m->sock < 0) return;
    iac_send(m, WILL, T_BIN); iac_send(m, DO, T_BIN);
    iac_send(m, WILL, T_SGA); iac_send(m, DO, T_SGA);
    iac_send(m, DO, T_ECHO);  iac_send(m, WONT, T_ECHO);
    iac_send(m, WILL, T_NAWS); iac_send(m, WILL, T_TTYPE);
}
static void iac_naws(modem_t *m)
{
    uint8_t b[] = { IAC, SB, T_NAWS, 0, 80, 0, 24, IAC, SE };
    if (m->sock >= 0) send(m->sock, b, sizeof b, MSG_NOSIGNAL);
    m->naws_sent = 1;
}
static void iac_ttype(modem_t *m)
{
    uint8_t b[] = { IAC, SB, T_TTYPE, T_IS, 'A', 'N', 'S', 'I', IAC, SE };
    if (m->sock >= 0) send(m->sock, b, sizeof b, MSG_NOSIGNAL);
    m->ttype_sent = 1;
}
static int iac_byte(modem_t *m, uint8_t c, uint8_t *out)
{
    /* returns 1 and *out if a payload byte should go to the CoCo */
    if (m->iac == 0) {
        if (c != IAC) { *out = c; return 1; }
        m->iac = 1; return 0;
    }
    if (m->iac == 1) {
        if (c == IAC) { m->iac = 0; *out = IAC; return 1; }          /* escaped 255 */
        if (c == SB) { m->iac = 3; m->nsb = 0; return 0; }
        if (c == WILL || c == WONT || c == DO || c == DONT) { m->iac_cmd = c; m->iac = 2; return 0; }
        m->iac = 0; return 0;                                         /* other IAC cmds ignored */
    }
    if (m->iac == 2) {                                                /* WILL/WONT/DO/DONT opt */
        int cmd = m->iac_cmd, opt = c; m->iac = 0;
        if (cmd == WILL) {
            if (opt == T_BIN || opt == T_SGA || opt == T_ECHO) iac_send(m, DO, opt);
            else iac_send(m, DONT, opt);
        } else if (cmd == DO) {
            if (opt == T_BIN || opt == T_SGA) iac_send(m, WILL, opt);
            else if (opt == T_NAWS) { iac_send(m, WILL, T_NAWS); iac_naws(m); }
            else if (opt == T_TTYPE) iac_send(m, WILL, T_TTYPE);
            else if (opt == T_ECHO) iac_send(m, WONT, T_ECHO);
            else iac_send(m, WONT, opt);
        } else if (cmd == DONT) {
            if (opt == T_BIN || opt == T_SGA) iac_send(m, WONT, opt);
        } else if (cmd == WONT) {
            if (opt == T_ECHO) iac_send(m, DONT, T_ECHO);
        }
        return 0;
    }
    /* subnegotiation */
    if (c == IAC) { m->iac = 4; return 0; }
    if (m->nsb < sizeof m->sb) m->sb[m->nsb++] = c;
    return 0;
}
static int iac_se(modem_t *m, uint8_t c)
{
    if (c == SE && m->nsb >= 1) {
        if (m->sb[0] == T_TTYPE && m->nsb >= 2 && m->sb[1] == T_SEND) iac_ttype(m);
        else if (m->sb[0] == T_NAWS) iac_naws(m);
    }
    m->iac = 0; m->nsb = 0;
    return 0;
}

static int use_telnet(modem_t *m, int port)
{
    if (m->net == 0) return 0;
    if (m->net == 1) return 1;
    return port == 23;
}

static void carrier_on(modem_t *m, int fd, int telnet)
{
    m->sock = fd; set_nb(fd);
    m->online = 1; m->cmd = 0; m->telnet = telnet;
    m->plus = m->plus_ok = 0; m->nsx = m->isx = 0; m->xoff = 0;
    iac_open(m);
    res_connect(m);
    say(m, "modem: CONNECT %d %s", m->baud, telnet ? "telnet" : "raw");
}
static void hang_inner(modem_t *m, int announce)
{
    int was = m->online;
    m->dial_abort = 1;
    close_sock(&m->sock);
    if (m->pending_fd >= 0) close_sock(&m->pending_fd);
    m->online = 0; m->cmd = 1; m->plus = m->plus_ok = 0;
    m->rings = 0; m->ring_t = 0; m->nsx = m->isx = 0; m->xoff = 0;
    m->iac = 0;
    if (was && announce) result(m, 3, "NO CARRIER");
    if (was) say(m, "modem: NO CARRIER");
    flush_serial(m);
}
void modem_hangup(modem_t *m, int announce) { hang_inner(m, announce); m->on = 0; }

static int parse_host(const char *s, char *host, int *port)
{
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '"' || *s == '\'') {
        char q = *s++; const char *e = strchr(s, q); if (!e || e == s) return 0;
        unsigned n = (unsigned)(e - s); if (n >= MODEM_HOST) return 0;
        memcpy(host, s, n); host[n] = 0; s = e + 1;
        *port = 23;
        if (*s == ':') { int p = atoi(s + 1); if (p < 1 || p > 65535) return 0; *port = p; }
        return host[0] != 0;
    }
    if (*s == '[') {                                          /* [IPv6]:port */
        const char *e = strchr(s, ']'); if (!e) return 0;
        unsigned n = (unsigned)(e - (s + 1)); if (n < 2 || n >= MODEM_HOST) return 0;
        memcpy(host, s + 1, n); host[n] = 0;
        *port = 23;
        if (e[1] == ':') { int p = atoi(e + 2); if (p < 1 || p > 65535) return 0; *port = p; }
        return 1;
    }
    /* host[:port] — the last colon starts a numeric port; an IPv6 literal must use [ ]. */
    const char *colon = strrchr(s, ':');
    if (colon && colon != s && strchr(colon + 1, ':') == NULL) {
        int digits = 0, p = 0;
        for (const char *q = colon + 1; *q; q++) {
            if (*q < '0' || *q > '9') { digits = 0; break; }
            p = p * 10 + (*q - '0'); digits++;
            if (p > 65535) return 0;
        }
        if (digits) {
            unsigned n = (unsigned)(colon - s); if (!n || n >= MODEM_HOST) return 0;
            memcpy(host, s, n); host[n] = 0; *port = p ? p : 23;
            return host[0] != 0;
        }
    }
    if (!*s || strlen(s) >= MODEM_HOST) return 0;
    snprintf(host, MODEM_HOST, "%s", s); *port = 23;
    return host[0] != 0;
}

struct dial_arg { modem_t *m; char host[MODEM_HOST]; int port, telnet, wait_s; };
static void *dial_th(void *ap)
{
    struct dial_arg *a = ap; modem_t *m = a->m;
    struct addrinfo hints, *res = 0, *p;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC;
    char ps[8]; snprintf(ps, sizeof ps, "%d", a->port);
    int g = getaddrinfo(a->host, ps, &hints, &res);
    int got = -1;
    if (!g && res && !m->dial_abort) {
        for (p = res; p && got < 0 && !m->dial_abort; p = p->ai_next) {
            int s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (s < 0) continue;
            struct timeval tv; tv.tv_sec = a->wait_s > 0 ? a->wait_s : 30; tv.tv_usec = 0;
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            if (connect(s, p->ai_addr, p->ai_addrlen) == 0) got = s;
            else close(s);
        }
    }
    if (res) freeaddrinfo(res);
    if (m->dial_abort) { if (got >= 0) close(got); m->dial_rc = 2; m->dial_sock = -1; }
    else if (got >= 0) { m->dial_sock = got; m->dial_rc = 0; m->dial_telnet = a->telnet; }
    else { m->dial_rc = 1; m->dial_sock = -1; }
    m->dial_done = 1;
    free(a);
    return NULL;
}
static int start_dial(modem_t *m, const char *host, int port)
{
    if (m->online) { res_err(m); return -1; }
    m->dial_abort = 0; m->dial_done = 0; m->dial_rc = 0; m->dial_sock = -1;
    struct dial_arg *a = calloc(1, sizeof *a);
    if (!a) { res_err(m); return -1; }
    a->m = m; snprintf(a->host, sizeof a->host, "%s", host); a->port = port;
    a->telnet = use_telnet(m, port); a->wait_s = m->s7 > 0 ? m->s7 : 30;
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, dial_th, a)) { pthread_attr_destroy(&at); free(a); res_err(m); return -1; }
    pthread_attr_destroy(&at);
    m->dial_join = 1;
    say(m, "modem: dial %s:%d", host, port);
    return 0;
}
static void finish_dial(modem_t *m)
{
    if (!m->dial_done) return;
    m->dial_done = 0; m->dial_join = 0;
    if (m->dial_abort) { if (m->dial_sock >= 0) close(m->dial_sock); m->dial_sock = -1; return; }
    if (m->dial_rc == 0 && m->dial_sock >= 0) carrier_on(m, m->dial_sock, m->dial_telnet);
    else { m->dial_sock = -1; result(m, 8, "NO ANSWER"); say(m, "modem: NO ANSWER"); }
}

/* ---- listen ---- */
static int bind_port(int family, int port)
{
    int fd = socket(family, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int on = 1; setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#ifdef IPV6_V6ONLY
    if (family == AF_INET6) { int z = 0; setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &z, sizeof z); }
#endif
    if (family == AF_INET6) {
        struct sockaddr_in6 a; memset(&a, 0, sizeof a);
        a.sin6_family = AF_INET6; a.sin6_port = htons((uint16_t)port);
        if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 1)) { close(fd); return -1; }
    } else {
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = htons((uint16_t)port);
        if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 1)) { close(fd); return -1; }
    }
    set_nb(fd); return fd;
}
static void listen_stop(modem_t *m)
{
    close_sock(&m->listen_fd); close_sock(&m->listen6);
}
static int listen_start(modem_t *m, int port)
{
    listen_stop(m);
    if (port <= 0) { m->listen_port = 0; return 0; }
    int a = bind_port(AF_INET, port);
#ifdef AF_INET6
    int b = bind_port(AF_INET6, port);
    /* if IPv6 dual-stack already covers IPv4, the IPv4 bind may fail; that is fine */
    if (a < 0 && b < 0) return -1;
    m->listen_fd = a; m->listen6 = b;
#else
    if (a < 0) return -1;
    m->listen_fd = a; m->listen6 = -1;
#endif
    m->listen_port = port;
    say(m, "modem: listening on %d", port);
    return 0;
}
static void listen_accept(modem_t *m, int lfd)
{
    if (lfd < 0) return;
    int c = accept(lfd, NULL, NULL);
    if (c < 0) return;
    if (m->online || m->pending_fd >= 0) { close(c); return; }        /* one call at a time */
    set_nb(c); m->pending_fd = c; m->rings = 0; m->ring_t = m->now ? m->now : 1;
    result(m, 2, "RING"); m->rings = 1;
    if (m->s0 > 0 && m->rings >= m->s0) {
        int fd = m->pending_fd; m->pending_fd = -1;
        carrier_on(m, fd, use_telnet(m, m->listen_port));
    }
}

/* ---- AT command line ---- */
static int is_sp(char c) { return c == ' ' || c == '\t'; }
static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

static int cmd_sreg(modem_t *m, const char *s, unsigned *i)
{
    unsigned j = *i; int n = 0;
    if (s[j] < '0' || s[j] > '9') return -1;
    while (s[j] >= '0' && s[j] <= '9' && n < 1000) n = n * 10 + (s[j++] - '0');
    if (n != 0 && n != 2 && n != 7 && n != 12) return -1;
    int *r = n == 0 ? &m->s0 : n == 2 ? &m->s2 : n == 7 ? &m->s7 : &m->s12;
    if (s[j] == '?') {
        char b[32];
        if (m->verbose && !m->quiet) { snprintf(b, sizeof b, "\r\n%d\r\n", *r); out_str(m, b); }
        else if (!m->quiet) { snprintf(b, sizeof b, "%d\r", *r); out_str(m, b); }
        *i = j + 1; return 1;                                     /* already printed, skip OK? still OK */
    }
    if (s[j] == '=') {
        j++; int v = 0, any = 0;
        while (s[j] >= '0' && s[j] <= '9') { v = v * 10 + (s[j++] - '0'); any = 1; if (v > 255) return -1; }
        if (!any) return -1;
        if (n == 7 && v < 1) v = 1;
        *r = v; *i = j; return 0;
    }
    return -1;
}
static int cmd_book(modem_t *m, const char *s, unsigned *i)
{
    unsigned j = *i;
    if (s[j] < '0' || s[j] > '9') return -1;
    int n = s[j++] - '0';
    if (s[j] == '?') {
        char b[MODEM_HOST + 8];
        const char *v = m->book[n][0] ? m->book[n] : "";
        if (!m->quiet) {
            if (m->verbose) { snprintf(b, sizeof b, "\r\n%d:%s\r\n", n, v); out_str(m, b); }
            else { snprintf(b, sizeof b, "%s\r", v); out_str(m, b); }
        }
        *i = j + 1; return 0;
    }
    if (s[j] != '=') return -1;
    j++;
    char host[MODEM_HOST]; unsigned k = 0;
    while (s[j] && k + 1 < sizeof host) host[k++] = s[j++];
    host[k] = 0;
    if (k && (host[k - 1] == ' ' || host[k - 1] == '\t')) host[--k] = 0;
    snprintf(m->book[n], MODEM_HOST, "%s", host);
    *i = j; return 0;
}
static void cmd_ati(modem_t *m, int n)
{
    char b[200];
    if (m->quiet) return;
    if (!m->verbose) { out_str(m, "0\r"); return; }
    if (n <= 0) snprintf(b, sizeof b, "\r\nAV_Banger Wi-Fi modem\r\n");
    else if (n == 1) snprintf(b, sizeof b, "\r\nREV-17b 1.4\r\n");
    else snprintf(b, sizeof b, "\r\n%d baud  NET=%d  LISTEN=%d  E=%d V=%d\r\n",
                 m->baud, m->net, m->listen_port, m->echo, m->verbose);
    out_str(m, b);
}
static void cmd_atv(modem_t *m)
{
    if (m->quiet) return;
    char b[400];
    if (!m->verbose) { out_str(m, "0\r"); return; }
    int n = snprintf(b, sizeof b, "\r\nE%d V%d Q%d NET=%d LISTEN=%d &K%d S0=%d S2=%d S7=%d S12=%d\r\n",
                     m->echo, m->verbose, m->quiet, m->net, m->listen_port, m->flow,
                     m->s0, m->s2, m->s7, m->s12);
    (void)n;
    out_str(m, b);
    for (int i = 0; i < MODEM_BOOK; i++) if (m->book[i][0]) {
        snprintf(b, sizeof b, "&Z%d=%s\r\n", i, m->book[i]); out_str(m, b);
    }
}

static int dial_spec(modem_t *m, const char *spec)
{
    char host[MODEM_HOST]; int port = 23;
    const char *s = spec;
    while (is_sp(*s)) s++;
    if ((*s == '=' || *s == ':') && s[1] >= '0' && s[1] <= '9' && s[2] == 0) {
        int n = s[1] - '0';
        if (!m->book[n][0]) return -1;
        s = m->book[n];
    } else if (s[0] >= '0' && s[0] <= '9' && s[1] == 0 && m->book[s[0] - '0'][0] && !strchr(s, '.')) {
        /* a lone digit with a phonebook entry: speed-dial (ATDT 0) */
        s = m->book[s[0] - '0'];
    }
    if (!parse_host(s, host, &port)) return -1;
    return start_dial(m, host, port);
}

/* parse and run one AT line (without the leading AT). 0 = OK issued, 1 = already responded, -1 = ERROR */
static int run_atds(modem_t *m, int n);
static int run_at(modem_t *m, const char *body)
{
    unsigned i = 0, n = (unsigned)strlen(body);
    int answered = 0, did = 0;
    while (i < n) {
        if (is_sp(body[i])) { i++; continue; }
        char c = up(body[i]);
        if (c == 'E') {
            i++; int v = 1; if (body[i] == '0' || body[i] == '1') v = body[i++] - '0'; m->echo = v; did = 1; continue;
        }
        if (c == 'V') {
            i++; int v = 1; if (body[i] == '0' || body[i] == '1') v = body[i++] - '0'; m->verbose = v; did = 1; continue;
        }
        if (c == 'Q') {
            i++; int v = 1; if (body[i] == '0' || body[i] == '1') v = body[i++] - '0'; m->quiet = v; did = 1; continue;
        }
        if (c == 'H') {
            i++; if (body[i] == '0' || body[i] == '1') i++;
            int was = m->online;
            hang_inner(m, 1);
            if (!was) res_ok(m);
            return 1;
        }
        if (c == 'Z') { i++; load_cfg(m); hang_inner(m, 1); if (!m->quiet) res_ok(m); return 1; }
        if (c == 'O') { i++; if (!m->online) return -1; m->cmd = 0; m->plus = 0; return 1; }
        if (c == 'A' && up(body[i]) == 'A' && (i + 1 >= n || (up(body[i + 1]) != 'T'))) {
            /* ATA: answer. A lone A is ATA. */
            i++;
            if (m->pending_fd < 0) return -1;
            { int fd = m->pending_fd; m->pending_fd = -1; m->rings = 0;
              carrier_on(m, fd, use_telnet(m, m->listen_port)); }
            return 1;
        }
        if (c == 'I') {
            i++; int v = 0; if (body[i] >= '0' && body[i] <= '9') v = body[i++] - '0';
            cmd_ati(m, v); answered = 1; did = 1; continue;
        }
        if (c == 'D') {
            i++;
            if (up(body[i]) == 'T' || up(body[i]) == 'P') i++;
            if (up(body[i]) == 'S') {
                i++; if (body[i] == '=' || body[i] == ':') i++;
                if (body[i] < '0' || body[i] > '9') return -1;
                int nslot = body[i++] - '0';
                return run_atds(m, nslot);
            }
            char spec[MODEM_HOST]; unsigned k = 0;
            while (i < n && k + 1 < sizeof spec) spec[k++] = body[i++];
            spec[k] = 0;
            return dial_spec(m, spec) < 0 ? -1 : 1;
        }
        if (c == 'S') { i++; int r = cmd_sreg(m, body, &i); if (r < 0) return -1; did = 1; if (r == 1) answered = 1; continue; }
        if (c == '&') {
            i++; char d = up(body[i]); if (!d) return -1; i++;
            if (d == 'F') { factory(m); hang_inner(m, 1); did = 1; continue; }
            if (d == 'W') { if (save_cfg(m)) return -1; did = 1; continue; }
            if (d == 'V') { cmd_atv(m); answered = 1; did = 1; continue; }
            if (d == 'K') {
                int v = 0; if (body[i] >= '0' && body[i] <= '9') v = body[i++] - '0';
                if (v != 0 && v != 4) return -1;
                m->flow = v; did = 1; continue;
            }
            if (d == 'Z') { if (cmd_book(m, body, &i) < 0) return -1; did = 1; continue; }
            return -1;
        }
        if (c == '+') {
            i++;
            if (!strncmp(body + i, "EXIT", 4) || !strncmp(body + i, "exit", 4)) {
                /* AT+EXIT: hang up if online, leave modem. ATZ does not do this. */
                i += 4;
                int was = m->online;
                hang_inner(m, 1);
                m->exit_req = 1;
                m->exit_auto = 0;
                if (!was) res_ok(m);
                return 1;
            }
            if (!strncmp(body + i, "NET=", 4) || !strncmp(body + i, "net=", 4)) {
                i += 4; int v = -1; if (body[i] >= '0' && body[i] <= '2') v = body[i++] - '0';
                if (v < 0) return -1;
                m->net = v; did = 1; continue;
            }
            if (!strncmp(body + i, "NET?", 4) || !strncmp(body + i, "net?", 4)) {
                i += 4; char b[24];
                if (!m->quiet) {
                    if (m->verbose) { snprintf(b, sizeof b, "\r\n%d\r\n", m->net); out_str(m, b); }
                    else { snprintf(b, sizeof b, "%d\r", m->net); out_str(m, b); }
                }
                answered = 1; did = 1; continue;
            }
            if (!strncmp(body + i, "LISTEN=", 7) || !strncmp(body + i, "listen=", 7)) {
                i += 7; int v = 0, any = 0;
                while (body[i] >= '0' && body[i] <= '9') { v = v * 10 + (body[i++] - '0'); any = 1; if (v > 65535) return -1; }
                if (!any) return -1;
                if (listen_start(m, v) < 0) return -1;
                did = 1; continue;
            }
            if (!strncmp(body + i, "LISTEN?", 7) || !strncmp(body + i, "listen?", 7)) {
                i += 7; char b[24];
                if (!m->quiet) {
                    if (m->verbose) { snprintf(b, sizeof b, "\r\n%d\r\n", m->listen_port); out_str(m, b); }
                    else { snprintf(b, sizeof b, "%d\r", m->listen_port); out_str(m, b); }
                }
                answered = 1; did = 1; continue;
            }
            return -1;
        }
        return -1;
    }
    if (!did && n == 0) { res_ok(m); return 1; }
    if (answered || did) { res_ok(m); return 1; }
    res_ok(m); return 1;
}

static int run_atds(modem_t *m, int n)
{
    if (n < 0 || n > 9 || !m->book[n][0]) return -1;
    return dial_spec(m, m->book[n]) < 0 ? -1 : 1;
}

static void do_line(modem_t *m)
{
    m->line[m->nline] = 0;
    char *s = (char *)m->line;
    while (is_sp(*s)) s++;
    /* A/A repeat is not implemented (keep it simple). A leading AT is required, except a bare A (ATA). */
    if (up(s[0]) == 'A' && up(s[1]) == 'T') {
        int r = run_at(m, s + 2);
        if (r < 0) res_err(m);
        else if (r == 0) res_ok(m);
    } else if (up(s[0]) == 'A' && s[1] == 0) {
        if (run_at(m, "A") < 0) res_err(m);
    } else if (up(s[0]) == 'R' && up(s[1]) == 'E' && up(s[2]) == 'S' && up(s[3]) == 'E' && up(s[4]) == 'T' && (s[5] == 0 || is_sp(s[5]))) {
        /* RESET leaves modem and returns the link to AUTO 38400 (same as a BREAK, minus the hello detect) */
        hang_inner(m, 1);
        m->exit_req = 1;
        m->exit_auto = 1;
    } else if (m->nline) res_err(m);
    m->nline = 0;
    if (m->exit_req) { flush_serial(m); m->on = 0; }
}

static int guard_ms(const modem_t *m)
{
    int g = m->s12 * 20;                                      /* S12 is in 50ths of a second; 50 = 1000 ms */
    if (g < 200) g = 200;
    if (g > 5000) g = 5000;
    return g;
}

static void data_from_serial(modem_t *m, uint8_t c)
{
    int g = guard_ms(m);
    if (!m->cmd && m->s2 && c == (uint8_t)m->s2) {
        /* +++ escape: a quiet S12, three escape chars, then quiet S12 */
        if (m->plus == 0) {
            if ((int)(m->now - m->last_rx) >= g || m->last_rx == 0) { m->plus = 1; m->plus_t = m->now; return; }
        } else if (m->plus > 0 && m->plus < 3 && (int)(m->now - m->plus_t) < g) {
            m->plus++; m->plus_t = m->now;
            if (m->plus == 3) m->plus_ok = 1;                 /* wait for trailing quiet */
            return;
        } else { m->plus = 0; m->plus_ok = 0; }
    } else if (m->plus) {
        /* a non-escape char abandons a partial sequence; fall through and send this byte */
        m->plus = 0; m->plus_ok = 0;
    }
    if (m->flow == 4 && c == 0x13) { m->xoff = 1; return; }   /* XOFF */
    if (m->flow == 4 && c == 0x11) { m->xoff = 0; return; }
    if (m->sock < 0) return;
    if (m->nsx == MODEM_BUF) { m->isx = (m->isx + 1) % MODEM_BUF; m->nsx--; }
    uint8_t o = c;
    if (m->telnet && c == IAC) {
        /* escape IAC in the payload */
        if (m->nsx < MODEM_BUF) { m->sx[(m->isx + m->nsx) % MODEM_BUF] = IAC; m->nsx++; }
        if (m->nsx == MODEM_BUF) { m->isx = (m->isx + 1) % MODEM_BUF; m->nsx--; }
    }
    m->sx[(m->isx + m->nsx) % MODEM_BUF] = o; m->nsx++;
}

static void cmd_from_serial(modem_t *m, uint8_t c)
{
    if (c == '\r') {
        if (m->echo) out_str(m, "\r\n");
        do_line(m);
        return;
    }
    if (c == '\n') return;
    if (c == 8 || c == 127) {
        if (m->nline) { m->nline--; if (m->echo) out_str(m, "\b \b"); }
        return;
    }
    if (c < 32 || c == 127) return;
    if (m->nline + 1 < MODEM_LINE) {
        m->line[m->nline++] = (uint8_t)c;
        if (m->echo) { uint8_t b = c; out_raw(m, &b, 1); }
    }
}

void modem_rx(modem_t *m, const uint8_t *b, unsigned n)
{
    if (!m->on) return;
    for (unsigned i = 0; i < n; i++) {
        uint8_t c = b[i];
        if (m->online && !m->cmd) data_from_serial(m, c);
        else cmd_from_serial(m, c);
        m->last_rx = m->now;
    }
}

static void pump_tcp(modem_t *m)
{
    if (m->sock < 0) return;
    /* serial -> tcp */
    while (m->nsx) {
        uint8_t chunk[512]; unsigned n = 0;
        while (n < sizeof chunk && n < m->nsx) { chunk[n] = m->sx[(m->isx + n) % MODEM_BUF]; n++; }
        ssize_t w = send(m->sock, chunk, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break;
            hang_inner(m, 1); return;
        }
        if (w == 0) { hang_inner(m, 1); return; }
        m->isx = (m->isx + (unsigned)w) % MODEM_BUF; m->nsx -= (unsigned)w;
        if ((unsigned)w < n) break;
    }
    /* tcp -> serial (skip while command mode, except we still drain? Hayes holds data; we pause reads if cmd) */
    if (m->cmd || m->xoff) return;
    if (m->ntx > MODEM_BUF - 512) return;                     /* back-pressure: don't read until the CoCo catches up */
    uint8_t b[512];
    ssize_t r = recv(m->sock, b, sizeof b, 0);
    if (r < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
        hang_inner(m, 1); return;
    }
    if (r == 0) { hang_inner(m, 1); return; }
    if (!m->telnet) { out_raw(m, b, (unsigned)r); return; }
    for (ssize_t i = 0; i < r; i++) {
        if (m->iac == 4) { iac_se(m, b[i]); continue; }
        uint8_t o;
        if (m->iac == 3 || m->iac == 4) {
            if (b[i] == IAC && m->iac == 3) { m->iac = 4; continue; }
            if (m->iac == 3) { if (m->nsb < sizeof m->sb) m->sb[m->nsb++] = b[i]; continue; }
        }
        if (iac_byte(m, b[i], &o)) out_raw(m, &o, 1);
    }
}

unsigned modem_tick(modem_t *m, uint32_t now_ms)
{
    m->now = now_ms;
    if (!m->on) return 50;
    finish_dial(m);
    if (m->plus_ok && m->plus == 3 && (int)(m->now - m->plus_t) >= guard_ms(m)) {
        m->cmd = 1; m->plus = m->plus_ok = 0;
        res_ok(m);
        say(m, "modem: command mode (escape)");
    }
    if (m->pending_fd >= 0 && !m->online) {
        if (m->s0 > 0 && m->rings >= m->s0) {
            int fd = m->pending_fd; m->pending_fd = -1; m->rings = 0;
            carrier_on(m, fd, use_telnet(m, m->listen_port));
        } else if (m->ring_t && (int)(m->now - m->ring_t) >= 3000) {
            m->ring_t = m->now; m->rings++;
            result(m, 2, "RING");
            if (m->s0 > 0 && m->rings >= m->s0) {
                int fd = m->pending_fd; m->pending_fd = -1; m->rings = 0;
                carrier_on(m, fd, use_telnet(m, m->listen_port));
            }
        }
    }
    listen_accept(m, m->listen_fd);
    listen_accept(m, m->listen6);
    pump_tcp(m);
    flush_serial(m);
    if (m->exit_req) m->on = 0;
    return 10;
}

void modem_enter(modem_t *m, const char *line)
{
    const char *s = line ? line : "";
    while (is_sp(*s)) s++;
    int at = (up(s[0]) == 'A' && up(s[1]) == 'T');
    int rate = at ? 0 : modem_line_rate(s);
    if (rate == -2) rate = 0;                                 /* empty / bare enter: keep speed */
    if (rate < 0) {
        /* invalid MODEM n: ERROR at the current speed, do not enter (or stay off) */
        res_err(m);
        flush_serial(m);
        return;
    }
    if (!m->on) {
        m->on = 1; m->cmd = 1; m->online = 0; m->exit_req = 0; m->exit_auto = 0; m->nline = 0; m->nsx = m->isx = m->ntx = m->itx = 0;
        m->plus = m->plus_ok = 0; m->xoff = 0; m->pending_fd = -1; m->rings = 0;
        if (m->listen_port && m->listen_fd < 0 && m->listen6 < 0) listen_start(m, m->listen_port);
        say(m, "modem: command mode at %d", rate > 0 ? rate : m->baud);
    }
    if (at) {
        /* echo is not applied to the BASIC-delivered line (already sent by the CoCo) */
        int save = m->echo; m->echo = 0;
        unsigned n = (unsigned)strlen(s);
        if (n >= MODEM_LINE) n = MODEM_LINE - 1;
        memcpy(m->line, s, n); m->nline = n;
        do_line(m);
        m->echo = save;
    } else {
        res_ok(m);
        flush_serial(m);
        if (rate > 0) m->baud = rate;
        return;
    }
    flush_serial(m);
}
void modem_break(modem_t *m)
{
    hang_inner(m, 1);
    listen_stop(m);
    m->on = 0; m->nline = 0; m->ntx = m->itx = 0;
}
void modem_leave(modem_t *m)
{
    hang_inner(m, 0);
    listen_stop(m);
    m->on = 0; m->nline = 0;
}
void modem_init(modem_t *m, const modem_ops_t *ops, void *ctx)
{
    memset(m, 0, sizeof *m);
    if (ops) m->ops = *ops;
    m->ctx = ctx; m->sock = m->listen_fd = m->listen6 = m->pending_fd = m->dial_sock = -1;
    m->baud = 9600;
    factory(m);
}
void modem_set_dir(modem_t *m, const char *dir)
{
    if (!dir) { dir = getenv("AVB_MODEM_DIR"); if (!dir || !*dir) dir = "/sbdata/modem"; }
    snprintf(m->dir, sizeof m->dir, "%s", dir);
    load_cfg(m);
}
void modem_set_baud(modem_t *m, int baud) { if (baud > 0) m->baud = baud; }
int  modem_active(const modem_t *m) { return m->on; }
int  modem_online(const modem_t *m) { return m->online; }
int  modem_exit_to_auto(const modem_t *m) { return m->exit_auto; }
unsigned modem_fds(const modem_t *m, int *fds, unsigned max, int *want_out)
{
    unsigned n = 0;
    if (want_out) *want_out = m->ntx > 0;
    if (!m->on || !fds || !max) return 0;
    if (m->sock >= 0 && n < max) fds[n++] = m->sock;
    if (m->listen_fd >= 0 && n < max) fds[n++] = m->listen_fd;
    if (m->listen6 >= 0 && n < max) fds[n++] = m->listen6;
    if (m->pending_fd >= 0 && n < max) fds[n++] = m->pending_fd;
    return n;
}
