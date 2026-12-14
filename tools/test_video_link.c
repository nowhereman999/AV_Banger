/* Exercise the daemon's transport through a separate renderer mapping. */
#include "../src/video_link.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    uint8_t data[256], reply[14];
    memset(data, 0xff, sizeof data);
    assert(avbv_query(10, 13, 0, reply) == 2 && !reply[1]);
    char name[32];
    snprintf(name, sizeof name, "/avbvtest-%d", getpid());
    if (avbv_start(name)) { perror("avbv_start"); return 1; }
    int fd = shm_open(name, O_RDWR, 0);
    assert(fd >= 0);
    avbv_shared *s = mmap(NULL, sizeof *s, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
    assert(s != MAP_FAILED && !memcmp(s->magic, "AVB1", 4));
    assert(avbv_query(10, 13, 0, reply) == 2 && reply[1] == 1);
    s->tail = s->head = UINT32_MAX-3;
    avbv_send(15, 0x41, data, 256);
    assert(s->head - s->tail == 263 && s->bytes[0] == 1 && s->bytes[1] == 1);
    assert(s->bytes[2] == 0x41 && s->bytes[258] == 255);
    for (unsigned i=0; i<300; ++i) avbv_send(20, 0x41, data, 256);
    assert(avbv_drops() && s->head - s->tail <= AVBV_CAPACITY);
    s->status[0]=2; s->consumer_ms=20; s->sprites[255][6]=23;
    assert(avbv_alive(520) && !avbv_alive(521));
    s->status_seq=1; assert(avbv_alive(20)); s->status_seq=0;
    assert(avbv_query(520,13,0,reply)==2 && reply[1]==3);
    assert(avbv_query(521,14,0,reply)==14 && !reply[0] && reply[10]==avbv_drops());
    assert(avbv_query(30,15,255,reply)==7 && reply[6]==23);
    memcpy(s->events[0], "test", 4);
    s->event_head=1;
    assert(avbv_event(reply) && !memcmp(reply,"test",4) && !avbv_event(reply));
    /* logind RemoveIPC unlinks the name while both sides keep their mappings. */
    unsigned dropped = avbv_drops();
    assert(avbv_maintain(5000) == 0);                 /* name present: nothing to do */
    assert(shm_unlink(name) == 0);
    assert(avbv_maintain(5500) == 0);                 /* checked at most once a second */
    assert(avbv_maintain(6000) == 1);                 /* re-published under the same name */
    assert(avbv_maintain(7000) == 0);
    int fd2 = shm_open(name, O_RDWR, 0);
    assert(fd2 >= 0);
    avbv_shared *s2 = mmap(NULL, sizeof *s2, PROT_READ|PROT_WRITE, MAP_SHARED, fd2, 0);
    assert(s2 != MAP_FAILED && !memcmp(s2->magic, "AVB1", 4) && s2 != s);
    assert(avbv_drops() == dropped);                  /* counter carried over */
    uint32_t old_beat = s->producer_ms;
    avbv_heartbeat(7100);
    assert(s2->producer_ms == 7100 && s->producer_ms == old_beat); /* old renderer goes stale */
    uint32_t before = s2->head;
    avbv_send(7200, 0x40, data, 2);
    assert(s2->head - before == 9);
    munmap(s2,sizeof *s2); close(fd2);
    munmap(s,sizeof *s); close(fd);
    shm_unlink(name);
    puts("PASS video ring wraparound, full-ring drops, readiness, stale renderer, sprite status, events and re-publish after RemoveIPC");
}
