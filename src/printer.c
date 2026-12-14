/* printer.c - PRINTER / LP capture session, debug flag, AT+EXIT, PDF close.
 * GPL-2.0-or-later. */
#define _GNU_SOURCE
#include "printer.h"
#include "lpvii.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <stdarg.h>

#define LINE_MAX PRINTER_LINE_MAX

static printer_t *inst;

unsigned printer_sizeof(void) { return (unsigned)sizeof(struct printer); }

static void say(printer_t *p, const char *fmt, ...)
{
    char b[240]; va_list ap;
    if (!p->ops.log) return;
    va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    p->ops.log(p->ctx, b);
}

static int mkdir_p(const char *dir)
{
    char tmp[512]; size_t n, i;
    if (!dir || !dir[0]) return -1;
    n = strlen(dir);
    if (n >= sizeof tmp) return -1;
    memcpy(tmp, dir, n + 1);
    for (i = 1; i < n; i++) {
        if (tmp[i] != '/') continue;
        tmp[i] = 0;
        if (mkdir(tmp, 0755) < 0 && errno != EEXIST) return -1;
        tmp[i] = '/';
    }
    if (mkdir(tmp, 0755) < 0 && errno != EEXIST) return -1;
    return 0;
}

static void debug_path(const printer_t *p, char *out, size_t n)
{
    snprintf(out, n, "%s/debug", p->dir[0] ? p->dir : "/sbdata/print");
}

static int read_debug_file(printer_t *p)
{
    char path[768], buf[32];
    FILE *fp;
    debug_path(p, path, sizeof path);
    fp = fopen(path, "r");
    if (!fp) return -1;
    if (!fgets(buf, sizeof buf, fp)) { fclose(fp); return -1; }
    fclose(fp);
    if (!strncasecmp(buf, "off", 3) || buf[0] == '0') return 0;
    if (!strncasecmp(buf, "on", 2) || buf[0] == '1') return 1;
    return -1;
}

static void write_debug_file(printer_t *p)
{
    char path[768];
    FILE *fp;
    if (mkdir_p(p->dir) < 0) return;
    debug_path(p, path, sizeof path);
    fp = fopen(path, "w");
    if (!fp) { say(p, "printer: cannot write %s", path); return; }
    fputs(p->debug ? "on\n" : "off\n", fp);
    fclose(fp);
}

void printer_init(printer_t *p, const printer_ops_t *ops, void *ctx)
{
    memset(p, 0, sizeof *p);
    if (ops) p->ops = *ops;
    p->ctx = ctx;
    p->debug = 1;
    p->last_status = 1;
    snprintf(p->dir, sizeof p->dir, "/sbdata/print");
    inst = p;
}

void printer_set_dir(printer_t *p, const char *dir)
{
    const char *e;
    if (dir && dir[0]) snprintf(p->dir, sizeof p->dir, "%s", dir);
    else if ((e = getenv("AVB_PRINT_DIR")) && e[0]) snprintf(p->dir, sizeof p->dir, "%s", e);
    else snprintf(p->dir, sizeof p->dir, "/sbdata/print");
    { int v = read_debug_file(p); if (v >= 0) p->debug = v; }
}

void printer_set_debug(printer_t *p, int on)
{
    p->debug = on ? 1 : 0;
    write_debug_file(p);
    say(p, "printer: debug %s (%s/debug)", p->debug ? "on" : "off", p->dir);
}

int printer_debug(const printer_t *p) { return p->debug; }

static int valid_name_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

