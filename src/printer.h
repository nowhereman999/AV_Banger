/* printer.h - BASIC PRINTER / LP mode: capture serial bytes as a Line Printer VII
 * and save a PDF under /sbdata/print (CAPS3 0080, frame 30). GPL-2.0-or-later. */
#ifndef AVB_PRINTER_H
#define AVB_PRINTER_H
#include <stdint.h>
#include <stdio.h>

enum { PRINTER_NAME_MAX = 40, PRINTER_CAP = 1024 * 1024, PRINTER_LINE_MAX = 16384 };

typedef struct {
    void (*log)(void *ctx, const char *msg);
} printer_ops_t;

struct printer {
    printer_ops_t ops; void *ctx;
    char dir[512];
    int debug;                 /* 1 = keep .prn after a good PDF (opt-in) */
    int on;                    /* capturing */
    int exit_req;
    FILE *prn;
    char name[PRINTER_NAME_MAX + 1];
    char prn_path[768];
    char pdf_path[768];
    unsigned nbytes;
    uint8_t line[PRINTER_LINE_MAX];
    unsigned nline;
    /* last job */
    int last_status;           /* 0 ok, 1 none, 2 pdf failed */
    unsigned last_pages;
    uint32_t last_pdf_bytes;
    char last_name[PRINTER_NAME_MAX + 1];
    int last_prn_kept;
};
typedef struct printer printer_t;

unsigned printer_sizeof(void);
void     printer_init(printer_t *p, const printer_ops_t *ops, void *ctx);
void     printer_set_dir(printer_t *p, const char *dir);   /* NULL: AVB_PRINT_DIR or /sbdata/print */
void     printer_set_debug(printer_t *p, int on);          /* also writes <dir>/debug; default off */
int      printer_debug(const printer_t *p);
void     printer_enter(printer_t *p, const char *line);    /* "PRINTER", "PRINTER 'NAME'", "LP ..." */
void     printer_rx(printer_t *p, const uint8_t *b, unsigned n);
void     printer_break(printer_t *p);                      /* end the job, same as a clean AT+EXIT */
void     printer_leave(printer_t *p);                      /* silent close if a job is still open */
int      printer_active(const printer_t *p);
int      printer_exit_req(const printer_t *p);             /* 1 after AT+EXIT / BREAK / cap: leave mode */
/* Last job, for protocol frame 30. name is 0-terminated, at most PRINTER_NAME_MAX letters. */
void     printer_job_info(const printer_t *p, int *status, unsigned *pages, uint32_t *pdf_bytes,
                          char name[PRINTER_NAME_MAX + 1], int *prn_kept, int *debug_on);
/* Same info from the daemon's printer instance (for protocol frame 30). */
void     printer_query(int *status, unsigned *pages, uint32_t *pdf_bytes,
                       char name[PRINTER_NAME_MAX + 1], int *prn_kept, int *debug_on);

#endif
