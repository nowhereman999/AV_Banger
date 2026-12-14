/* Independent implementation of the observable scheduling behavior of VLC
 * 3.0.24 commit 6de05adcba: modules/demux/smf.c, src/misc/mtime.c and
 * modules/codec/audiotoolbox_midi.c. In particular, event-before-render is
 * deliberate. No Apple synthesizer implementation is included here. */
#include "midi_schedule.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INPUT_LIMIT (64u * 1024u * 1024u)
#define EVENT_LIMIT 1000000u
#define ACTION_LIMIT 2000000u

typedef struct {
    uint64_t tick;
    uint32_t order, value;
    uint16_t track;
    uint8_t status, d1, d2, meta, ends_sysex;
} event_t;
typedef struct {
    event_t *items;
    size_t count, capacity;
} event_list_t;
typedef struct { uint64_t us, remainder, numerator, denominator; } stamp_t;
typedef struct {
    midi_schedule_t *out;
    size_t capacity;
    stamp_t audio;
    int sysex;
    char *error;
    size_t error_size;
} builder_t;

static int fail(char *error, size_t size, const char *format, ...) {
    if (error && size) {
        va_list ap; va_start(ap, format);
        vsnprintf(error, size, format, ap); va_end(ap);
    }
    return -1;
}
static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}
static uint32_t le32(const uint8_t *p) {
    return ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[1] << 8) | p[0];
}
static int vlq(const uint8_t **cursor, const uint8_t *end, uint32_t *value) {
    uint32_t v = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (*cursor == end) return -1;
        unsigned byte = *(*cursor)++;
        v = (v << 7) | (byte & 127u);
        if (!(byte & 128u)) { *value = v; return 0; }
    }
    return -1;
}
static int add_event(event_list_t *list, event_t item) {
    if (list->count >= EVENT_LIMIT) return -1;
    if (list->count == list->capacity) {
        size_t n = list->capacity ? list->capacity * 2 : 1024;
        if (n > EVENT_LIMIT) n = EVENT_LIMIT;
        void *p = realloc(list->items, n * sizeof(*list->items));
        if (!p) return -1;
        list->items = p; list->capacity = n;
    }
    list->items[list->count++] = item;
    return 0;
}
static int parse_track(const uint8_t *p, const uint8_t *end, unsigned track,
                       event_list_t *list, char *error, size_t error_size) {
    uint64_t tick = 0;
    uint32_t sequence = 0;
    uint8_t running = 0;
    while (p < end) {
        uint32_t delta;
        if (vlq(&p, end, &delta) || p == end)
            return fail(error, error_size, "Track %u: truncated/invalid delta", track);
        tick += delta;
        event_t event = {0};
        event.tick = tick; event.track = (uint16_t)track; event.order = sequence++;
        unsigned status = *p;
        if (status & 128u) ++p;
        else {
            if (running < 0x80 || running >= 0xF0)
                return fail(error, error_size, "Track %u: invalid running status", track);
            status = running;
        }
        event.status = (uint8_t)status;
        if (status == 0xFF) {
            uint32_t length;
            if (p == end) return fail(error, error_size, "Track %u: missing meta type", track);
            event.meta = *p++;
            if (vlq(&p, end, &length) || (size_t)(end - p) < length)
                return fail(error, error_size, "Track %u: truncated meta event", track);
            if ((event.meta == 0x51 && length != 3) ||
                (event.meta == 0x54 && length != 5) ||
                (event.meta == 0x58 && length != 4))
                return fail(error, error_size, "Track %u: invalid meta event length", track);
            if (event.meta == 0x51)
                event.value = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
            p += length;
            if (event.meta == 0x2F && (length != 0 || p != end))
                return fail(error, error_size, "Track %u: misplaced end-of-track", track);
            /* Like VLC, metadata does not clear channel running status. */
        } else if (status == 0xF0 || status == 0xF7) {
            uint32_t length;
            if (vlq(&p, end, &length) || (size_t)(end - p) < length)
                return fail(error, error_size, "Track %u: truncated SysEx event", track);
            event.ends_sysex = length ? p[length - 1] == 0xF7 : status == 0xF7;
            p += length; running = 0;
        } else {
            unsigned n = 0;
            if (status < 0xF0) n = (status >> 4 == 0xC || status >> 4 == 0xD) ? 1 : 2;
            else if (status == 0xF1 || status == 0xF3) n = 1;
            else if (status == 0xF2) n = 2;
            if ((size_t)(end - p) < n)
                return fail(error, error_size, "Track %u: truncated MIDI message", track);
            if (n > 0) event.d1 = *p++;
            if (n > 1) event.d2 = *p++;
            if (event.d1 > 127 || event.d2 > 127)
                return fail(error, error_size, "Track %u: invalid MIDI data byte", track);
            if (status < 0xF8) running = status < 0xF0 ? (uint8_t)status : 0;
        }
        if (add_event(list, event))
            return fail(error, error_size, "Too many MIDI events or out of memory");
    }
    return 0;
}
static int compare_events(const void *a, const void *b) {
    const event_t *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    if (x->track != y->track) return x->track < y->track ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}