/* Pull a 1-8 letter/digit name out of a PRINTER / LP line. Returns 1 if a name was found. */
static int parse_job_name(const char *line, char *name, unsigned namemax)
{
    const char *p = line;
    char buf[16]; unsigned n = 0, i;
    if (!p) return 0;
    while (*p == ' ' || *p == '\t') p++;
    /* skip PRINTER or LP */
    if (!strncasecmp(p, "PRINTER", 7)) p += 7;
    else if (!strncasecmp(p, "LP", 2) && !(p[2] >= 'A' && p[2] <= 'Z') && !(p[2] >= 'a' && p[2] <= 'z')) p += 2;
    else return 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\'') {
        p++;
        while (*p && *p != '\'' && n < 8) {
            if (!valid_name_char(*p)) return 0;
            buf[n++] = (char)((*p >= 'a' && *p <= 'z') ? *p - 32 : *p);
            p++;
        }
        if (*p != '\'' || n < 1) return 0;
    } else if (valid_name_char(*p) && strncasecmp(p, "DEBUG", 5) && strncasecmp(p, "JOB", 3)) {
        while (*p && valid_name_char(*p) && n < 8) {
            buf[n++] = (char)((*p >= 'a' && *p <= 'z') ? *p - 32 : *p);
            p++;
        }
    } else return 0;
    if (n >= namemax) n = namemax - 1;
    for (i = 0; i < n; i++) name[i] = buf[i];
    name[n] = 0;
    return n > 0;
}

static void auto_name(char *name, unsigned namemax)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(name, namemax, "%04d%02d%02d-%02d%02d%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
}

static int exists(const char *path)
{
    return access(path, F_OK) == 0;
}

/* Choose <dir>/<base>.pdf / .prn, adding -2, -3, ... if either file already exists. */
static void unique_paths(printer_t *p, const char *base)
{
    char b[64];
    unsigned i;
    snprintf(b, sizeof b, "%s", base);
    for (i = 1; i < 1000; i++) {
        snprintf(p->pdf_path, sizeof p->pdf_path, "%s/%s.pdf", p->dir, b);
        snprintf(p->prn_path, sizeof p->prn_path, "%s/%s.prn", p->dir, b);
        if (!exists(p->pdf_path) && !exists(p->prn_path)) {
            memcpy(p->name, b, PRINTER_NAME_MAX);
            p->name[PRINTER_NAME_MAX] = 0;
            return;
        }
        snprintf(b, sizeof b, "%s-%u", base, i + 1);
    }
    memcpy(p->name, base, PRINTER_NAME_MAX);
    p->name[PRINTER_NAME_MAX] = 0;
}

static void close_job(printer_t *p, int from_break);

void printer_enter(printer_t *p, const char *line)
{
    char want[PRINTER_NAME_MAX + 1];
    int v;
    if (p->on) close_job(p, 0);
    p->exit_req = 0;
    p->nbytes = 0;
    p->nline = 0;
    p->prn = NULL;
    if (mkdir_p(p->dir) < 0) { say(p, "printer: cannot create %s", p->dir); p->exit_req = 1; return; }
    v = read_debug_file(p);
    if (v >= 0) p->debug = v;
    memset(want, 0, sizeof want);
    if (!parse_job_name(line, want, sizeof want)) auto_name(want, sizeof want);
    unique_paths(p, want);
    p->prn = fopen(p->prn_path, "wb");
    if (!p->prn) { say(p, "printer: cannot write %s", p->prn_path); p->exit_req = 1; return; }
    p->on = 1;
    say(p, "printer: capturing %s (debug %s)", p->name, p->debug ? "on" : "off");
}

static int is_exit_line(const uint8_t *b, unsigned n)
{
    unsigned i = 0, j;
    const char *ex = "AT+EXIT";
    while (n && (b[n - 1] == ' ' || b[n - 1] == '\t' || b[n - 1] == '\r' || b[n - 1] == '\n')) n--;
    while (i < n && (b[i] == ' ' || b[i] == '\t')) i++;
    if (n - i != 7) return 0;
    for (j = 0; j < 7; j++) {
        char c = (char)b[i + j];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c != ex[j]) return 0;
    }
    return 1;
}

static void write_prn(printer_t *p, const uint8_t *b, unsigned n)
{
    if (!p->prn || !n) return;
    if (p->nbytes + n > PRINTER_CAP) {
        unsigned room = p->nbytes < PRINTER_CAP ? PRINTER_CAP - p->nbytes : 0;
        if (room) { fwrite(b, 1, room, p->prn); p->nbytes += room; }
        say(p, "printer: job %s hit the 1 MB cap; saving what was printed", p->name);
        close_job(p, 0);
        return;
    }
    if (fwrite(b, 1, n, p->prn) != n) {
        say(p, "printer: write failed on %s", p->prn_path);
        close_job(p, 0);
        return;
    }
    p->nbytes += n;
}

