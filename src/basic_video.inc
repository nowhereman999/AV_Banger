/* Included by avbmode.c. Run after whitespace/case normalization outside quotes.
 * The format describes byte, signed word, optional byte, or quoted string. */
static const struct { const char *word, *args; uint8_t op,sub; } video_words[] = {
    /* Sprite questions (op 7E marks a query frame, sub = kind): the Pi answers on the printer line,
     * read with the AVBRX helper (coco/basic/AVBRX.ASM). Longer words before their prefixes. */
    {"WHERE","",0x7E,0}, {"HITTILE","",0x7E,3}, {"HIT","",0x7E,1}, {"TILEAT","",0x7E,4},
    {"PMODE","b",0x41,0x91}, {"HSCREEN","b",0x40,1}, {"ASPECT","b",0x41,0x92},
    {"VRESET","",0x40,0}, {"MODE","b",0x40,1}, {"CLS","?",0x40,2},
    {"PALETTE","bbbb",0x40,3}, {"LAYER","bb",0x40,4}, {"IMAGE","b",0x40,9},
    {"BORDER","b",0x40,10}, {"BANK","b",0x40,0x78},
    {"TEXTSIZE","b",0x41,0x93}, {"INKRGB","bbb",0x41,0x94},
    {"TEXTXY","wws",0x41,0x95}, {"CENTER","ws",0x41,0x96}, {"PRINT@","us",0x41,0x97},
    {"FONT","b",0x40,0x40}, {"INK","b?",0x40,0x41}, {"TPOS","bb",0x40,0x42},
    {"TCLS","?",0x40,0x43}, {"WINDOW","bbbbb",0x40,0x44}, {"TWIN","b",0x40,0x47},
    {"NUMAT","bbbb?",0x40,0x45}, {"NUMADD","bw",0x40,0x46}, {"NUM","bu",0x47,0},
    {"RGB","bbb",0x41,0x8E}, {"PIXEL","wwbbb",0x41,0x8F},
    {"COLOR","b",0x40,0x50}, {"LINE","wwww",0x40,0x51}, {"BOX","wwww",0x40,0x52},
    {"FILL","wwww",0x40,0x53}, {"CIRCLE","wwb",0x40,0x54}, {"DISC","wwb",0x40,0x55},
    {"GRAD","wwwwbbb",0x40,0x56}, {"BARDEF","bwwbbbb",0x40,0x57}, {"BAR","bb",0x4b,0},
    {"PLOT","ww",0x40,0x58}, {"DCLS","",0x40,0x59}, {"BEGIN","",0x40,0x70},
    {"COMMIT","",0x45,0}, {"TEXT","bbs",0x41,0x81}, {"PRINT","s",0x41,0x80},
    /* Sprites: SPRITE emits SPRDEF+SPRPOS (handled below). FRAME/HIDE/SHOW are short ops. */
    {"SPRITE","",0x40,0x10},
    {"FRAME","bb",0x44,0},
    {"MOVE","bwwb",0x40,0x13},
    {"HIDE","b",0x48,0},
    {"SHOW","b",0x48,1},
    {"FLIP","bb",0x40,0x15},
    {"PRIORITY","bb",0x40,0x19},
    {"ANIM","bbbb?",0x40,0x1A},
    /* Tile map (layer 1 of the bank: `tiles 0` + `map 0`). '1' is the constant layer byte, 'c' a signed
     * byte. SCROLL emits 40 33 or, with a glide time, 40 39 (handled below). SCROLLV before SCROLL. */
    {"MAP","1?",0x40,0x30},
    {"TILE","1bbb",0x40,0x31},
    {"SCROLLV","1cc",0x40,0x34},
    {"SCROLL","",0x40,0x33},
    {"CAMERA","b?",0x40,0x38},
    /* Screen effects (CAPS2 0400). FADEIN/FADEOUT/TINTOFF and PATH/STOPPATH are handled in video_fx. */
    {"FADE","bb",0x40,0x05},
    {"TINT","bbbb",0x40,0x0B}
};