static int advance(stamp_t *stamp, uint64_t count) {
    __uint128_t n = (__uint128_t)count * 1000000u * stamp->denominator + stamp->remainder;
    __uint128_t result = n / stamp->numerator;
    if (result > UINT64_MAX - stamp->us) return -1;
    stamp->us += (uint64_t)result;
    stamp->remainder = (uint64_t)(n % stamp->numerator);
    return 0;
}
static int append_action(builder_t *b, uint64_t pts, uint8_t status,
                         uint8_t d1, uint8_t d2) {
    if (!b->audio.us) b->audio.us = pts;
    if (pts < b->audio.us) return 0; /* VLC drops messages in the past. */
    uint64_t frames = (pts - b->audio.us) * 441u / 10000u;
    if (!status && !frames) return 0;
    midi_schedule_t *s = b->out;
    if (frames > UINT32_MAX || s->count >= ACTION_LIMIT)
        return fail(b->error, b->error_size, "MIDI schedule exceeds action/duration limit");
    if (s->count == b->capacity) {
        size_t n = b->capacity ? b->capacity * 2 : 4096;
        if (n > ACTION_LIMIT) n = ACTION_LIMIT;
        void *p = realloc(s->actions, n * sizeof(*s->actions));
        if (!p) return fail(b->error, b->error_size, "Out of memory for schedule");
        s->actions = p; b->capacity = n;
    }
    midi_action_t a = {0};
    a.pts_us = pts - 1; a.frame_offset = s->total_frames;
    a.frames = (uint32_t)frames; a.status = status; a.data1 = d1; a.data2 = d2;
    s->actions[s->count++] = a;
    s->total_frames += frames;
    if (advance(&b->audio, frames)) return fail(b->error, b->error_size, "Audio timestamp overflow");
    return 0;
}
static int decode_event(builder_t *b, const event_t *e, uint64_t pts) {
    if (e->status == 0xF0 || (b->sysex && e->status == 0xF7)) {
        b->sysex = !e->ends_sysex; b->out->sysex_dropped++;
        return 0;
    }
    b->sysex = 0;
    if (e->status >= 0x80 && e->status < 0xF0) {
        b->out->channel_events++;
        return append_action(b, pts, e->status, e->d1, e->d2);
    }
    return append_action(b, pts, 0, 0, 0);
}
static int build_schedule(const event_list_t *events, midi_schedule_t *out,
                          char *error, size_t error_size) {
    stamp_t pts = {1, 0, (uint64_t)out->ppqn * 2u, 1};
    builder_t builder = {0};
    builder.out = out; builder.audio.numerator = 44100; builder.audio.denominator = 1;
    builder.error = error; builder.error_size = error_size;
    uint64_t pulse = 0, render_tick = 1;
    size_t i = 0;
    while (i < events->count) {
        uint64_t current = events->items[i].tick;
        if (advance(&pts, current - pulse)) return fail(error, error_size, "MIDI timestamp overflow");
        pulse = current;
        /* Internal render tick comes before MIDI messages at the same time. */
        while (render_tick <= pts.us) {
            builder.sysex = 0; /* The decoder treats 0xF9 as unhandled. */
            if (append_action(&builder, render_tick, 0, 0, 0)) return -1;
            if (render_tick > UINT64_MAX - 10000u) return fail(error, error_size, "Tick overflow");
            render_tick += 10000u;
        }
        while (i < events->count && events->items[i].tick == current) {
            const event_t *e = &events->items[i++];
            if (e->status == 0xFF) {
                if (e->meta == 0x51) {
                    uint32_t bpm = 60000000u / (e->value ? e->value : 1u);
                    if (bpm < 20) bpm = 20;
                    if (bpm > 250) bpm = 250;
                    uint64_t numerator = (uint64_t)out->ppqn * bpm;
                    pts.remainder = (uint64_t)((__uint128_t)pts.remainder * numerator / pts.numerator);
                    pts.numerator = numerator; pts.denominator = 60;
                    out->tempo_events++;
                }
            } else if (decode_event(&builder, e, pts.us)) return -1;
        }
    }
    out->duration_us = pts.us - 1;
    return 0; /* No end-of-stream release tail, matching VLC. */
}

