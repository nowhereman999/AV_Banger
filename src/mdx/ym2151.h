/* ym2151.h - replacement for mdxmini's ym2151.h (AV_Banger, GPL-2.0-or-later).
 * mdxmini 2.0.0 bundles an older copy of Jarek Burczynski's YM2151 core without any licence
 * notice. AV_Banger does not compile that copy: these functions are provided by
 * src/mdx/ym2151.cpp using ymfm.
 * The typedefs below keep mdxmini's other sources compiling unchanged. */
#ifndef _H_YM2151_
#define _H_YM2151_

typedef unsigned char UINT8;
typedef char INT8;
typedef short INT16;
typedef unsigned short UINT16;
typedef unsigned int UINT32;
typedef int INT32;
typedef UINT32 offs_t;
typedef UINT32 data_t;

#define SAMPLE_BITS 16
typedef INT16 SAMP;            /* mdxmini mixes 16-bit signed OPM output */

void *YM2151Init(int index, int clock, int rate);
void YM2151Shutdown(void *chip);
void YM2151ResetChip(void *chip);
void YM2151UpdateOne(void *chip, SAMP **buffers, int length);
void YM2151WriteReg(void *chip, int r, int v);
int YM2151ReadStatus(void *chip);

#endif /*_H_YM2151_*/
