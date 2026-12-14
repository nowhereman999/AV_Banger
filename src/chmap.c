/* chmap.c - multichannel source -> output speaker matrix. GPL-2.0-or-later. */
#include "chmap.h"
#include <math.h>
#include <string.h>

enum { R_FL = 0, R_FR, R_LFE, R_FC, R_RL, R_RR, R_RLC, R_RRC };   /* = mixer SPK_* */
#define M3DB  0.70710678f        /* -3 dB: centre and surrounds in a fold-down */
#define LFE_FOLD 0.31622777f     /* -10 dB: the LFE in a downmix to speakers without a sub ("modest") */
#define HEADROOM 1.41421356f     /* a downmix row may add up to +3 dB; the output limiter takes the rest */

uint32_t chmap_default_mask(unsigned n)
{
    static const uint32_t m[9] = { 0, 0x4, 0x3, 0x7, 0x33, 0x37, 0x3F, 0x70F, 0x63F };
    return n <= 8 ? m[n] : 0;
}
void chmap_from_mask(uint32_t mask, unsigned n, uint8_t pos[CHMAP_MAXCH])
{
    memset(pos, CP_NONE, CHMAP_MAXCH);
    if (n > CHMAP_MAXCH) n = CHMAP_MAXCH;
    if ((unsigned)__builtin_popcount(mask & 0x7FFu) != n || (mask & ~0x7FFu)) mask = chmap_default_mask(n);
    unsigned k = 0;
    for (unsigned b = 0; b <= CP_SR && k < n; b++) if (mask & (1u << b)) pos[k++] = (uint8_t)b;
}
void chmap_vorbis(unsigned n, uint8_t pos[CHMAP_MAXCH])
{
    static const uint8_t v[9][8] = {
        { 0 }, { CP_FC }, { CP_FL, CP_FR }, { CP_FL, CP_FC, CP_FR }, { CP_FL, CP_FR, CP_BL, CP_BR },
        { CP_FL, CP_FC, CP_FR, CP_BL, CP_BR }, { CP_FL, CP_FC, CP_FR, CP_BL, CP_BR, CP_LFE },
        { CP_FL, CP_FC, CP_FR, CP_SL, CP_SR, CP_BC, CP_LFE },
        { CP_FL, CP_FC, CP_FR, CP_SL, CP_SR, CP_BL, CP_BR, CP_LFE } };
    memset(pos, CP_NONE, CHMAP_MAXCH);
    if (n <= 8) memcpy(pos, v[n], n);
}

