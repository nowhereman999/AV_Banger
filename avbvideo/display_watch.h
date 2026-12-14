/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVB_DISPLAY_WATCH_H
#define AVB_DISPLAY_WATCH_H
#include <stdint.h>
typedef struct { uint64_t accepted, candidate, since; int initialized; } display_watch;
/* Accept only stable observations; disconnect/reconnect and EDID changes count. */
static inline int display_changed(display_watch *w,uint64_t value,uint64_t now)
{
    if (!w->initialized) { w->initialized=1; w->accepted=w->candidate=value; w->since=now; return 0; }
    if (value!=w->candidate) { w->candidate=value; w->since=now; }
    if (value!=w->accepted && now-w->since>=500000) { w->accepted=value; return 1; }
    return 0;
}
uint64_t display_signature(void);
int display_preferred_size(int *w,int *h);
int display_connected(void);
void display_name(char name[32]);
#endif
