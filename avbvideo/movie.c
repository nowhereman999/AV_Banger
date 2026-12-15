/* Direct movie playback for avbvideo (FFmpeg -> SDL YUV420P + shm 44.1 kHz stereo PCM).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "media_limits.h"
#include "movie.h"
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifdef AVB_HAVE_MOVIE
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#endif

static int has_movie_ext(const char *name)
{
    static const char *const exts[] = {
        ".mp4", ".mkv", ".mov", ".avi", ".webm", ".m4v", ".mpg", ".mpeg", ".ogv", ".ts",
    };
    size_t L = strlen(name);
    for (unsigned i = 0; i < sizeof exts / sizeof exts[0]; ++i) {
        size_t e = strlen(exts[i]);
        if (L > e && !strcasecmp(name + L - e, exts[i])) return 1;
    }
    return 0;
}

int movie_find_file(const char *dir, unsigned num, char *out, size_t outsz)
{
    if (!dir || !*dir || !num || num > 9999 || !out || !outsz) return 0;
    DIR *dp = opendir(dir);
    if (!dp) return 0;
    char best[512] = { 0 };
    for (struct dirent *e; (e = readdir(dp)); ) {
        const char *s = e->d_name;
        if (s[0] == '.' || !isdigit((unsigned char)s[0])) continue;
        if (!has_movie_ext(s)) continue;
        char *end = NULL;
        unsigned long v = strtoul(s, &end, 10);
        if (!end || end == s || v != num) continue;
        if (*end != '.' && *end != '-' && *end != '_' && *end != ' ') continue;
        if (strlen(s) >= sizeof best) continue;
        if (!best[0] || strcmp(s, best) < 0) snprintf(best, sizeof best, "%s", s);
    }
    closedir(dp);
    if (!best[0]) return 0;
    int w = snprintf(out, outsz, "%s/%s", dir, best);
    return w > 0 && (size_t)w < outsz;
}

struct movie_player {
    char dir[PATH_MAX];
    avbv_shared *shm;
    int overlay;
#ifdef AVB_HAVE_MOVIE
    SDL_mutex *mx;
    SDL_cond *cv;
    SDL_Thread *thr;
    int quit;

    /* Command mailbox (main thread -> decoder thread) */
    unsigned cmd_gen;
    int req_play, req_stop, req_pause, req_seek, req_skip;
    unsigned req_num, req_loop, req_start_mode, req_start_val;
    unsigned req_seek_mode, req_seek_val;
    int32_t req_skip_ms;
    unsigned speed_pct;

    /* Shared state (decoder thread -> main thread) */
    int state; /* 0 stopped, 1 playing, 2 paused */
    unsigned num;
    uint32_t pos_ms, dur_ms;

    /* Double-buffered YUV420P frame for SDL_UpdateYUVTexture */
    int fw, fh;
    uint8_t *ybuf, *ubuf, *vbuf;
    unsigned frame_seq, drawn_seq;
    SDL_Texture *tex;
    int tex_w, tex_h;
#endif
};

#ifdef AVB_HAVE_MOVIE
static uint64_t mono_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000ULL + (uint64_t)t.tv_nsec / 1000ULL;
}

static void publish_stat(movie_player *m, uint32_t st, uint32_t num, uint32_t pos, uint32_t dur)
{
    avbv_shared *s = m->shm;
    if (!s) return;
    atomic_store(&s->movie_state, st);
    atomic_store(&s->movie_num, num);
    atomic_store(&s->movie_pos_ms, pos);
    atomic_store(&s->movie_dur_ms, dur);
}

static void clear_pcm_ring(movie_player *m)
{
    avbv_shared *s = m->shm;
    if (!s) return;
    uint32_t tail = atomic_load_explicit(&s->movie_pcm_tail, memory_order_acquire);
    atomic_store_explicit(&s->movie_pcm_head, tail, memory_order_release);
}

