/* lpvii.c - Line Printer VII interpreter and a small Flate PDF writer.
 * GPL-2.0-or-later. See lpvii.h for sources. */
#include "lpvii.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "lpvii_font.inc"

#define PW   ((int)(LPVII_PAGE_W_IN * LPVII_DPI + 0.5))  /* 2142 */
#define PH   ((int)(LPVII_PAGE_H_IN * LPVII_DPI + 0.5))  /* 2772 */
#define MARG ((int)(LPVII_MARGIN_IN * LPVII_DPI + 0.5))  /* 63 */
#define COL_PX 4.2          /* 252/60 */
#define Y_TEXT 42           /* 1/6 inch at 252 dpi */
#define Y_GFX  28           /* 1/9 inch at 252 dpi */
#define Y_DOT   4           /* one 63-dpi dot */
#define MAX_PAGES 64

enum { ST_NORM, ST_POS, ST_ESC, ST_ESC_H, ST_ESC_L, ST_FS, ST_FS_PAT };

struct page { uint8_t *z; unsigned zlen; };

struct lpvii {
    int gfx, elong, st;
    int x;                  /* 0..479 dot column */
    int y;                  /* 252-dpi units from the top of the page */
    int pos_n, pos_v;       /* character POS digits */
    int esc_h;
    int fs_count;
    int dirty;              /* current page has marks or a line advance */
    unsigned npages;
    struct page pages[MAX_PAGES];
    uint8_t *bmp;           /* PW * PH, 255 = white */
};

unsigned lpvii_sizeof(void) { return (unsigned)sizeof(struct lpvii); }

static int is_ctrl(uint8_t b)
{
    return b == 10 || b == 12 || b == 13 || b == 14 || b == 15 || b == 16
        || b == 18 || b == 26 || b == 27 || b == 28 || b == 30 || b == 31;
}

static void clear_page(lpvii_t *s)
{
    if (s->bmp) memset(s->bmp, 255, (size_t)PW * (size_t)PH);
    s->x = 0;
    s->y = MARG;
    s->dirty = 0;
}

void lpvii_init(lpvii_t *s)
{
    memset(s, 0, sizeof *s);
    s->bmp = (uint8_t *)malloc((size_t)PW * (size_t)PH);
    s->y = MARG;
    if (s->bmp) memset(s->bmp, 255, (size_t)PW * (size_t)PH);
}

void lpvii_free(lpvii_t *s)
{
    unsigned i;
    if (!s) return;
    for (i = 0; i < s->npages; i++) free(s->pages[i].z);
    free(s->bmp);
    memset(s, 0, sizeof *s);
}

static int commit_page(lpvii_t *s)
{
    uLongf bound, zlen;
    uint8_t *z;
    if (!s->bmp) return LPVII_ERR;
    if (s->npages >= MAX_PAGES) return LPVII_CAP;
    bound = compressBound((uLong)PW * (uLong)PH);
    z = (uint8_t *)malloc(bound);
    if (!z) return LPVII_ERR;
    zlen = bound;
    if (compress(z, &zlen, s->bmp, (uLong)PW * (uLong)PH) != Z_OK) { free(z); return LPVII_ERR; }
    s->pages[s->npages].z = z;
    s->pages[s->npages].zlen = (unsigned)zlen;
    s->npages++;
    clear_page(s);
    return LPVII_OK;
}

static void new_page(lpvii_t *s)
{
    if (s->dirty || s->npages == 0) {
        if (commit_page(s) < 0) return;
    } else {
        /* already a blank current page after a previous commit: keep it */
        s->x = 0;
        s->y = MARG;
    }
}

static void ink_dot(lpvii_t *s, double cx, double cy)
{
    const double rad = 1.85;
    int x0, y0, x1, y1, x, y;
    if (!s->bmp) return;
    x0 = (int)floor(cx - rad - 1);
    y0 = (int)floor(cy - rad - 1);
    x1 = (int)ceil(cx + rad + 1);
    y1 = (int)ceil(cy + rad + 1);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= PW) x1 = PW - 1;
    if (y1 >= PH) y1 = PH - 1;
    for (y = y0; y <= y1; y++) {
        for (x = x0; x <= x1; x++) {
            double dx = (x + 0.5) - cx, dy = (y + 0.5) - cy;
            double d = sqrt(dx * dx + dy * dy) / rad;
            double ink;
            int v, p;
            if (d >= 1.0) continue;
            ink = (1.0 - d * d) * 220.0;          /* soft round ribbon strike, not a hard square */
            p = y * PW + x;
            v = s->bmp[p] - (int)(ink + 0.5);
            s->bmp[p] = (uint8_t)(v < 0 ? 0 : v);
            s->dirty = 1;
        }
    }
}

