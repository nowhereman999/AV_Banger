/* Direct movie playback for avbvideo (YUV420P -> SDL + PCM -> avbv_shared).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVB_MOVIE_H
#define AVB_MOVIE_H
#include "../src/video_link.h"
#include <SDL.h>
#include <stddef.h>
#include <stdint.h>

typedef struct movie_player movie_player;

/* Find numbered movie file (e.g. 201-intro.mp4) in dir, skipping dotfiles. Returns 1 if found. */
int movie_find_file(const char *dir, unsigned num, char *out, size_t outsz);

movie_player *movie_create(const char *dir);
void movie_destroy(movie_player *m);
void movie_set_shm(movie_player *m, avbv_shared *shm);
void movie_cmd(movie_player *m, const uint8_t *d, unsigned n);
int  movie_active(movie_player *m);
int  movie_overlay_on(movie_player *m);
/* Draws the current movie frame fullscreen (aspect-preserved) without calling SDL_RenderPresent.
 * Returns 1 if drawn, 0 if inactive. */
int  movie_draw(movie_player *m, SDL_Renderer *gpu, int out_w, int out_h);
void movie_reset_texture(movie_player *m);

#endif
