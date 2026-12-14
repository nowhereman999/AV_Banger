/* alsa_out.h - Linux audio output (Circle: replace with CPWMSoundBaseDevice / I2S) */
#ifndef ALSA_OUT_H
#define ALSA_OUT_H
#include <stdint.h>
int      alsa_open(const char *dev, unsigned *rate, unsigned *period, unsigned periods);
int      alsa_write(const int16_t *buf, unsigned frames);
unsigned alsa_xruns(void);
void     alsa_close(void);
#endif
