#ifndef VLC_SONG_ENGINE_H
#define VLC_SONG_ENGINE_H
#include "midi_schedule.h"
#include <stddef.h>
#include <stdint.h>
typedef struct vlc_song_engine vlc_song_engine_t;
/* The schedule must outlive the renderer. Creation/destruction are worker-only. */
vlc_song_engine_t *vlc_song_engine_new(const midi_schedule_t *,const char *bank,
                                     unsigned output_rate,char *err,size_t cap);
/* Worker may split voices across cores. Reduction order may differ by rounding. */
vlc_song_engine_t *vlc_song_engine_new_parallel(const midi_schedule_t *,const char *bank,
                                     unsigned output_rate,unsigned cores,char *err,size_t cap);
void vlc_song_engine_delete(vlc_song_engine_t *);
size_t vlc_song_engine_read(vlc_song_engine_t *,float *stereo,size_t frames,unsigned tempo);
unsigned vlc_song_engine_voices(vlc_song_engine_t *);
uint64_t vlc_song_engine_frames(vlc_song_engine_t *);
int vlc_song_engine_failed(vlc_song_engine_t *);
int vlc_song_engine_ended(vlc_song_engine_t *);
/* Peak guard statistics since creation: the loudest synth sample before the guard (1.0 = 0 dBFS),
 * the deepest guard gain (1 = never acted) and the output frames it turned down. bypass (tools
 * only, e.g. bankrender --raw): the guard passes samples through unchanged (same 88-frame delay). */
void vlc_song_engine_guard_stats(vlc_song_engine_t *,float *raw_peak,float *min_gain,uint64_t *guarded);
void vlc_song_engine_guard_bypass(vlc_song_engine_t *,int on);
float vlc_song_engine_guard_step(vlc_song_engine_t *);   /* largest frame-to-frame guard gain change */
/* 1.4 seek. A chase is the channel state at a source frame (44.1 kHz song time; tempo events are
 * already in the schedule): per channel the bank + program, every controller's last value, RPNs
 * (pitch-bend range, tuning), pitch bend and channel pressure, and the notes held across that point
 * (restarted with their velocity, except on the drum channel 10). chase_new: worker only (allocates).
 * engine_seek: the thread that renders (or with the render lock held): all voices off (system reset),
 * the chase sent, the schedule continues at the frame. No allocation, a few hundred synth calls. */
typedef struct vlc_song_chase vlc_song_chase_t;
vlc_song_chase_t *vlc_song_chase_new(const midi_schedule_t *, uint64_t frame);
void vlc_song_chase_free(vlc_song_chase_t *);
unsigned vlc_song_chase_events(const vlc_song_chase_t *);       /* how many synth events it sends */
unsigned vlc_song_chase_notes(const vlc_song_chase_t *);        /* of which notes restarted */
/* test hook: the chase's events in order (status a b), *n of them */
const uint8_t *vlc_song_chase_list(const vlc_song_chase_t *, unsigned *n);
void vlc_song_engine_seek(vlc_song_engine_t *, const vlc_song_chase_t *);
uint64_t vlc_song_engine_source_frame(vlc_song_engine_t *);   /* song position, 44.1 kHz frames */
/* Live renderer with the identical calibrated profile and render-boundary
 * semantics. new/delete: worker only (bank load). All other calls: one thread
 * (the audio thread). Events take effect at the start of the next read(). */
typedef struct vlc_live_engine vlc_live_engine_t;
vlc_live_engine_t *vlc_live_engine_new(const char *bank,unsigned output_rate,size_t max_events,
                                     char *err,size_t cap);
void vlc_live_engine_delete(vlc_live_engine_t *);
int vlc_live_engine_event(vlc_live_engine_t *,uint8_t status,uint8_t a,uint8_t b);
void vlc_live_engine_panic(vlc_live_engine_t *);  /* drop pending; sounds off + reset ctrl, 16 ch */
void vlc_live_engine_reset(vlc_live_engine_t *);  /* drop pending; in-place system reset */
size_t vlc_live_engine_read(vlc_live_engine_t *,float *stereo,size_t frames);
unsigned vlc_live_engine_voices(vlc_live_engine_t *);
uint64_t vlc_live_engine_frames(vlc_live_engine_t *);
int vlc_live_engine_failed(vlc_live_engine_t *);
/* The calibrated profile's FluidSynth settings at a given synth.gain (fluid_settings_t *): 0 ok. */
int vlc_profile_settings(void *settings,double gain);
#endif