static void push_pcm(movie_player *m, const int16_t *pcm, uint32_t frames)
{
    avbv_shared *s = m->shm;
    if (!s || !frames) return;
    uint32_t off = 0;
    while (off < frames) {
        SDL_LockMutex(m->mx);
        int abort_now = m->quit || m->req_stop || m->req_play || m->req_seek || m->req_skip;
        SDL_UnlockMutex(m->mx);
        if (abort_now) return;

        uint32_t head = atomic_load_explicit(&s->movie_pcm_head, memory_order_relaxed);
        uint32_t tail = atomic_load_explicit(&s->movie_pcm_tail, memory_order_acquire);
        uint32_t used = head - tail;
        uint32_t cap = AVBV_MOVIE_PCM_FRAMES - 256u;
        if (used >= cap) {
            SDL_Delay(4);
            continue;
        }
        uint32_t room = cap - used;
        uint32_t n = (frames - off) < room ? (frames - off) : room;
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t idx = (head + i) % AVBV_MOVIE_PCM_FRAMES;
            s->movie_pcm[2 * idx]     = pcm[2 * (off + i)];
            s->movie_pcm[2 * idx + 1] = pcm[2 * (off + i) + 1];
        }
        atomic_store_explicit(&s->movie_pcm_head, head + n, memory_order_release);
        off += n;
    }
}

static void store_yuv_frame(movie_player *m, AVFrame *f, struct SwsContext **sws, int *sws_w, int *sws_h, int *sws_fmt)
{
    int w = f->width, h = f->height;
    if (!avb_movie_dimensions(w,h)) return;
    uint8_t *dst_data[4] = { NULL };
    int dst_linesize[4] = { w, ((w + 1) / 2), ((w + 1) / 2), 0 };

    SDL_LockMutex(m->mx);
    if (m->fw != w || m->fh != h || !m->ybuf || !m->ubuf || !m->vbuf) {
        free(m->ybuf); free(m->ubuf); free(m->vbuf);
        m->fw = w; m->fh = h;
        m->ybuf = malloc((size_t)w * (size_t)h);
        m->ubuf = malloc((size_t)(((w + 1) / 2)) * (size_t)(((h + 1) / 2)));
        m->vbuf = malloc((size_t)(((w + 1) / 2)) * (size_t)(((h + 1) / 2)));
    }
    if (!m->ybuf || !m->ubuf || !m->vbuf) {
        SDL_UnlockMutex(m->mx);
        return;
    }
    dst_data[0] = m->ybuf;
    dst_data[1] = m->ubuf;
    dst_data[2] = m->vbuf;

    if (f->format == AV_PIX_FMT_YUV420P) {
        for (int y = 0; y < h; ++y)
            memcpy(m->ybuf + (size_t)y * (size_t)w, f->data[0] + (size_t)y * (size_t)f->linesize[0], (size_t)w);
        for (int y = 0; y < ((h + 1) / 2); ++y) {
            memcpy(m->ubuf + (size_t)y * (size_t)(((w + 1) / 2)), f->data[1] + (size_t)y * (size_t)f->linesize[1], (size_t)(((w + 1) / 2)));
            memcpy(m->vbuf + (size_t)y * (size_t)(((w + 1) / 2)), f->data[2] + (size_t)y * (size_t)f->linesize[2], (size_t)(((w + 1) / 2)));
        }
    } else {
        if (!*sws || *sws_w != w || *sws_h != h || *sws_fmt != f->format) {
            sws_freeContext(*sws);
            *sws = sws_getContext(w, h, (enum AVPixelFormat)f->format, w, h, AV_PIX_FMT_YUV420P, SWS_BILINEAR, NULL, NULL, NULL);
            *sws_w = w; *sws_h = h; *sws_fmt = f->format;
        }
        if (*sws) sws_scale(*sws, (const uint8_t *const *)f->data, f->linesize, 0, h, dst_data, dst_linesize);
    }
    m->frame_seq++;
    SDL_UnlockMutex(m->mx);
}

static int64_t pts_ms_of(AVFrame *f, AVStream *st)
{
    int64_t pts = f->best_effort_timestamp;
    if (pts == AV_NOPTS_VALUE) pts = f->pts;
    if (pts == AV_NOPTS_VALUE) return -1;
    return av_rescale_q(pts, st->time_base, (AVRational){ 1, 1000 });
}