/* Parse a decimal number at *i. word=1 is a 16-bit field (signed unless unsigned_word). */
static int video_num(const char *s, unsigned *i, int *value, int word, int unsigned_word)
{
    int neg = s[*i] == '-';
    if (neg) ++*i;
    if (!is_dig(s[*i])) return 0;
    int v = 0;
    while (is_dig(s[*i])) {
        v = v * 10 + s[(*i)++] - '0';
        if (v > (word && unsigned_word && !neg ? 65535 : 32767 + neg)) return 0;
    }
    if (neg) v = -v;
    if (!word && (unsigned)v > 255) return 0;
    *value = v;
    return 1;
}

/* SPRITE n,x,y,frame[,sheet] -> 40 10 n sheet frame + 40 11 n xH xL yH yL.
 * SPRITE n,x,y,'SHIP' (CAPS3 0100) -> 41 len 89 n nlen name + 40 11 n x y (picture as a sprite). */
static int video_sprite(const char *s, unsigned *cursor, uint8_t *out, unsigned room)
{
    unsigned i = *cursor + 6; /* past "SPRITE" */
    int n, x, y, frame, sheet = 0;
    if (!video_num(s, &i, &n, 0, 0) || n < 0) return -1;
    if (s[i++] != ',' || !video_num(s, &i, &x, 1, 0)) return -1;
    if (s[i++] != ',' || !video_num(s, &i, &y, 1, 0)) return -1;
    if (s[i++] != ',') return -1;
    if (s[i] == 39) {
        unsigned ns = ++i;
        while (s[i] && s[i] != 39) i++;
        if (!s[i] || i == ns || i - ns > 8) return -1;
        unsigned nlen = i - ns;
        for (unsigned k = 0; k < nlen; k++) {
            char c = s[ns + k]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return -1;
        }
        i++; /* closing quote */
        if (s[i] && !is_sep(s[i])) return -1;
        unsigned len = 3 + nlen, total = 2 + len + 7;
        if (room < total) return -1;
        out[0] = 0x41; out[1] = (uint8_t)len; out[2] = 0x89; out[3] = (uint8_t)n; out[4] = (uint8_t)nlen;
        for (unsigned k = 0; k < nlen; k++) {
            char c = s[ns + k]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            out[5 + k] = (uint8_t)c;
        }
        uint8_t *q = out + 2 + len;
        q[0] = 0x40; q[1] = 0x11; q[2] = (uint8_t)n;
        q[3] = (unsigned)x >> 8; q[4] = (uint8_t)x;
        q[5] = (unsigned)y >> 8; q[6] = (uint8_t)y;
        *cursor = i;
        return (int)total;
    }
    if (!video_num(s, &i, &frame, 0, 0) || frame < 0) return -1;
    if (s[i] == ',' && (is_dig(s[i + 1]))) {
        ++i;
        if (!video_num(s, &i, &sheet, 0, 0) || sheet < 0) return -1;
    }
    if (s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) return -1; /* too many arguments */
    if (s[i] && !is_sep(s[i])) return -1;
    if (room < 12) return -1;
    out[0] = 0x40; out[1] = 0x10; out[2] = (uint8_t)n; out[3] = (uint8_t)sheet; out[4] = (uint8_t)frame;
    out[5] = 0x40; out[6] = 0x11; out[7] = (uint8_t)n;
    out[8] = (unsigned)x >> 8; out[9] = (uint8_t)x;
    out[10] = (unsigned)y >> 8; out[11] = (uint8_t)y;
    *cursor = i;
    return 12;
}

/* SCROLL x,y[,t] -> 40 33 01 xH xL yH yL (t absent or 0) or 40 39 01 xH xL yH yL t (glide over t ticks). */
static int video_scroll(const char *s, unsigned *cursor, uint8_t *out, unsigned room)
{
    unsigned i = *cursor + 6; /* past "SCROLL" */
    int x, y, t = 0;
    if (!video_num(s, &i, &x, 1, 0)) return -1;
    if (s[i++] != ',' || !video_num(s, &i, &y, 1, 0)) return -1;
    if (s[i] == ',' && is_dig(s[i + 1])) {
        ++i;
        if (!video_num(s, &i, &t, 0, 0)) return -1;
    }
    if (s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) return -1; /* too many arguments */
    if (s[i] && !is_sep(s[i])) return -1;
    unsigned n = t ? 8 : 7;
    if (room < n) return -1;
    out[0] = 0x40; out[1] = t ? 0x39 : 0x33; out[2] = 1;
    out[3] = (unsigned)x >> 8; out[4] = (uint8_t)x;
    out[5] = (unsigned)y >> 8; out[6] = (uint8_t)y;
    if (t) out[7] = (uint8_t)t;
    *cursor = i;
    return (int)n;
}

