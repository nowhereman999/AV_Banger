/* GPL-2.0-or-later */
#ifndef AVB_PLAY_H
#define AVB_PLAY_H
#include <stdint.h>
typedef void (*play_emit)(unsigned status,unsigned a,unsigned b);
int play_submit(const uint8_t *data,unsigned n);
void play_reset(void);
unsigned play_step(unsigned frames,unsigned rate,play_emit emit);
#endif
