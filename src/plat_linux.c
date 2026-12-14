#include "plat.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
void plat_lock(void) { pthread_mutex_lock(&mx); }
void plat_unlock(void) { pthread_mutex_unlock(&mx); }
uint32_t plat_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000);
}
void plat_log(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[%u] ", plat_ms()); vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap);
}
