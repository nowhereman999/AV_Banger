/* wav.h - minimal RIFF/WAVE PCM reader (8/16/24-bit, 1-8 channels; WAVE_FORMAT_EXTENSIBLE channel mask) */
#ifndef WAV_H
#define WAV_H
#include <stdio.h>
#include <stdint.h>
typedef struct { uint32_t rate; int ch, bits; uint32_t data_bytes, data_left; long data_off; uint32_t chmask; } wav_info_t;
int  wav_open(FILE *f, wav_info_t *w);                    /* 0 ok; leaves file at data */
uint32_t wav_read(FILE *f, wav_info_t *w, int16_t *dst, uint32_t frames); /* s16 stereo (3-8 ch: downmixed) */
uint32_t wav_read_n(FILE *f, wav_info_t *w, int16_t *dst, uint32_t frames); /* s16, w->ch channels */
int  wav_rewind(FILE *f, wav_info_t *w);
/* load whole file resampled to rate; returns malloc'd s16 stereo, *frames set */
int16_t *wav_load_resampled(const char *path, uint32_t rate, uint32_t *frames);
#endif