/* pattern: bit 7 must be set to count as a graphic column; bit 0 is the top dot, bit 6 the bottom. */
static void paint_col(lpvii_t *s, uint8_t pat)
{
    int r;
    double cx, cy0;
    if (s->x >= LPVII_COLS) {
        /* wrap */
        s->x = 0;
        s->y += s->gfx ? Y_GFX : Y_TEXT;
        if (s->y + 7 * Y_DOT > PH - MARG) new_page(s);
    }
    cx = MARG + s->x * COL_PX + COL_PX * 0.5;
    cy0 = s->y + Y_DOT * 0.5;
    if (pat & 0x80) {
        for (r = 0; r < 7; r++) {
            if (pat & (1u << r)) ink_dot(s, cx, cy0 + r * Y_DOT);
        }
    }
    s->x++;
}

static void paint_char(lpvii_t *s, uint8_t ch)
{
    int wide = s->elong;
    int w = wide ? 12 : 6;
    const uint8_t *g;
    int c, k;
    if (ch < 32 || ch > 127) return;
    if (s->x + w > LPVII_COLS) {
        s->x = 0;
        s->y += Y_TEXT;
        if (s->y + 7 * Y_DOT > PH - MARG) new_page(s);
    }
    g = lpvii_font[ch - 32];
    for (c = 0; c < 5; c++) {
        uint8_t col = (uint8_t)(g[c] | 0x80);
        if (wide) { paint_col(s, col); paint_col(s, col); }
        else paint_col(s, col);
    }
    for (k = 0; k < (wide ? 2 : 1); k++) paint_col(s, 0x80);   /* gap: blank column(s) */
}

static void do_lf(lpvii_t *s)
{
    s->x = 0;
    s->y += s->gfx ? Y_GFX : Y_TEXT;
    s->dirty = 1;
    if (s->y + 7 * Y_DOT > PH - MARG) new_page(s);
}

static void do_cr_only(lpvii_t *s)
{
    s->x = 0;
}

static void set_char_pos(lpvii_t *s, int nn)
{
    /* nn is 00..79; printing starts at character position nn+1 (1-based). */
    if (nn < 0 || nn > 79) return;
    s->x = nn * LPVII_CELL;
}

static void set_dot_pos(lpvii_t *s, int spec)
{
    /* specified value is one less than the 1-based column; 0-based x = spec, range 0..479. */
    if (spec < 0 || spec > 479) return;
    s->x = spec;
}

static void feed_one(lpvii_t *s, uint8_t b);

static void handle_ctrl(lpvii_t *s, uint8_t b)
{
    switch (b) {
    case 10: case 13: do_lf(s); break;                         /* LF / CR: print and advance */
    case 12: new_page(s); break;                               /* FF: convenience page break */
    case 14: s->gfx = 0; s->elong = 1; break;                  /* SO: elongated text (LP VII / Seikosha) */
    case 15: s->gfx = 0; s->elong = 0; break;                  /* SI: standard text */
    case 16: s->st = ST_POS; s->pos_n = 0; s->pos_v = 0; break;
    case 18: s->gfx = 1; break;                                /* DC2: graphics */
    case 26: do_cr_only(s); break;                             /* SUB: CR without LF */
    case 27: s->st = ST_ESC; break;
    case 28: s->st = ST_FS; break;
    case 30: s->gfx = 0; s->elong = 0; break;                  /* RS: character / normal width (DMP-100) */
    case 31: s->gfx = 0; s->elong = 1; break;                  /* US: double-width (DMP-100) */
    default: break;
    }
}

static void finish_pos(lpvii_t *s)
{
    if (s->pos_n) set_char_pos(s, s->pos_v);
    s->st = ST_NORM;
}

static void feed_one(lpvii_t *s, uint8_t b)
{
    switch (s->st) {
    case ST_POS:
        if (b >= '0' && b <= '9' && s->pos_n < 2) {
            s->pos_v = s->pos_v * 10 + (b - '0');
            s->pos_n++;
            if (s->pos_n == 2) finish_pos(s);
            return;
        }
        finish_pos(s);
        feed_one(s, b);
        return;
    case ST_ESC:
        if (b == 16) { s->st = ST_ESC_H; return; }
        s->st = ST_NORM;
        feed_one(s, b);
        return;
    case ST_ESC_H:
        s->esc_h = b;
        s->st = ST_ESC_L;
        return;
    case ST_ESC_L:
        set_dot_pos(s, s->esc_h * 256 + b);
        s->st = ST_NORM;
        return;
    case ST_FS:
        s->fs_count = b ? b : 256;
        s->st = ST_FS_PAT;
        return;
    case ST_FS_PAT: {
        int n = s->fs_count, i;
        s->st = ST_NORM;
        if (s->gfx && (b & 0x80)) {
            for (i = 0; i < n; i++) paint_col(s, b);
        }
        return;
    }
    default:
        break;
    }
    /* ST_NORM */
    if (is_ctrl(b)) { handle_ctrl(s, b); return; }
    if (s->gfx) {
        if (b & 0x80) paint_col(s, b);
        return;
    }
    if (b >= 32 && b <= 127) paint_char(s, b);
}

void lpvii_feed(lpvii_t *s, const uint8_t *b, unsigned n)
{
    unsigned i;
    if (!s || !s->bmp) return;
    for (i = 0; i < n; i++) feed_one(s, b[i]);
}