typedef struct { int r; float g; } tgt_t;
/* where one source channel goes on an output with these roles (up to 2 targets) */
static int targets(unsigned p, const int8_t *rc, int src_side, tgt_t t[2])
{
    int has[8]; for (int r = 0; r < 8; r++) has[r] = rc[r] >= 0;
    int sev = has[R_RL] && has[R_RLC];                         /* 7.1: RL/RR are the side pair */
    int ls = has[R_RL] ? R_RL : has[R_RLC] ? R_RLC : -1, rs = has[R_RR] ? R_RR : has[R_RRC] ? R_RRC : -1;
    switch (p) {
    case CP_FL: case CP_FLC: t[0] = (tgt_t){ R_FL, 1.0f }; return 1;
    case CP_FR: case CP_FRC: t[0] = (tgt_t){ R_FR, 1.0f }; return 1;
    case CP_FC:  if (has[R_FC]) { t[0] = (tgt_t){ R_FC, 1.0f }; return 1; }
                 t[0] = (tgt_t){ R_FL, M3DB }; t[1] = (tgt_t){ R_FR, M3DB }; return 2;
    case CP_LFE: if (has[R_LFE]) { t[0] = (tgt_t){ R_LFE, 1.0f }; return 1; }
                 t[0] = (tgt_t){ R_FL, LFE_FOLD }; t[1] = (tgt_t){ R_FR, LFE_FOLD }; return 2;
    case CP_SL: case CP_BL: case CP_SR: case CP_BR: {
        int left = p == CP_SL || p == CP_BL, back = p == CP_BL || p == CP_BR;
        int r = left ? ls : rs;
        if (back && sev && src_side) r = left ? R_RLC : R_RRC;   /* 7.1 source on 7.1: back to back */
        if (r < 0) { t[0] = (tgt_t){ left ? R_FL : R_FR, M3DB }; return 1; }
        t[0] = (tgt_t){ r, 1.0f }; return 1;
    }
    case CP_BC:
        if (sev && src_side) { t[0] = (tgt_t){ R_RLC, M3DB }; t[1] = (tgt_t){ R_RRC, M3DB }; return 2; }
        if (ls >= 0 && rs >= 0) { t[0] = (tgt_t){ ls, M3DB }; t[1] = (tgt_t){ rs, M3DB }; return 2; }
        t[0] = (tgt_t){ R_FL, 0.5f }; t[1] = (tgt_t){ R_FR, 0.5f }; return 2;
    default: return 0;
    }
}
static void matrix_roles(const uint8_t *pos, unsigned ns, const int8_t *rc, unsigned onch, float g[CHMAP_MAXCH][CHMAP_MAXCH])
{
    int src_side = 0; for (unsigned s = 0; s < ns; s++) src_side |= pos[s] == CP_SL || pos[s] == CP_SR;
    int ndirect[8] = { 0 };                                     /* surround sources landing on one role at unity */
    tgt_t t[CHMAP_MAXCH][2]; int nt[CHMAP_MAXCH];
    for (unsigned s = 0; s < ns; s++) {
        nt[s] = targets(pos[s], rc, src_side, t[s]);
        int sur = pos[s] == CP_SL || pos[s] == CP_SR || pos[s] == CP_BL || pos[s] == CP_BR;
        if (sur && nt[s] == 1 && t[s][0].g == 1.0f) ndirect[t[s][0].r]++;
    }
    for (unsigned s = 0; s < ns; s++) for (int i = 0; i < nt[s]; i++) {
        int r = t[s][i].r, c = rc[r]; float gg = t[s][i].g;
        if (c < 0 || c >= (int)onch) continue;
        if (gg == 1.0f && ndirect[r] > 1) gg = 1.0f / sqrtf((float)ndirect[r]);   /* side + back folded: -3 dB each */
        g[c][s] += gg;
    }
    float mx = 0.0f;                                            /* downmix headroom */
    for (unsigned c = 0; c < onch; c++) { float a = 0; for (unsigned s = 0; s < ns; s++) a += fabsf(g[c][s]); if (a > mx) mx = a; }
    if (mx > HEADROOM) { float k = HEADROOM / mx; for (unsigned c = 0; c < onch; c++) for (unsigned s = 0; s < ns; s++) g[c][s] *= k; }
}
void chmap_matrix(const uint8_t *pos, unsigned ns, const int8_t role_ch[CHMAP_MAXCH], unsigned onch, float g[CHMAP_MAXCH][CHMAP_MAXCH])
{
    memset(g, 0, sizeof(float) * CHMAP_MAXCH * CHMAP_MAXCH);
    if (ns > CHMAP_MAXCH) ns = CHMAP_MAXCH;
    if (onch > CHMAP_MAXCH) onch = CHMAP_MAXCH;
    int fl = role_ch[R_FL], fr = role_ch[R_FR];
    if (fl >= 0 && fl == fr) {                                  /* mono output: (L+R)/2 of the stereo downmix */
        static const int8_t st[8] = { 0, 1, -1, -1, -1, -1, -1, -1 };
        float s2[CHMAP_MAXCH][CHMAP_MAXCH]; memset(s2, 0, sizeof s2);
        matrix_roles(pos, ns, st, 2, s2);
        if (fl < (int)onch) for (unsigned s = 0; s < ns; s++) g[fl][s] = 0.5f * (s2[0][s] + s2[1][s]);
        return;
    }
    matrix_roles(pos, ns, role_ch, onch, g);
}
void chmap_to_stereo(const int16_t *in, uint32_t frames, const uint8_t *pos, unsigned ns, int16_t *out)
{
    static const int8_t st[8] = { 0, 1, -1, -1, -1, -1, -1, -1 };
    float g[CHMAP_MAXCH][CHMAP_MAXCH]; matrix_roles(pos, ns, st, 2, (memset(g, 0, sizeof g), g));
    for (uint32_t k = 0; k < frames; k++, in += ns)
        for (int c = 0; c < 2; c++) {
            float a = 0.0f; for (unsigned s = 0; s < ns; s++) a += g[c][s] * (float)in[s];
            long v = lrintf(a); out[2 * k + c] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
}
