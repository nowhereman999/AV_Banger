/* aac.h - AAC music files for the streamed music player: .m4a/.mp4 (own small MP4 demuxer) and raw
 * ADTS .aac, decoded by the vendored FAAD2 (src/vendor/faad2, GPL-2.0-or-later; "Code from FAAD2 is
 * copyright (c) Nero AG, www.nero.com"). AAC-LC, HE-AAC (SBR) and HE-AACv2 (PS), 1-8 channels.
 * Built with make AAC=0 the decoder is left out: aac_open() then fails with a log line and the
 * file is skipped like any unreadable track. Portable core, stdio only. GPL-2.0-or-later. */
#ifndef AAC_H
#define AAC_H
#include <stdint.h>
#include <stdio.h>
typedef struct aac_s aac_t;
int       aac_available(void);                      /* 1 when the decoder is built in */
/* f stays owned by the caller (it must stay open until aac_close). err gets a reason on failure. */
aac_t    *aac_open(FILE *f, char *err, unsigned errsz);
unsigned  aac_channels(const aac_t *a);             /* 1-8 (mono HE-AACv2 with PS reports 2) */
unsigned  aac_rate(const aac_t *a);                 /* output rate (SBR: the doubled rate) */
const uint8_t *aac_pos(const aac_t *a);             /* chmap.h CP_* per channel */
const char *aac_container(const aac_t *a);          /* "m4a" or "adts" */
uint64_t  aac_length(const aac_t *a);               /* frames of real audio, 0 = unknown (ADTS) */
/* up to max frames of interleaved s16 with aac_channels() channels; 0 = end of the file */
uint32_t  aac_read(aac_t *a, int16_t *out, uint32_t max);
/* go to frame f of the real audio (encoder priming already removed); 0 = the start, exactly as a
 * fresh open (so a loop restarts bit-identically). returns 0 ok */
int       aac_seek(aac_t *a, uint64_t f);
void      aac_close(aac_t *a);
#endif
