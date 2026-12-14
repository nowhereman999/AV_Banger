#include "events.h"
#include <pthread.h>
#include <string.h>
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static avb_event_t q[EV_QUEUE];
static unsigned head, tail, lost;
static uint16_t mask = 0xFFFF;
static ev_bell_fn bell;
void ev_init(void) { pthread_mutex_lock(&mx); head = tail = lost = 0; pthread_mutex_unlock(&mx); }
void ev_set_bell(ev_bell_fn fn) { bell = fn; }
void ev_set_mask(uint16_t m) { mask = m; }
uint16_t ev_mask(void) { return mask; }
void ev_post(uint8_t type, uint8_t a, uint8_t b, uint8_t c)
{
    if (type && type < 17 && !(mask & (1u << (type - 1)))) return;
    pthread_mutex_lock(&mx);
    int was_empty = head == tail;
    if (((head + 1) % EV_QUEUE) == tail) lost++;       /* full: drop newest, flag overflow */
    else { q[head] = (avb_event_t){ type, a, b, c }; head = (head + 1) % EV_QUEUE; }
    pthread_mutex_unlock(&mx);
    if (was_empty && bell) bell(1);
}
unsigned ev_take(avb_event_t *o, unsigned max)
{
    unsigned n = 0;
    pthread_mutex_lock(&mx);
    if (lost && n < max) { o[n++] = (avb_event_t){ EV_OVERFLOW, (uint8_t)(lost > 255 ? 255 : lost), 0, 0 }; lost = 0; }
    while (n < max && tail != head) { o[n++] = q[tail]; tail = (tail + 1) % EV_QUEUE; }
    int empty = head == tail && !lost;
    pthread_mutex_unlock(&mx);
    if (empty && bell) bell(0);
    return n;
}
unsigned ev_pending(void)
{
    pthread_mutex_lock(&mx);
    unsigned n = (head + EV_QUEUE - tail) % EV_QUEUE + (lost ? 1 : 0);
    pthread_mutex_unlock(&mx);
    return n;
}
void ev_clear(void) { pthread_mutex_lock(&mx); head = tail = lost = 0; pthread_mutex_unlock(&mx); if (bell) bell(0); }
