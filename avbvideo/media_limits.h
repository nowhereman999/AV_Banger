/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <sys/stat.h>
#include <stdint.h>
static inline int avb_regular_media(const char *path, uint64_t limit)
{
    struct stat st;
    return path && !lstat(path,&st) && S_ISREG(st.st_mode) && st.st_size>0 &&
           (uint64_t)st.st_size<=limit;
}
static inline int avb_movie_dimensions(int w,int h)
{
    return w>0 && h>0 && w<=4096 && h<=4096 && (uint64_t)w*h<=4096u*2160u;
}