void midi_schedule_free(midi_schedule_t *s) {
    if (s) { free(s->actions); memset(s, 0, sizeof(*s)); }
}
int midi_schedule_load(const char *path, midi_schedule_t *out,
                       char *error, size_t error_size) {
    if (!out || !path) return fail(error, error_size, "Missing MIDI path or output");
    memset(out, 0, sizeof(*out));
    if (error && error_size) error[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return fail(error, error_size, "Cannot open MIDI file: %s", path);
    if (fseek(f, 0, SEEK_END)) { fclose(f); return fail(error, error_size, "Cannot seek MIDI file"); }
    long length = ftell(f);
    if (length < 14 || (unsigned long)length > INPUT_LIMIT) {
        fclose(f); return fail(error, error_size, "MIDI file too short or exceeds 64MiB limit");
    }
    rewind(f);
    uint8_t *bytes = malloc((size_t)length);
    if (!bytes) { fclose(f); return fail(error, error_size, "Out of memory reading MIDI"); }
    int result = -1;
    event_list_t events = {0};
    if (fread(bytes, 1, (size_t)length, f) != (size_t)length) {
        fclose(f); fail(error, error_size, "Cannot read MIDI file"); goto cleanup;
    }
    fclose(f);
    const uint8_t *p = bytes, *end = bytes + length;
    if (!memcmp(p, "RIFF", 4) && !memcmp(p + 8, "RMID", 4)) {
        uint32_t riff_length = le32(p + 4);
        if (riff_length < 4 || riff_length > (size_t)length - 8) {
            fail(error, error_size, "Truncated RIFF MIDI container"); goto cleanup;
        }
        const uint8_t *riff_end = p + 8 + riff_length;
        p += 12;
        int found = 0;
        while ((size_t)(riff_end - p) >= 8) {
            uint32_t n = le32(p + 4);
            const uint8_t *data = p + 8;
            if (n > (size_t)(riff_end - data)) break;
            if (!memcmp(p, "data", 4)) { p = data; end = data + n; found = 1; break; }
            size_t padded = (size_t)n + (n & 1u);
            if (padded > (size_t)(riff_end - data)) break;
            p = data + padded;
        }
        if (!found) { fail(error, error_size, "RIFF MIDI has no complete data chunk"); goto cleanup; }
    }
    if ((size_t)(end - p) < 14 || memcmp(p, "MThd", 4) || be32(p + 4) != 6) {
        fail(error, error_size, "Expected SMF MThd header with length 6"); goto cleanup;
    }
    out->format = be16(p + 8); out->tracks = be16(p + 10); out->ppqn = be16(p + 12);
    if (out->format > 1 || !out->tracks || (out->format == 0 && out->tracks != 1)) {
        fail(error, error_size, "Unsupported SMF format/track count (only formats 0 and 1)"); goto cleanup;
    }
    if (!out->ppqn || (out->ppqn & 0x8000u)) {
        fail(error, error_size, "Unsupported SMPTE division or zero PPQN"); goto cleanup;
    }
    p += 14;
    for (unsigned track = 0; track < out->tracks; ++track) {
        for (;;) {
            if ((size_t)(end - p) < 8) { fail(error, error_size, "Missing track %u", track); goto cleanup; }
            uint32_t n = be32(p + 4);
            const uint8_t *data = p + 8;
            if (n > (size_t)(end - data)) { fail(error, error_size, "Truncated SMF chunk"); goto cleanup; }
            int is_track = !memcmp(p, "MTrk", 4);
            p = data + n;
            if (!is_track) continue;
            if (parse_track(data, p, track, &events, error, error_size)) goto cleanup;
            break;
        }
    }
    qsort(events.items, events.count, sizeof(*events.items), compare_events);
    if (build_schedule(&events, out, error, error_size)) goto cleanup;
    result = 0;
cleanup:
    free(events.items); free(bytes);
    if (result) midi_schedule_free(out);
    return result;
}