/* Sprite questions -> frame 7E 04 13 kind n pH pL chk (F1_SPRASK):
 *   WHERE n -> kind 0; HIT n,m -> kind 1 (p = m); HIT n -> kind 2; HITTILE n,t -> kind 3 (p = t, 0-65535);
 *   TILEAT n -> kind 4. */
static int video_ask(const char *s, unsigned *cursor, unsigned word, uint8_t kind, uint8_t *out, unsigned room)
{
    unsigned i = *cursor + word;
    int n, p = 0;
    if (!video_num(s, &i, &n, 0, 0) || n < 0) return -1;
    if (kind == 1 || kind == 3) {
        if (s[i] == ',' && is_dig(s[i + 1])) {
            ++i;
            if (!video_num(s, &i, &p, kind == 3, kind == 3) || p < 0) return -1;
        } else if (kind == 1) kind = 2;      /* HIT n: anything touching n */
        else return -1;                       /* HITTILE needs the tile */
    }
    if (s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) return -1; /* too many arguments */
    if (s[i] && !is_sep(s[i])) return -1;
    if (room < 8) return -1;
    uint8_t d[6] = { 4, 0x13, kind, (uint8_t)n, (uint8_t)((unsigned)p >> 8), (uint8_t)p }, sum = 0;
    out[0] = 0x7E;
    for (unsigned k = 0; k < 6; ++k) { out[1 + k] = d[k]; sum += d[k]; }
    out[7] = (uint8_t)(0x100 - sum);
    *cursor = i;
    return 8;
}

/* End of one command: nothing more, or a separator. */
static int video_end(const char *s, unsigned i) { return !s[i] || is_sep(s[i]); }

/* FADEIN [t] / FADEOUT [t] (t default 30), TINTOFF, STOPPATH n and
 * PATH n,x1,y1[,x2,y2...],speed[,mode] -> 41 len 83 n x1H x1L y1H y1L ... + 40 14 n n speed mode.
 * The speed is required: after n an odd count of numbers ends with speed, an even count with speed,mode.
 * speed = sixteenths of a pixel per tick (16 = 60 pixels a second), mode 0 once, 1 loop, 2 ping-pong.
 * Returns 0 when the word is none of these, -1 when malformed, else the byte count. */
