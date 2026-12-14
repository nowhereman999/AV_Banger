/* plat.h - services the portable core needs from the platform layer.
 * Linux: plat_linux.c (pthreads/clock_gettime). Circle: implement with
 * CSpinLock / CTimer. */
#ifndef PLAT_H
#define PLAT_H
#include <stdint.h>
void     plat_lock(void);      /* guards mixer voice table (short sections only) */
void     plat_unlock(void);
uint32_t plat_ms(void);        /* monotonic milliseconds */
void     plat_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#endif
