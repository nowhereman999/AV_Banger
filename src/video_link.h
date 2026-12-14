/* Shared by the daemon and renderer. SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVB_VIDEO_LINK_H
#define AVB_VIDEO_LINK_H
#include <stdint.h>
#include <stdatomic.h>

#define AVBV_CAPACITY 65536u
#define AVBV_MAX_COMMAND 257u   /* 41 FF + 255 payload bytes */
typedef struct {
    char magic[4];
    uint32_t version, capacity;
    _Atomic uint32_t head, tail, drops, producer_ms, consumer_ms;
    uint8_t bytes[AVBV_CAPACITY];
    _Atomic uint32_t status_seq;
    _Atomic uint8_t status[14], sprites[256][7];
    _Atomic uint32_t event_head, event_tail;
    uint8_t events[256][4];
    /* 1.4 sprite questions (CAPS2 0200, appended: older renderers still attach and never answer).
     * The daemon sends `41 06 A0 seq kind n pH pL` down the ring; the renderer works it out in
     * order with the other commands, writes four signed big-endian words to answer[] and then
     * stores seq in answer_seq. */
    _Atomic uint32_t answer_seq;
    _Atomic uint8_t answer[8];
    _Atomic uint32_t serial_ready; /* 0 starting, 1 waiting, 2 USB/explicit, 3 GPIO fallback */
    _Atomic uint32_t display_epoch; /* completed HDMI modeset; audio reopens afterwards */
    _Atomic uint32_t hdmi_channels; /* successfully opened HDMI output, zero if absent */
    /* Movie playback status & lock-free 44.1 kHz stereo S16 PCM ring (avbvideo -> avbangerd). */
#define AVBV_MOVIE_PCM_FRAMES 16384u
    _Atomic uint32_t movie_state, movie_num, movie_pos_ms, movie_dur_ms;
    _Atomic uint32_t movie_pcm_head, movie_pcm_tail;
    int16_t movie_pcm[AVBV_MOVIE_PCM_FRAMES * 2];
} avbv_shared;

int avbv_start(const char *name);
int avbv_alive(uint32_t now);
int avbv_try_send(uint32_t now, uint8_t opcode, const uint8_t *args, unsigned count);
void avbv_send(uint32_t now, uint8_t opcode, const uint8_t *args, unsigned count);
unsigned avbv_query(uint32_t now, uint8_t query, uint8_t sprite, uint8_t *reply);
/* Sprite question (kind 0 WHERE, 1 HIT pair, 2 HIT any, 3 HITTILE, 4 TILEAT; see VIDEO.md). Blocks up to
 * timeout_ms for the renderer. 1 = answered (out = 8 bytes, four signed big-endian words); 0 = no renderer
 * or no answer in time (out = 80 00 00 00 00 00 00 00, word 0 = -32768). */
#define AVBV_ASK_KIND_MAX 4   /* sprite questions (frame 13) */
#define AVBV_ASK_GRAB 5       /* REV-7 GRAB: the renderer saves a PNG (frame 1B); not reachable through frame 13 */
#define AVBV_ASK_GET  6       /* GET status after 41 len 86 (CAPS3 0100, frame 31); not reachable through frame 13 */
int avbv_ask(uint32_t now, uint8_t kind, uint8_t sprite, uint16_t param, uint8_t out[8], unsigned timeout_ms);
void avbv_heartbeat(uint32_t now);
void avbv_serial_ready(unsigned state);
uint32_t avbv_display_epoch(void);
void avbv_hdmi_channels(unsigned channels);
int avbv_maintain(uint32_t now);   /* 1 = ring re-published after its name was removed */
int avbv_event(uint8_t out[4]);
unsigned avbv_drops(void);
void avbv_movie_stat(uint8_t out[8]);
void avbv_movie_set_vol(uint8_t vol);
void avbv_movie_mix(int32_t *acc, uint32_t frames);
#endif
