/* Nonblocking producer. The daemon serializes protocol dispatch across its inputs.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "video_link.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifndef __APPLE__
#include <sys/socket.h>
#include <sys/un.h>
#endif

_Static_assert(ATOMIC_INT_LOCK_FREE == 2 && ATOMIC_CHAR_LOCK_FREE == 2,
               "video transport needs lock-free process-shared atomics");
static avbv_shared *_Atomic link_state;
static avbv_shared *retired;      /* previous ring, kept mapped one cycle for stale readers */
static const char *link_name;
static int link_fd = -1;
static uint32_t link_checked;

static void unlink_video(void)
{
    shm_unlink(link_name);
}

/* Create, lock, size and initialise the named ring. Returns the mapping and its fd. */
static avbv_shared *create_ring(const char *name, int *out_fd)
{
#ifdef __APPLE__
    /* Darwin shm descriptors do not support flock. Exclusive creation gives
     * test/desktop producers single ownership; stale names fail closed. */
    int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
#else
    int fd = shm_open(name, O_RDWR | O_CREAT, 0600);
#endif
    if (fd < 0) return NULL;
#ifndef __APPLE__
    if (flock(fd, LOCK_EX | LOCK_NB)) { close(fd); return NULL; }
#endif
    if (ftruncate(fd, sizeof(avbv_shared))) {
        shm_unlink(name);
        close(fd);
        return NULL;
    }
    avbv_shared *s = mmap(NULL, sizeof *s, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (s == MAP_FAILED) { shm_unlink(name); close(fd); return NULL; }
    memset(s, 0, sizeof *s);
    s->capacity = AVBV_CAPACITY;
    s->version = 1;
    memcpy(s->magic, "AVB1", 4);
    *out_fd = fd;
    return s;
}

int avbv_start(const char *name)
{
    if (!strcmp(name, "off")) return 0;
    if (!strcmp(name, "on")) name = "/avbvideo";
    if (*name != '/' || !name[1] || strchr(name+1, '/')) { errno = EINVAL; return -1; }
    int fd;
    avbv_shared *s = create_ring(name, &fd);
    if (!s) return -1;
    link_state = s;
    link_fd = fd;
    link_name = name;
    atexit(unlink_video);
    return 0; /* hold fd and its producer lock until exit */
}

/* systemd-logind's default RemoveIPC=yes deletes every POSIX shm object owned by a
 * regular user when that user's last login session ends, even while a system service
 * running as that user still has it open. The daemon keeps its mapping, but a renderer
 * that (re)starts afterwards finds no /avbvideo and never attaches (CAPS2 0002 clear).
 * Once a second, notice that our name is gone and publish a fresh ring under it. A
 * renderer still attached to the old ring sees its producer heartbeat stop, detaches
 * after 2 s and reattaches to the new one. Callers must exclude avbv_send/avbv_query
 * (the daemon calls this from its monitor thread with the command lock held). */
int avbv_maintain(uint32_t now)
{
    if (!link_state || link_fd < 0 || now - link_checked < 1000) return 0;
    link_checked = now;
    struct stat st;
    if (fstat(link_fd, &st) || st.st_nlink) return 0;
    int fd;
    avbv_shared *s = create_ring(link_name, &fd);
    if (!s) return -1;
    avbv_shared *old = link_state;
    atomic_fetch_add(&s->drops, atomic_load(&old->drops));
    link_state = s;
    if (retired) munmap(retired, sizeof *retired);
    retired = old;
    close(link_fd);
    link_fd = fd;
    return 1;
}

int avbv_alive(uint32_t now)
{
    avbv_shared *s = link_state;
    if (!s) return 0;
    uint32_t stamp = atomic_load(&s->consumer_ms);
    return stamp && (now-stamp <= 500 || stamp-now <= 50);
}

/* Startup-only request to the fixed, root-owned console helper. Never wait on
 * systemctl in the serial/audio path. Isolated test rings and macOS do nothing.
 * A CAPS2 client retries readiness while the renderer starts (up to ~5 seconds). */
static void request_display(uint32_t now)
{
#ifndef __APPLE__
    static uint32_t last;
    static int sent;
    if (!link_state || !link_name || strcmp(link_name, "/avbvideo")) return;
    if (sent && now-last < 1000) return;
    sent = 1; last = now;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    memcpy(a.sun_path, "/run/avb-display/request.sock", sizeof "/run/avb-display/request.sock");
    (void)sendto(fd, "G", 1, MSG_DONTWAIT | MSG_NOSIGNAL,
                 (struct sockaddr *)&a, sizeof a);
    close(fd);
#else
    (void)now;
#endif
}

int avbv_try_send(uint32_t now, uint8_t opcode, const uint8_t *args, unsigned count)
{
    avbv_shared *s = link_state;
    if (!s || count >= AVBV_MAX_COMMAND) return 0;
    if (opcode == 0x40 && count == 1 && args[0] == 0) request_display(now);
    uint32_t pos = atomic_load_explicit(&s->head, memory_order_relaxed);
    uint32_t used = pos - atomic_load_explicit(&s->tail, memory_order_acquire);
    unsigned len = count + 1;
    /* Six byte header: LE timestamp and LE u16 wire length (257 is legal). */
    if (used > AVBV_CAPACITY || len+6 > AVBV_CAPACITY-used) {
        atomic_fetch_add(&s->drops, 1);
        return 0;
    }
    for (unsigned i=0; i<4; ++i) s->bytes[pos++ % AVBV_CAPACITY] = now >> (8*i);
    s->bytes[pos++ % AVBV_CAPACITY] = len;
    s->bytes[pos++ % AVBV_CAPACITY] = len >> 8;
    s->bytes[pos++ % AVBV_CAPACITY] = opcode;
    for (unsigned i=0; i<count; ++i) s->bytes[pos++ % AVBV_CAPACITY] = args[i];
    atomic_store_explicit(&s->head, pos, memory_order_release);
    return 1;
}
void avbv_send(uint32_t now, uint8_t opcode, const uint8_t *args, unsigned count)
{ (void)avbv_try_send(now, opcode, args, count); }

unsigned avbv_drops(void) { return link_state ? atomic_load(&link_state->drops) : 0; }

unsigned avbv_query(uint32_t now, uint8_t query, uint8_t sprite, uint8_t *out)
{
    avbv_shared *s = link_state;
    unsigned n = query == 13 ? 2 : query == 14 ? 14 : 7;
    memset(out, 0, n);
    if (!s) return n;
    if (query == 13) request_display(now);
    uint32_t stamp = atomic_load(&s->consumer_ms);
    unsigned seq = atomic_load(&s->status_seq);
    if (stamp && (now-stamp <= 500 || stamp-now <= 50) && !(seq & 1)) {
        if (query == 13) out[1] = s->status[0] == 2 ? 2 : 0;
        else for (unsigned i=0; i<n; ++i)
            out[i] = query == 14 ? s->status[i] : s->sprites[sprite][i];
        if (atomic_load(&s->status_seq) != seq) memset(out, 0, n);
    }
    if (query == 13) out[1] |= 1;
    if (query == 14) {
        unsigned dropped = avbv_drops();
        out[9] = dropped >> 8;
        out[10] = dropped;
    }
    return n;
}

static uint32_t mono_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000);
}