unsigned lpvii_pages(const lpvii_t *s) { return s ? s->npages : 0; }

static int flush_last(lpvii_t *s)
{
    if (!s->bmp) return LPVII_ERR;
    if (s->npages == 0 || s->dirty) {
        if (s->npages >= MAX_PAGES) {
            s->dirty = 0;                       /* keep the pages we already have */
            return s->npages ? LPVII_OK : LPVII_CAP;
        }
        return commit_page(s);
    }
    return LPVII_OK;
}

static int wr(FILE *fp, const void *p, size_t n)
{
    return fwrite(p, 1, n, fp) == n ? 0 : -1;
}

int lpvii_write_pdf(lpvii_t *s, const char *path)
{
    FILE *fp;
    long *off;
    unsigned i, nobj, obj;
    int rc;
    if (!s || !path || !s->bmp) return LPVII_ERR;
    rc = flush_last(s);
    if (rc < 0) return rc;
    if (s->npages == 0) return LPVII_ERR;
    fp = fopen(path, "wb");
    if (!fp) return LPVII_ERR;
    /* objects: 1 catalog, 2 pages, then for each page: page, image, contents (3) */
    nobj = 2 + s->npages * 3;
    off = (long *)calloc(nobj + 1, sizeof(long));
    if (!off) { fclose(fp); return LPVII_ERR; }

    if (fprintf(fp, "%%PDF-1.4\n%%\xE2\xE3\xCF\xD3\n") < 0) goto fail;

    /* 1: Catalog */
    off[1] = ftell(fp);
    if (fprintf(fp, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n") < 0) goto fail;

    /* 2: Pages */
    off[2] = ftell(fp);
    if (fprintf(fp, "2 0 obj\n<< /Type /Pages /Count %u /Kids [", s->npages) < 0) goto fail;
    for (i = 0; i < s->npages; i++) {
        /* page object numbers: 3, 6, 9, ... */
        if (fprintf(fp, "%u 0 R%s", 3 + i * 3, (i + 1 < s->npages) ? " " : "") < 0) goto fail;
    }
    if (fprintf(fp, "] >>\nendobj\n") < 0) goto fail;

    for (i = 0; i < s->npages; i++) {
        unsigned pobj = 3 + i * 3, iobj = pobj + 1, cobj = pobj + 2;
        char content[128];
        int clen;
        /* page */
        off[pobj] = ftell(fp);
        if (fprintf(fp,
            "%u 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
            "/Resources << /XObject << /Im%u %u 0 R >> >> /Contents %u 0 R >>\nendobj\n",
            pobj, i, iobj, cobj) < 0) goto fail;
        /* image */
        off[iobj] = ftell(fp);
        if (fprintf(fp,
            "%u 0 obj\n<< /Type /XObject /Subtype /Image /Width %d /Height %d "
            "/ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode /Length %u >>\nstream\n",
            iobj, PW, PH, s->pages[i].zlen) < 0) goto fail;
        if (wr(fp, s->pages[i].z, s->pages[i].zlen) < 0) goto fail;
        if (fprintf(fp, "\nendstream\nendobj\n") < 0) goto fail;
        /* contents: scale the image to the US Letter box */
        clen = snprintf(content, sizeof content, "q\n612 0 0 792 0 0 cm\n/Im%u Do\nQ\n", i);
        off[cobj] = ftell(fp);
        if (fprintf(fp, "%u 0 obj\n<< /Length %d >>\nstream\n%s\nendstream\nendobj\n",
                    cobj, clen, content) < 0) goto fail;
    }

    {
        long startxref = ftell(fp);
        if (fprintf(fp, "xref\n0 %u\n0000000000 65535 f \n", nobj + 1) < 0) goto fail;
        for (obj = 1; obj <= nobj; obj++) {
            if (fprintf(fp, "%010ld 00000 n \n", off[obj]) < 0) goto fail;
        }
        if (fprintf(fp,
            "trailer\n<< /Size %u /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
            nobj + 1, startxref) < 0) goto fail;
    }
    free(off);
    if (fclose(fp) != 0) return LPVII_ERR;
    return LPVII_OK;
fail:
    free(off);
    fclose(fp);
    return LPVII_ERR;
}

int lpvii_render_file(const char *prn_path, const char *pdf_path, unsigned *pages_out)
{
    FILE *fp;
    uint8_t buf[4096];
    size_t n;
    lpvii_t s;
    int rc;
    if (pages_out) *pages_out = 0;
    lpvii_init(&s);
    if (!s.bmp) return LPVII_ERR;
    fp = fopen(prn_path, "rb");
    if (!fp) { lpvii_free(&s); return LPVII_ERR; }
    while ((n = fread(buf, 1, sizeof buf, fp)) > 0) lpvii_feed(&s, buf, (unsigned)n);
    fclose(fp);
    rc = lpvii_write_pdf(&s, pdf_path);
    if (pages_out) *pages_out = s.npages;
    lpvii_free(&s);
    return rc;
}
