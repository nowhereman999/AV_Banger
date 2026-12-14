/* Calibrated VLC-compatible file player, independent of the live MIDI synth.
 * Loading, synthesis and cleanup run in a worker; song_render_add only consumes PCM.
 * Queue is bounded (~1.49 s at 44.1 kHz), initially primed to 250 ms.
 * Stop/pause/volume/fades apply on consumption; tempo changes affect new PCM.
 */
#ifndef SONG_H
#define SONG_H
#include <stdint.h>
enum { SONG_STOP=0, SONG_PLAY=1, SONG_PAUSE=2, SONG_LOADING=3 };
enum { SONG_GM=0, SONG_GS=1, SONG_XG=2 };
void song_init(const char *dir,const char *gm_bank,const char *song_bank,int keep_both);
void song_shutdown(void); /* call after audio thread has joined */
int song_play(unsigned n,int loop);
/* 1.4 start position / seek (BASIC SONG n,pos / LOOP n,pos / SEEK 2,pos; short 26/27). mode as music.h:
 * 0 = ms, 1 = hundredths of a percent of the song's length. Song time (tempo changes in the file are
 * included; the SONG tempo % only changes how fast it plays). Seeks are prepared in the song worker and
 * applied outside the queue lock (channel state chased, voices reset, held notes restarted).
 * At / past the end: a looping song wraps, any other song stops (a start position there: not started). */
int song_play_at(unsigned n,int loop,uint32_t val,int mode);
int song_seek(uint32_t val,int mode);       /* -1 = no song */
uint32_t song_now_ms(void);                 /* position in the song (0 when stopped) */
uint32_t song_total_ms(void);               /* length of the song playing, 0 = none / loading */
void song_stop(unsigned fade_tenths);
/* Bank switch (sfbank.c): the song stops at once and its engines are deleted (they hold the old bank);
 * songs started after this use PATH. */
void song_set_bank(const char *path);
/* v0.5: fade the current song out over t/10 s, then start n (loaded during the fade) */
int song_switch(unsigned n,int loop,unsigned fade_tenths);
void song_pause(void);void song_resume(void);
void song_set_vol(uint8_t v);uint8_t song_vol(void);
void song_set_tempo(uint8_t percent);uint8_t song_tempo(void);
int song_state(void);unsigned song_num(void);int song_type(void);int song_loop(void);
unsigned song_count(void);int song_font_ready(void);int song_type_of_file(const char *path);
void song_render_add(int32_t *acc,uint32_t frames,float midi_bus_gain);
int song_buffer_ready(uint32_t frames); /* offline tools only: is a read ready without starvation? */
unsigned song_buffer_underruns(void); /* PCM worker starvation, separate from ALSA XRUNs */
unsigned song_active_voices(void);uint16_t song_peak(void);
uint64_t song_rendered_frames(void); /* actual output frames in current loop */
uint64_t song_loop_count(void);
/* Retained source compatibility; live MIDI no longer shares song channels. */
int song_live_font(void);
void song_render_hook(uint32_t);void song_render_lock(void);void song_render_unlock(void);
#endif