static int video_fx(const char *s, unsigned *cursor, uint8_t *out, unsigned room)
{
    unsigned i = *cursor;
    int t = 30;
    if (!strncmp(s + i, "FADEIN", 6) || !strncmp(s + i, "FADEOUT", 7)) {
        int out_ = s[i + 4] == 'O';
        i += out_ ? 7 : 6;
        if (is_dig(s[i]) && !video_num(s, &i, &t, 0, 0)) goto bad;
        if (!video_end(s, i) || room < 4) goto bad;
        out[0] = 0x40; out[1] = 0x05; out[2] = (uint8_t)out_; out[3] = (uint8_t)t;
        *cursor = i; return 4;
    }
    if (!strncmp(s + i, "TINTOFF", 7)) {
        i += 7;
        if (!video_end(s, i) || room < 6) goto bad;
        out[0] = 0x40; out[1] = 0x0B; out[2] = out[3] = out[4] = out[5] = 0;
        *cursor = i; return 6;
    }
    /* SCALE n,p (percent: 100 normal, 200 = 2x, 400 = 4x, 50 = half; 7-1593) -> 41 03 84 n s (s = sixteenths)
     * ROTATE n,d (degrees clockwise, any whole number; 90 steps exact) -> 41 03 85 n a (a = 256ths of a turn).
     * CAPS2 4000. Both turn / grow about the sprite's centre; WHERE still gives the unscaled top-left. */
    if (!strncmp(s + i, "SCALE", 5) || !strncmp(s + i, "ROTATE", 6)) {
        int rot = s[i] == 'R', n, v;
        i += rot ? 6 : 5;
        if (!video_num(s, &i, &n, 0, 0) || n < 0 || s[i++] != ',' || !video_num(s, &i, &v, 1, 0)) goto bad;
        if (s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-')) goto bad;   /* too many arguments */
        if (!video_end(s, i) || room < 5) goto bad;
        unsigned b;
        if (rot) { int d = v % 360; if (d < 0) d += 360; b = deg_byte((unsigned)d) & 255; }
        else { if (v < 7 || v > 1593) goto bad; b = (unsigned)(v * 16 + 50) / 100; }
        out[0] = 0x41; out[1] = 3; out[2] = rot ? 0x85 : 0x84; out[3] = (uint8_t)n; out[4] = (uint8_t)b;
        *cursor = i; return 5;
    }
    if (!strncmp(s + i, "STOPPATH", 8)) {
        int n;
        i += 8;
        if (!video_num(s, &i, &n, 0, 0) || n < 0 || !video_end(s, i) || room < 3) goto bad;
        out[0] = 0x40; out[1] = 0x20; out[2] = (uint8_t)n;
        *cursor = i; return 3;
    }
    if (!strncmp(s + i, "PATH", 4)) {
        int n, v[2 * 16 + 2], c = 0;
        i += 4;
        if (!video_num(s, &i, &n, 0, 0) || n < 0) goto bad;
        while (s[i] == ',') {
            ++i;
            if (c >= (int)(sizeof v / sizeof *v) || !video_num(s, &i, &v[c], 1, 0)) goto bad;
            ++c;
        }
        if (!video_end(s, i)) goto bad;
        int mode = 0, speed, pts = c - 1;
        if (c % 2 == 0) { pts = c - 2; mode = c >= 2 ? v[c - 1] : -1; }
        if (pts < 2 || pts > 32 || mode < 0 || mode > 2) goto bad;
        speed = v[pts];
        if (speed < 1 || speed > 255) goto bad;
        unsigned len = 2 + 2 * (unsigned)pts, total = 2 + len + 6;
        if (room < total) goto bad;
        out[0] = 0x41; out[1] = (uint8_t)len; out[2] = 0x83; out[3] = (uint8_t)n;
        for (int k = 0; k < pts; ++k) { out[4 + 2 * k] = (uint8_t)((unsigned)v[k] >> 8); out[5 + 2 * k] = (uint8_t)v[k]; }
        uint8_t *q = out + 2 + len;
        q[0] = 0x40; q[1] = 0x14; q[2] = (uint8_t)n; q[3] = (uint8_t)n; q[4] = (uint8_t)speed; q[5] = (uint8_t)mode;
        *cursor = i; return (int)total;
    }
    return 0;
bad:
    i = *cursor;
    { int quoted = 0;
      while (s[i]) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; } }
    *cursor = i;
    return -1;
}


/* GET/PUT/PAINT/DRAW/PSET/PRESET (CAPS3 0100). GET is a query (frame 31), handled in avbmode.c.
 * PUT/PAINT/DRAW/PSET/PRESET emit video bytes. Returns 0 if the word is none of these. */
