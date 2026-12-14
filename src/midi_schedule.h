#ifndef MIDI_SCHEDULE_H
#define MIDI_SCHEDULE_H

#include <stddef.h>
#include <stdint.h>

#define MIDI_SCHEDULE_SAMPLE_RATE 44100u

/* Apply the channel message first, THEN render frames. status==0 means render
 * only. Channel events with zero frames are intentional and must be applied.
 * pts_us is the demux timestamp; frame_offset is the actual event application
 * point in PCM output. These differ because VLC applies events before render.
 * Both exclude VLC's one-microsecond timestamp origin. */
typedef struct {
    uint64_t pts_us;
    uint64_t frame_offset;
    uint32_t frames;
    uint8_t status, data1, data2;
} midi_action_t;

typedef struct {
    midi_action_t *actions;
    size_t count;
    uint64_t total_frames, duration_us;
    uint32_t channel_events, tempo_events, sysex_dropped;
    uint16_t format, tracks, ppqn;
} midi_schedule_t;

/* Returns 0 on success, -1 with an explanatory error on failure. Load replaces
 * the supplied structure with a new result; free an existing result first.
 * Supports SMF0/1 and RIFF RMID. Rejects SMF2 and SMPTE division, as VLC does.
 * Defensive limits: 64MiB input, 1M parsed events, 2M render actions. */
int midi_schedule_load(const char *path, midi_schedule_t *out,
                       char *error, size_t error_size);
void midi_schedule_free(midi_schedule_t *schedule);

#endif