static int play_file(movie_player *m, const char *path, unsigned num, unsigned loop, unsigned start_mode, unsigned start_val)
{
    if (!avb_regular_media(path,UINT64_MAX)) return -1;
    AVFormatContext *fmt = NULL;
    AVDictionary *options = NULL;
    av_dict_set(&options,"protocol_whitelist","file",0);
    av_dict_set(&options,"format_whitelist","mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,avi,mpeg,mpegts,ogg",0);
    int opened = avformat_open_input(&fmt, path, NULL, &options);
    av_dict_free(&options);
    if (opened < 0) {
        fprintf(stderr, "avbvideo: movie %u: cannot open %s\n", num, path);
        return -1;
    }
    if (avformat_find_stream_info(fmt, NULL) < 0) {
        avformat_close_input(&fmt);
        return -1;
    }

    int vidx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    int aidx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, vidx, NULL, 0);
    if (vidx < 0) {
        fprintf(stderr, "avbvideo: movie %u: no video stream in %s\n", num, path);
        avformat_close_input(&fmt);
        return -1;
    }

    AVCodecContext *vctx = NULL, *actx = NULL;
    SwrContext *swr = NULL;
    struct SwsContext *sws = NULL;
    int sws_w = 0, sws_h = 0, sws_fmt = -1;

    const AVCodec *vc = avcodec_find_decoder(fmt->streams[vidx]->codecpar->codec_id);
    if (!vc || !(vctx = avcodec_alloc_context3(vc))) goto cleanup;
    if (avcodec_parameters_to_context(vctx, fmt->streams[vidx]->codecpar) < 0) goto cleanup;
    if (!avb_movie_dimensions(vctx->width,vctx->height)) goto cleanup;
    vctx->max_pixels = 4096LL*2176;
    vctx->thread_count = 0;
    if (avcodec_open2(vctx, vc, NULL) < 0) goto cleanup;

    if (aidx >= 0) {
        const AVCodec *ac = avcodec_find_decoder(fmt->streams[aidx]->codecpar->codec_id);
        if (ac && (actx = avcodec_alloc_context3(ac))) {
            if (avcodec_parameters_to_context(actx, fmt->streams[aidx]->codecpar) >= 0 &&
                avcodec_open2(actx, ac, NULL) >= 0) {
#if LIBSWRESAMPLE_VERSION_MAJOR >= 4
                AVChannelLayout out_ch = AV_CHANNEL_LAYOUT_STEREO;
                if (swr_alloc_set_opts2(&swr, &out_ch, AV_SAMPLE_FMT_S16, 44100,
                                        &actx->ch_layout, actx->sample_fmt, actx->sample_rate, 0, NULL) < 0 ||
                    swr_init(swr) < 0) {
                    swr_free(&swr);
                }
#else
                uint64_t in_ch = actx->channel_layout ? actx->channel_layout : (uint64_t)av_get_default_channel_layout(actx->channels);
                swr = swr_alloc_set_opts(NULL, AV_CH_LAYOUT_STEREO, AV_SAMPLE_FMT_S16, 44100,
                                         in_ch, actx->sample_fmt, actx->sample_rate, 0, NULL);
                if (swr && swr_init(swr) < 0) swr_free(&swr);
#endif
            } else {
                avcodec_free_context(&actx);
            }
        }
    }

    uint32_t dur_ms = (fmt->duration > 0 && fmt->duration != AV_NOPTS_VALUE)
        ? (uint32_t)(fmt->duration / 1000) : 0;

    if (start_val > 0) {
        int64_t target_ms = start_mode == 1 ? (int64_t)dur_ms * (int64_t)start_val / 10000 : (int64_t)start_val;
        if (target_ms > 0) {
            av_seek_frame(fmt, -1, target_ms * 1000, AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(vctx);
            if (actx) avcodec_flush_buffers(actx);
        }
    }

    SDL_LockMutex(m->mx);
    m->state = 1;
    m->num = num;
    m->pos_ms = 0;
    m->dur_ms = dur_ms;
    SDL_UnlockMutex(m->mx);
    clear_pcm_ring(m);
    publish_stat(m, 1, num, 0, dur_ms);
    fprintf(stderr, "avbvideo: movie %u playing %s (%u ms)\n", num, path, dur_ms);

    AVPacket *pkt = av_packet_alloc();
    AVFrame *vfr = av_frame_alloc();
    AVFrame *afr = av_frame_alloc();
    int16_t pcm_tmp[8192 * 2];

    uint64_t clock_base_us = 0;
    int64_t pts_base_ms = -1;
    int64_t last_pos_ms = 0;

    for (;;) {
        SDL_LockMutex(m->mx);
        if (m->quit || m->req_stop || m->req_play) {
            SDL_UnlockMutex(m->mx);
            break;
        }
        if (m->req_pause) {
            m->state = 2;
            publish_stat(m, 2, num, (uint32_t)(last_pos_ms > 0 ? last_pos_ms : 0), dur_ms);
            clear_pcm_ring(m);
            while (m->req_pause && !m->quit && !m->req_stop && !m->req_play && !m->req_seek && !m->req_skip)
                SDL_CondWait(m->cv, m->mx);
            if (!m->req_pause && !m->quit && !m->req_stop && !m->req_play) {
                m->state = 1;
                publish_stat(m, 1, num, (uint32_t)(last_pos_ms > 0 ? last_pos_ms : 0), dur_ms);
                pts_base_ms = -1; /* resync wall clock after pause */
            }
            SDL_UnlockMutex(m->mx);
            continue;
        }
        int do_seek = 0;
        int64_t seek_ms = 0;
        if (m->req_seek) {
            do_seek = 1;
            seek_ms = m->req_seek_mode == 1 ? (int64_t)dur_ms * (int64_t)m->req_seek_val / 10000 : (int64_t)m->req_seek_val;
            m->req_seek = 0;
        } else if (m->req_skip) {
            do_seek = 1;
            seek_ms = last_pos_ms + (int64_t)m->req_skip_ms;
            m->req_skip = 0;
        }
        unsigned speed = m->speed_pct ? m->speed_pct : 100u;
        SDL_UnlockMutex(m->mx);

        if (do_seek) {
            if (seek_ms < 0) seek_ms = 0;
            if (dur_ms && seek_ms > (int64_t)dur_ms) seek_ms = (int64_t)dur_ms;
            av_seek_frame(fmt, -1, seek_ms * 1000, AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(vctx);
            if (actx) avcodec_flush_buffers(actx);
            clear_pcm_ring(m);
            pts_base_ms = -1;
            last_pos_ms = seek_ms;
            publish_stat(m, (uint32_t)m->state, num, (uint32_t)seek_ms, dur_ms);
        }

        int rd = av_read_frame(fmt, pkt);
        if (rd < 0) {
            if (loop) {
                av_seek_frame(fmt, -1, 0, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(vctx);
                if (actx) avcodec_flush_buffers(actx);
                pts_base_ms = -1;
                last_pos_ms = 0;
                continue;
            }
            break;
        }

        if (pkt->stream_index == vidx) {
            if (avcodec_send_packet(vctx, pkt) >= 0) {
                while (avcodec_receive_frame(vctx, vfr) == 0) {
                    int64_t pms = pts_ms_of(vfr, fmt->streams[vidx]);
                    if (pms >= 0) {
                        if (pts_base_ms < 0) {
                            pts_base_ms = pms;
                            clock_base_us = mono_us();
                        } else {
                            int64_t delta_ms = pms - pts_base_ms;
                            int64_t target_us = (int64_t)clock_base_us + (delta_ms * 1000LL * 100LL) / (int64_t)speed;
                            int64_t now_us = (int64_t)mono_us();
                            if (target_us > now_us) {
                                int64_t wait_ms = (target_us - now_us) / 1000LL;
                                if (wait_ms > 0 && wait_ms < 500) SDL_Delay((Uint32)wait_ms);
                            }
                        }
                        last_pos_ms = pms;
                        publish_stat(m, 1, num, (uint32_t)pms, dur_ms);
                    }
                    store_yuv_frame(m, vfr, &sws, &sws_w, &sws_h, &sws_fmt);
                }
            }
        } else if (pkt->stream_index == aidx && actx && swr && speed == 100u) {
            if (avcodec_send_packet(actx, pkt) >= 0) {
                while (avcodec_receive_frame(actx, afr) == 0) {
                    uint8_t *out_planes[1] = { (uint8_t *)pcm_tmp };
                    int got = swr_convert(swr, out_planes, 8192,
                                          (const uint8_t **)afr->extended_data, afr->nb_samples);
                    if (got > 0) push_pcm(m, pcm_tmp, (uint32_t)got);
                }
            }
        }
        av_packet_unref(pkt);
    }

    av_frame_free(&vfr);
    av_frame_free(&afr);
    av_packet_free(&pkt);

cleanup:
    sws_freeContext(sws);
    swr_free(&swr);
    avcodec_free_context(&vctx);
    avcodec_free_context(&actx);
    avformat_close_input(&fmt);
    clear_pcm_ring(m);
    SDL_LockMutex(m->mx);
    m->state = 0;
    m->num = 0;
    m->pos_ms = 0;
    m->dur_ms = 0;
    SDL_UnlockMutex(m->mx);
    publish_stat(m, 0, 0, 0, 0);
    return 0;
}

static int decoder_thread(void *arg)
{
    movie_player *m = arg;
    for (;;) {
        SDL_LockMutex(m->mx);
        while (!m->quit && !m->req_play) SDL_CondWait(m->cv, m->mx);
        if (m->quit) { SDL_UnlockMutex(m->mx); break; }
        unsigned num = m->req_num, lp = m->req_loop;
        unsigned smode = m->req_start_mode, sval = m->req_start_val;
        m->req_play = 0;
        m->req_stop = 0;
        m->req_pause = 0;
        m->req_seek = 0;
        m->req_skip = 0;
        SDL_UnlockMutex(m->mx);

        char path[PATH_MAX];
        if (movie_find_file(m->dir, num, path, sizeof path)) {
            play_file(m, path, num, lp, smode, sval);
        } else {
            fprintf(stderr, "avbvideo: movie %u not found in %s\n", num, m->dir);
            publish_stat(m, 0, 0, 0, 0);
        }
    }
    return 0;
}
#endif

movie_player *movie_create(const char *dir)
{
    movie_player *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    const char *env = getenv("AVB_MOVIE_DIR");
    snprintf(m->dir, sizeof m->dir, "%s", (env && *env) ? env : (dir && *dir ? dir : "/sbdata/movies"));
#ifdef AVB_HAVE_MOVIE
    m->speed_pct = 100u;
    m->mx = SDL_CreateMutex();
    m->cv = SDL_CreateCond();
    m->thr = SDL_CreateThread(decoder_thread, "movie-dec", m);
#endif
    return m;
}

void movie_destroy(movie_player *m)
{
    if (!m) return;
#ifdef AVB_HAVE_MOVIE
    SDL_LockMutex(m->mx);
    m->quit = 1;
    m->req_stop = 1;
    SDL_CondBroadcast(m->cv);
    SDL_UnlockMutex(m->mx);
    if (m->thr) SDL_WaitThread(m->thr, NULL);
    if (m->tex) SDL_DestroyTexture(m->tex);
    free(m->ybuf); free(m->ubuf); free(m->vbuf);
    SDL_DestroyCond(m->cv);
    SDL_DestroyMutex(m->mx);
#endif
    free(m);
}

void movie_set_shm(movie_player *m, avbv_shared *shm)
{
    if (!m) return;
#ifdef AVB_HAVE_MOVIE
    SDL_LockMutex(m->mx);
    m->shm = shm;
    SDL_UnlockMutex(m->mx);
#else
    m->shm = shm;
#endif
}

void movie_cmd(movie_player *m, const uint8_t *d, unsigned n)
{
    if (!m || !n) return;
#ifndef AVB_HAVE_MOVIE
    (void)d;
    static int warned = 0;
    if (!warned) { fprintf(stderr, "avbvideo: MOVIE ignored (built without FFmpeg)\n"); warned = 1; }
#else
    SDL_LockMutex(m->mx);
    switch (d[0]) {
    case 0: /* play: nH nL loop mode pH pM pL */
        if (n >= 8) {
            m->req_num = ((unsigned)d[1] << 8) | d[2];
            m->req_loop = d[3] & 1u;
            m->req_start_mode = d[4];
            m->req_start_val = ((unsigned)d[5] << 16) | ((unsigned)d[6] << 8) | d[7];
            m->req_play = 1;
            m->req_stop = 0;
            m->req_pause = 0;
            SDL_CondBroadcast(m->cv);
        }
        break;
    case 1: /* stop */
        m->req_stop = 1;
        m->req_play = 0;
        m->req_pause = 0;
        SDL_CondBroadcast(m->cv);
        break;
    case 2: /* pause */
        m->req_pause = 1;
        SDL_CondBroadcast(m->cv);
        break;
    case 3: /* resume */
        m->req_pause = 0;
        SDL_CondBroadcast(m->cv);
        break;
    case 4: /* seek: mode pH pM pL */
        if (n >= 5) {
            m->req_seek = 1;
            m->req_seek_mode = d[1];
            m->req_seek_val = ((unsigned)d[2] << 16) | ((unsigned)d[3] << 8) | d[4];
            SDL_CondBroadcast(m->cv);
        }
        break;
    case 5: /* skip: signed 24-bit ms */
        if (n >= 4) {
            uint32_t u = ((uint32_t)d[1] << 16) | ((uint32_t)d[2] << 8) | d[3];
            int32_t s = (u & 0x800000u) ? (int32_t)(u | 0xFF000000u) : (int32_t)u;
            m->req_skip = 1;
            m->req_skip_ms = s;
            SDL_CondBroadcast(m->cv);
        }
        break;
    case 6: /* vol handled by daemon mixer */
        break;
    case 7: /* speed pct 25..200 */
        if (n >= 2 && d[1] >= 25 && d[1] <= 200) m->speed_pct = d[1];
        break;
    case 10: /* overlay 0/1: composite CoCo HUD/sprites over movie */
        if (n >= 2) m->overlay = d[1] ? 1 : 0;
        break;
    default:
        break;
    }
    SDL_UnlockMutex(m->mx);
#endif
}

int movie_active(movie_player *m)
{
    if (!m) return 0;
#ifdef AVB_HAVE_MOVIE
    SDL_LockMutex(m->mx);
    int act = m->state != 0 && m->fw > 0 && m->fh > 0;
    SDL_UnlockMutex(m->mx);
    return act;
#else
    return 0;
#endif
}

void movie_reset_texture(movie_player *m)
{
    if (!m) return;
#ifdef AVB_HAVE_MOVIE
    if (m->tex) { SDL_DestroyTexture(m->tex); m->tex = NULL; m->tex_w = m->tex_h = 0; }
#endif
}

int movie_overlay_on(movie_player *m)
{
    if (!m) return 0;
#ifdef AVB_HAVE_MOVIE
    SDL_LockMutex(m->mx);
    int ov = m->overlay;
    SDL_UnlockMutex(m->mx);
    return ov;
#else
    return m->overlay;
#endif
}

int movie_draw(movie_player *m, SDL_Renderer *gpu, int out_w, int out_h)
{
    if (!m || !gpu) return 0;
#ifndef AVB_HAVE_MOVIE
    (void)out_w; (void)out_h;
    return 0;
#else
    SDL_LockMutex(m->mx);
    if (!m->state || m->fw <= 0 || m->fh <= 0 || !m->ybuf || !m->ubuf || !m->vbuf) {
        SDL_UnlockMutex(m->mx);
        return 0;
    }
    int w = m->fw, h = m->fh;
    if (!m->tex || m->tex_w != w || m->tex_h != h) {
        if (m->tex) SDL_DestroyTexture(m->tex);
        m->tex = SDL_CreateTexture(gpu, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, w, h);
        m->tex_w = w; m->tex_h = h;
        m->drawn_seq = 0;
    }
    if (m->tex && m->frame_seq != m->drawn_seq) {
        SDL_UpdateYUVTexture(m->tex, NULL, m->ybuf, w, m->ubuf, ((w + 1) / 2), m->vbuf, ((w + 1) / 2));
        m->drawn_seq = m->frame_seq;
    }
    SDL_Texture *tex = m->tex;
    SDL_UnlockMutex(m->mx);
    if (!tex) return 0;

    SDL_Rect dst;
    if ((int64_t)out_w * h <= (int64_t)out_h * w) {
        dst.w = out_w;
        dst.h = (int)((int64_t)out_w * h / w);
    } else {
        dst.h = out_h;
        dst.w = (int)((int64_t)out_h * w / h);
    }
    dst.x = (out_w - dst.w) / 2;
    dst.y = (out_h - dst.h) / 2;
    SDL_SetRenderDrawColor(gpu, 0, 0, 0, 255);
    SDL_RenderClear(gpu);
    SDL_RenderCopy(gpu, tex, NULL, &dst);
    return 1;
#endif
}