static int video_xy_pair(const char *s, unsigned *i, int *x, int *y)
{
    int paren = s[*i] == '(';
    if (paren) ++*i;
    if (!video_num(s, i, x, 1, 0)) return 0;
    if (s[(*i)++] != ',') return 0;
    if (!video_num(s, i, y, 1, 0)) return 0;
    if (paren) { if (s[*i] != ')') return 0; ++*i; }
    return 1;
}
static int video_qname(const char *s, unsigned *i, char name[9], unsigned *nlen)
{
    if (s[*i] != 39) return 0;
    unsigned ns = ++*i;
    while (s[*i] && s[*i] != 39) ++*i;
    if (!s[*i] || *i == ns || *i - ns > 8) return 0;
    *nlen = *i - ns;
    for (unsigned k = 0; k < *nlen; k++) {
        char c = s[ns + k]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        name[k] = c;
    }
    name[*nlen] = 0;
    ++*i;
    return 1;
}
static int video_put_action(const char *s, unsigned *i, int *act)
{
    *act = 0;
    if (s[*i] != ',') return 1;
    unsigned j = *i + 1;
    static const struct { const char *w; int v; } A[] = {
        { "PRESET", 1 }, { "PSET", 0 }, { "AND", 2 }, { "OR", 3 }, { "NOT", 4 }
    };
    for (unsigned k = 0; k < sizeof A / sizeof *A; k++) {
        unsigned L = (unsigned)strlen(A[k].w);
        if (!strncmp(s + j, A[k].w, L) && (!(s[j + L] >= 'A' && s[j + L] <= 'Z'))) {
            *i = j + L; *act = A[k].v; return 1;
        }
    }
    return 0;
}
static int video_pic(const char *s, unsigned *cursor, uint8_t *out, unsigned room)
{
    unsigned i = *cursor;
    if (!strncmp(s + i, "PAINT", 5) && !(s[i + 5] >= 'A' && s[i + 5] <= 'Z')) {
        int x, y, color = -1, border = 0, has_b = 0;
        i += 5;
        if (!video_xy_pair(s, &i, &x, &y)) goto bad;
        if (s[i] == ',' && (is_dig(s[i + 1]))) {
            ++i; if (!video_num(s, &i, &color, 0, 0)) goto bad;
            if (s[i] == ',' && (is_dig(s[i + 1]))) { ++i; if (!video_num(s, &i, &border, 0, 0)) goto bad; has_b = 1; }
        }
        if (s[i] && !is_sep(s[i])) goto bad;
        if (room < 9) goto bad;
        if (color > 255 || border > 255) goto bad;
        /* flag 0 = fill the start colour with `color` (or the pen if colour was omitted),
         * flag 1 = stop at `border`, flag 2 = colour omitted (use the current pen). */
        out[0] = 0x40; out[1] = 0x5A;
        out[2] = (unsigned)x >> 8; out[3] = (uint8_t)x;
        out[4] = (unsigned)y >> 8; out[5] = (uint8_t)y;
        out[6] = (uint8_t)(color < 0 ? 0 : color);
        out[7] = (uint8_t)border;
        out[8] = (uint8_t)(color < 0 ? 2 : has_b ? 1 : 0);
        *cursor = i; return 9;
    }
    if (!strncmp(s + i, "PRESET", 6) && !(s[i + 6] >= 'A' && s[i + 6] <= 'Z')) {
        int x, y;
        i += 6;
        if (!video_xy_pair(s, &i, &x, &y) || (s[i] && !is_sep(s[i])) || room < 6) goto bad;
        out[0] = 0x40; out[1] = 0x5B;
        out[2] = (unsigned)x >> 8; out[3] = (uint8_t)x;
        out[4] = (unsigned)y >> 8; out[5] = (uint8_t)y;
        *cursor = i; return 6;
    }
    if (!strncmp(s + i, "PSET", 4) && !(s[i + 4] >= 'A' && s[i + 4] <= 'Z')) {
        int x, y, c = -1;
        i += 4;
        if (!video_xy_pair(s, &i, &x, &y)) goto bad;
        if (s[i] == ',' && (is_dig(s[i + 1]))) { ++i; if (!video_num(s, &i, &c, 0, 0)) goto bad; }
        if (s[i] && !is_sep(s[i])) goto bad;
        unsigned n = c >= 0 ? 9 : 6;
        if (room < n) goto bad;
        unsigned o = 0;
        if (c >= 0) { out[o++] = 0x40; out[o++] = 0x50; out[o++] = (uint8_t)c; }
        out[o++] = 0x40; out[o++] = 0x58;
        out[o++] = (unsigned)x >> 8; out[o++] = (uint8_t)x;
        out[o++] = (unsigned)y >> 8; out[o++] = (uint8_t)y;
        *cursor = i; return (int)o;
    }
    if (!strncmp(s + i, "DRAW", 4) && !(s[i + 4] >= 'A' && s[i + 4] <= 'Z')) {
        i += 4;
        if (s[i++] != 39) goto bad;
        unsigned ns = i;
        while (s[i] && s[i] != 39) i++;
        if (!s[i]) goto bad;
        unsigned sl = i - ns;
        i++; /* quote */
        if (s[i] && !is_sep(s[i])) goto bad;
        unsigned len = 1 + sl, total = 2 + len;
        if (room < total || sl > 90) goto bad;
        out[0] = 0x41; out[1] = (uint8_t)len; out[2] = 0x88;
        memcpy(out + 3, s + ns, sl);
        *cursor = i; return (int)total;
    }
    if (!strncmp(s + i, "PUT", 3) && !(s[i + 3] >= 'A' && s[i + 3] <= 'Z')) {
        char name[9]; unsigned nlen = 0; int x1, y1, x2 = 0, y2 = 0, clip = 0, act = 0;
        i += 3;
        if (s[i] == 39) {
            if (!video_qname(s, &i, name, &nlen)) goto bad;
            if (s[i++] != ',') goto bad;
            if (!video_xy_pair(s, &i, &x1, &y1)) goto bad;
            if (s[i] == '-' || (s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-' || s[i + 1] == '('))) {
                if (s[i] == '-') ++i; else ++i;
                if (!video_xy_pair(s, &i, &x2, &y2)) goto bad;
                clip = 1;
            }
        } else {
            if (!video_xy_pair(s, &i, &x1, &y1)) goto bad;
            if (s[i] == '-') { ++i; if (!video_xy_pair(s, &i, &x2, &y2)) goto bad; clip = 1; }
            else if (s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-' || s[i + 1] == '(')) {
                /* PUT x,y,x2,y2,'NAME' is unusual; require name next if no second corner yet:
                 * ECB is (x1,y1)-(x2,y2),'NAME'. After one pair, comma + quote is the name (no clip). */
                ;
            } else if (s[i] != ',') goto bad;
            if (s[i++] != ',') goto bad;
            if (!video_qname(s, &i, name, &nlen)) goto bad;
        }
        if (!video_put_action(s, &i, &act)) goto bad;
        if (s[i] && !is_sep(s[i])) goto bad;
        unsigned body = 3 + nlen + 4 + (clip ? 4 : 0), total = 2 + body;
        if (room < total) goto bad;
        out[0] = 0x41; out[1] = (uint8_t)body; out[2] = 0x87; out[3] = (uint8_t)act; out[4] = (uint8_t)nlen;
        memcpy(out + 5, name, nlen);
        uint8_t *c = out + 5 + nlen;
        c[0] = (unsigned)x1 >> 8; c[1] = (uint8_t)x1;
        c[2] = (unsigned)y1 >> 8; c[3] = (uint8_t)y1;
        if (clip) {
            c[4] = (unsigned)x2 >> 8; c[5] = (uint8_t)x2;
            c[6] = (unsigned)y2 >> 8; c[7] = (uint8_t)y2;
        }
        *cursor = i; return (int)total;
    }
    return 0;
bad:
    i = *cursor;
    { int quoted = 0;
      while (s[i]) { if (!quoted && (s[i] == ':' || s[i] == ';')) break; if (s[i++] == 39) quoted = !quoted; } }
    *cursor = i;
    return -1;
}

/* Return 0 for an old keyword, -1 for a malformed video command. */
static int video_word(const char *s, unsigned *cursor, uint8_t *out, unsigned room)
{
    int fx = video_fx(s, cursor, out, room);
    if (fx) return fx;
    int pic = video_pic(s, cursor, out, room);
    if (pic) return pic;
    for (unsigned k = 0; k < sizeof video_words / sizeof *video_words; ++k) {
        unsigned len = (unsigned)strlen(video_words[k].word), i = *cursor;
        if (strncmp(s + i, video_words[k].word, len)) continue;
        if (s[i + len] >= 'A' && s[i + len] <= 'Z') continue;   /* MODEM is not MODE */
        int special = !strcmp(video_words[k].word, "SPRITE") ? 1 : !strcmp(video_words[k].word, "SCROLL") ? 2
                    : video_words[k].op == 0x7E ? 3 : 0;
        if (special) {
            int n = special == 1 ? video_sprite(s, cursor, out, room) : special == 2 ? video_scroll(s, cursor, out, room)
                  : video_ask(s, cursor, len, video_words[k].sub, out, room);
            if (n < 0) {
                i = *cursor; int quoted = 0;
                while (s[i]) {
                    if (!quoted && (s[i] == ':' || s[i] == ';')) break;
                    if (s[i++] == 39) quoted = !quoted;
                }
                *cursor = i; return -1;
            }
            return n;
        }
        i += len;
        uint8_t packet[AVBM_LINE_MAX + 8];
        uint8_t op = video_words[k].op, sub = video_words[k].sub;
        unsigned n = 0;
        packet[n++] = op;
        if (op == 0x41) packet[n++] = 0;
        if (op == 0x41 || op == 0x40) packet[n++] = sub;
        const char *fmt = video_words[k].args;
        for (unsigned arg = 0, got = 0; fmt[arg]; ++arg) {
            if (fmt[arg] == '1') { packet[n++] = 1; continue; } /* constant layer byte, no input */
            int sep = got && s[i] == ',' && (is_dig(s[i + 1]) || s[i + 1] == '-' || s[i + 1] == 39);
            if (fmt[arg] == '?' && !sep && (got || !is_dig(s[i]))) {
                packet[n++] = sub == 0x41 || sub == 0x43 ? 255 : sub == 0x1A ? 1 : sub == 0x38 ? 16 : 0;
                continue;
            }
            if (got && !sep) goto invalid;
            ++got;
            i += sep;
            if (fmt[arg] == 's') {
                if (s[i++] != 39) goto invalid;
                while (s[i] && s[i] != 39) packet[n++] = s[i++];
                if (!s[i]) goto invalid;
                ++i; continue;
            }
            int neg = s[i] == '-';
            if (neg) ++i;
            if (!is_dig(s[i])) goto invalid;
            int value = 0;
            while (is_dig(s[i])) {
                value = value * 10 + s[i++] - '0';
                if (value > (fmt[arg] == 'u' && !neg ? 65535 : 32767 + neg)) goto invalid;
            }
            if (neg) value = -value;
            if (fmt[arg] == 'w' || fmt[arg] == 'u') packet[n++] = (unsigned)value >> 8;
            else if (fmt[arg] == 'c') { if (value < -128 || value > 127) goto invalid; }
            else if ((unsigned)value > 255) goto invalid;
            packet[n++] = value;
        }
        if (s[i] && !is_sep(s[i])) goto invalid;
        if (op == 0x40 && sub == 1) {
            if (!strcmp(video_words[k].word, "HSCREEN")) {
                if (packet[2] < 1 || packet[2] > 4) goto invalid;
                packet[2] = packet[2] <= 2 ? 7 : 8;
            } else if (packet[2] > 12) goto invalid;
        }
        if (op == 0x41 && sub == 0x93 && (packet[3] < 1 || packet[3] > 8)) goto invalid;
        if (op == 0x41 && sub == 0x96 && packet[3] >= 128) goto invalid;
        if (op == 0x41 && ((sub == 0x91 && packet[3] > 4) ||
                           (sub == 0x92 && packet[3] > 2))) goto invalid;
        if (op == 0x41 && (sub == 0x8E || sub == 0x8F) &&
            s[i] == ',' && (is_dig(s[i+1]) || s[i+1] == '-')) goto invalid;
        if (op == 0x48) packet[n++] = sub;
        if (op == 0x41) packet[1] = n - 2;
        if (n > room) goto invalid;
        memcpy(out, packet, n); *cursor = i; return (int)n;
invalid:
        /* Skip the complete bad command, including separators inside quoted text. */
        i = *cursor; int quoted = 0;
        while (s[i]) {
            if (!quoted && (s[i] == ':' || s[i] == ';')) break;
            if (s[i++] == 39) quoted = !quoted;
        }
        *cursor = i; return -1;
    }
    return 0;
}