int avbv_ask(uint32_t now, uint8_t kind, uint8_t sprite, uint16_t param, uint8_t out[8], unsigned timeout_ms)
{
    static uint8_t seq;
    avbv_shared *s = link_state;
    memset(out, 0, 8); out[0] = 0x80;
    if (!s) return 0;
    uint32_t stamp = atomic_load(&s->consumer_ms);
    if (!stamp || !(now-stamp <= 500 || stamp-now <= 50)) return 0;   /* no renderer attached */
    if (++seq == 0) seq = 1;
    uint8_t cmd[7] = { 6, 0xA0, seq, kind, sprite, (uint8_t)(param >> 8), (uint8_t)param };
    uint32_t drops = atomic_load(&s->drops);
    avbv_send(now, 0x41, cmd, sizeof cmd);
    if (atomic_load(&s->drops) != drops) return 0;
    uint32_t t0 = mono_ms();
    for (;;) {
        if (atomic_load_explicit(&s->answer_seq, memory_order_acquire) == seq) {
            for (unsigned i = 0; i < 8; ++i) out[i] = atomic_load(&s->answer[i]);
            if (atomic_load(&s->answer_seq) == seq) return 1;
        }
        if (mono_ms() - t0 >= timeout_ms) break;
        usleep(500);
    }
    memset(out, 0, 8); out[0] = 0x80;
    return 0;
}

