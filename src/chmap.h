/* chmap.h - multichannel music: where each source channel belongs, and the gain matrix that puts a
 * 3-8 channel source on an output (1:1 on 7.1, side/back folded on 5.1, ITU-style downmix on stereo,
 * (L+R)/2 of that on mono). Portable core, no state. GPL-2.0-or-later. */
#ifndef CHMAP_H
#define CHMAP_H
#include <stdint.h>
/* source channel positions = the WAVE_FORMAT_EXTENSIBLE dwChannelMask bit numbers */
enum { CP_FL = 0, CP_FR, CP_FC, CP_LFE, CP_BL, CP_BR, CP_FLC, CP_FRC, CP_BC, CP_SL, CP_SR, CP_NONE = 0xFF };
#define CHMAP_MAXCH 8
/* default layout of n channels in WAV / FLAC order (1 FC, 2 FL FR, 3 +FC, 4 FL FR BL BR, 5 +FC,
 * 6 FL FR FC LFE BL BR, 7 FL FR FC LFE BC SL SR, 8 FL FR FC LFE BL BR SL SR) */
uint32_t chmap_default_mask(unsigned n);
/* positions of n channels from a WAV channel mask (bits in ascending order); a mask that does not
 * have exactly n known bits (0-10) falls back to the default layout */
void     chmap_from_mask(uint32_t mask, unsigned n, uint8_t pos[CHMAP_MAXCH]);
/* Vorbis I channel order (1 mono, 3 L C R, 4 FL FR RL RR, 5 FL C FR RL RR, 6 +LFE, 7 FL C FR SL SR RC LFE,
 * 8 FL C FR SL SR RL RR LFE) */
void     chmap_vorbis(unsigned n, uint8_t pos[CHMAP_MAXCH]);
/* gain matrix g[out channel][source channel] for an output whose speaker roles (mixer SPK_* order:
 * FL FR LFE FC RL RR RLC RRC) sit on channels role_ch[] (-1 = none; FL == FR = mono output) */
void     chmap_matrix(const uint8_t *pos, unsigned ns, const int8_t role_ch[CHMAP_MAXCH], unsigned onch,
                      float g[CHMAP_MAXCH][CHMAP_MAXCH]);
/* the stereo downmix of n interleaved s16 frames (sfx loader, stereo-only callers) */
void     chmap_to_stereo(const int16_t *in, uint32_t frames, const uint8_t *pos, unsigned ns, int16_t *out);
#endif
