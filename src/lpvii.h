/* lpvii.h - Radio Shack Line Printer VII (26-1167) interpreter and PDF renderer.
 * GPL-2.0-or-later. Written from published catalog specs, the Sept 1981 Rainbow
 * LP VII graphics program, the DMP-100 Operation Manual (same Seikosha GP-100
 * engine) and the Seikosha GP-100A manual. No printer ROM and no proprietary font. */
#ifndef AVB_LPVII_H
#define AVB_LPVII_H
#include <stdint.h>

#define LPVII_COLS      480
#define LPVII_CPI       10
#define LPVII_CELL      6           /* 5-dot glyph + 1-dot gap */
#define LPVII_MAX_PRN   (1024u * 1024u)
#define LPVII_PAGE_W_IN 8.5
#define LPVII_PAGE_H_IN 11.0
#define LPVII_MARGIN_IN 0.25
#define LPVII_DPI       252         /* 4x the 63 dpi vertical pitch; 4.2 px per 60 dpi column */

enum { LPVII_OK = 0, LPVII_ERR = -1, LPVII_CAP = -2 };

typedef struct lpvii lpvii_t;

unsigned lpvii_sizeof(void);
void     lpvii_init(lpvii_t *s);
void     lpvii_free(lpvii_t *s);                 /* releases page bitmaps; the struct can be reused after init */
void     lpvii_feed(lpvii_t *s, const uint8_t *b, unsigned n);
int      lpvii_write_pdf(lpvii_t *s, const char *path);   /* flushes the last page; 0 = ok */
unsigned lpvii_pages(const lpvii_t *s);
int      lpvii_render_file(const char *prn_path, const char *pdf_path, unsigned *pages_out);

#endif
