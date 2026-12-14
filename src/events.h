/* events.h - v1.0 event queue (end of track, loops, cues) for cutscene sync.
 * Producers: audio thread (chip bus), monitor thread (songs/stream), command
 * thread. Consumers: EVENTS poll on any link (CoCo polls; socket clients too).
 * Optional "doorbell": a GPIO line (e.g. RS-232 CD on the Zero 2 W carrier)
 * is asserted while events are pending. */
#ifndef EVENTS_H
#define EVENTS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {
    EV_NONE = 0,
    EV_CHIP_END = 0x01,   /* a=tune lo, b=tune hi, c=subtune */
    EV_CHIP_LOOP = 0x02,  /* a=tune lo, b=tune hi, c=loop count (wraps) */
    EV_SONG_END = 0x03,   /* a=song */
    EV_SONG_LOOP = 0x04,  /* a=song */
    EV_STREAM_END = 0x05, /* a=track lo, b=track hi */
    EV_CUE = 0x06,        /* a=cue id, b=bus */
    EV_VOICE_END = 0x07,  /* a=voice, b=sfx (only voices started with notify flag) */
    EV_LOAD_FAIL = 0x08,  /* a=bus, b=number lo, c=number hi */
    EV_OVERFLOW = 0x7F    /* events were lost (queue full) */
};
#define EV_QUEUE 32
typedef struct { uint8_t type, a, b, c; } avb_event_t;
void     ev_init(void);
void     ev_post(uint8_t type, uint8_t a, uint8_t b, uint8_t c);
unsigned ev_take(avb_event_t *out, unsigned max);   /* removes up to max events */
unsigned ev_pending(void);
void     ev_clear(void);
void     ev_set_mask(uint16_t mask);   /* bit (type-1) enables a type; default all */
uint16_t ev_mask(void);
/* doorbell: called with 1 when queue becomes non-empty, 0 when emptied */
typedef void (*ev_bell_fn)(int on);
void     ev_set_bell(ev_bell_fn fn);
#ifdef __cplusplus
}
#endif
#endif