static void close_job(printer_t *p, int from_break)
{
    unsigned pages = 0;
    int rc, kept = 1;
    long pdf_sz = 0;
    if (!p->on) return;
    p->on = 0;
    /* a partial line that is not AT+EXIT still belongs on the page */
    if (p->nline) {
        if (!is_exit_line(p->line, p->nline)) write_prn(p, p->line, p->nline);
        p->nline = 0;
    }
    if (p->prn) { fflush(p->prn); fclose(p->prn); p->prn = NULL; }
    rc = lpvii_render_file(p->prn_path, p->pdf_path, &pages);
    if (rc == 0) {
        FILE *pf = fopen(p->pdf_path, "rb");
        if (pf) { fseek(pf, 0, SEEK_END); pdf_sz = ftell(pf); fclose(pf); }
        if (!p->debug) {
            if (unlink(p->prn_path) == 0) kept = 0;
            else say(p, "printer: could not remove %s", p->prn_path);
        }
        p->last_status = 0;
        say(p, "printer: wrote %s (%u page%s, %ld bytes)%s",
            p->pdf_path, pages, pages == 1 ? "" : "s", pdf_sz,
            kept ? "; kept the .prn for debugging" : "");
    } else {
        p->last_status = 2;
        say(p, "printer: PDF failed for %s (the .prn was kept)", p->prn_path);
    }
    p->last_pages = pages;
    p->last_pdf_bytes = pdf_sz > 0 ? (uint32_t)pdf_sz : 0;
    snprintf(p->last_name, sizeof p->last_name, "%s", p->name);
    p->last_prn_kept = kept;
    p->exit_req = 1;
    (void)from_break;
}

void printer_rx(printer_t *p, const uint8_t *b, unsigned n)
{
    unsigned i;
    if (!p->on || !b) return;
    for (i = 0; i < n && p->on; i++) {
        uint8_t c = b[i];
        if (c == '\r' || c == '\n') {
            if (is_exit_line(p->line, p->nline)) {
                p->nline = 0;
                close_job(p, 0);
                return;
            }
            if (p->nline) { write_prn(p, p->line, p->nline); p->nline = 0; if (!p->on) return; }
            write_prn(p, &c, 1);
            if (!p->on) return;
            continue;
        }
        if (p->nline >= LINE_MAX || p->nbytes + p->nline + 1 > PRINTER_CAP) {
            write_prn(p, p->line, p->nline);
            p->nline = 0;
            if (!p->on) return;
        }
        if (p->nbytes + p->nline + 1 > PRINTER_CAP) { close_job(p, 0); return; }
        p->line[p->nline++] = c;
    }
}

void printer_break(printer_t *p)
{
    if (p->on) {
        say(p, "printer: BREAK, saving %s", p->name);
        close_job(p, 1);
    } else p->exit_req = 1;
}

void printer_leave(printer_t *p)
{
    if (p->on) close_job(p, 0);
    p->exit_req = 0;
}

int printer_active(const printer_t *p) { return p->on; }
int printer_exit_req(const printer_t *p) { return p->exit_req; }

void printer_job_info(const printer_t *p, int *status, unsigned *pages, uint32_t *pdf_bytes,
                      char name[PRINTER_NAME_MAX + 1], int *prn_kept, int *debug_on)
{
    if (status) *status = p->last_status;
    if (pages) *pages = p->last_pages;
    if (pdf_bytes) *pdf_bytes = p->last_pdf_bytes;
    if (name) snprintf(name, PRINTER_NAME_MAX + 1, "%s", p->last_name);
    if (prn_kept) *prn_kept = p->last_prn_kept;
    if (debug_on) *debug_on = p->debug;
}

void printer_query(int *status, unsigned *pages, uint32_t *pdf_bytes,
                   char name[PRINTER_NAME_MAX + 1], int *prn_kept, int *debug_on)
{
    if (inst) { printer_job_info(inst, status, pages, pdf_bytes, name, prn_kept, debug_on); return; }
    if (status) *status = 1;
    if (pages) *pages = 0;
    if (pdf_bytes) *pdf_bytes = 0;
    if (name) name[0] = 0;
    if (prn_kept) *prn_kept = 0;
    if (debug_on) *debug_on = 1;
}