int avbv_event(uint8_t out[4])
{
    avbv_shared *s = link_state;
    if (!s) return 0;
    uint32_t tail = atomic_load_explicit(&s->event_tail, memory_order_relaxed);
    if (tail == atomic_load_explicit(&s->event_head, memory_order_acquire)) return 0;
    memcpy(out, s->events[tail % 256], 4);
    atomic_store_explicit(&s->event_tail, tail+1, memory_order_release);
    return 1;
}

void avbv_heartbeat(uint32_t now)
{
    if (link_state) atomic_store(&link_state->producer_ms, now);
}

void avbv_serial_ready(unsigned state)
{ if (link_state) atomic_store(&link_state->serial_ready,state); }

uint32_t avbv_display_epoch(void)
{
    avbv_shared *s=atomic_load(&link_state);
    return s?atomic_load(&s->display_epoch):0;
}

void avbv_hdmi_channels(unsigned channels)
{
    avbv_shared *s=atomic_load(&link_state);
    if(s) atomic_store(&s->hdmi_channels,channels);
}

static _Atomic uint32_t movie_vol = 255;

void avbv_movie_set_vol(uint8_t vol)
{
    atomic_store(&movie_vol, vol);
}

static void put16(uint8_t *p, uint32_t v)
{
    if (v > 32767u) v = 32767u;
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

void avbv_movie_stat(uint8_t out[8])
{
    memset(out, 0, 8);
    avbv_shared *s = atomic_load(&link_state);
    if (!s) return;
    put16(out + 0, atomic_load(&s->movie_state));
    put16(out + 2, atomic_load(&s->movie_num));
    put16(out + 4, atomic_load(&s->movie_pos_ms) / 1000u);
    put16(out + 6, atomic_load(&s->movie_dur_ms) / 1000u);
}

void avbv_movie_mix(int32_t *acc, uint32_t frames)
{
    avbv_shared *s = atomic_load(&link_state);
    if (!s || !frames) return;
    uint32_t tail = atomic_load_explicit(&s->movie_pcm_tail, memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&s->movie_pcm_head, memory_order_acquire);
    uint32_t avail = head - tail;
    if (!avail) return;
    if (avail > AVBV_MOVIE_PCM_FRAMES) {
        tail = head - AVBV_MOVIE_PCM_FRAMES;
        avail = AVBV_MOVIE_PCM_FRAMES;
    }
    uint32_t n = frames < avail ? frames : avail;
    uint32_t v = atomic_load(&movie_vol);
    int32_t gain = (int32_t)(v + (v >> 7));
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t idx = (tail + i) % AVBV_MOVIE_PCM_FRAMES;
        acc[2 * i]     += ((int32_t)s->movie_pcm[2 * idx]     * gain) >> 8;
        acc[2 * i + 1] += ((int32_t)s->movie_pcm[2 * idx + 1] * gain) >> 8;
    }
    atomic_store_explicit(&s->movie_pcm_tail, tail + n, memory_order_release);
}
