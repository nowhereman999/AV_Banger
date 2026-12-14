/* Media folder browser (MOVIES / MUSICS / SONGS) for CoCo BASIC and 6809.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVB_MEDIALIST_H
#define AVB_MEDIALIST_H
#include <stdint.h>

enum { MEDIALIST_MOVIES = 0, MEDIALIST_MUSIC = 1, MEDIALIST_SONGS = 2 };

/* Query summary (index=0 -> 8 bytes: 0, count, first_num, last_num) or
 * 1-based entry (index>=1 -> 32 bytes: status, num, len, char[0..12]). */
unsigned medialist_query(unsigned kind, unsigned index, uint8_t *out, unsigned outmax);

#endif
