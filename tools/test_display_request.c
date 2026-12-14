/* GPL-2.0-or-later. Exercise production request dispatch without touching a VT. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
static unsigned requests;
static int test_socket(int domain,int type,int protocol) {
    assert(domain==AF_UNIX && protocol==0 && (type&SOCK_NONBLOCK)); return 42;
}
static ssize_t test_sendto(int fd,const void *buf,size_t len,int flags,const struct sockaddr *addr,socklen_t size) {
    assert(fd==42 && len==1 && !memcmp(buf,"G",1));
    assert(flags&MSG_DONTWAIT); assert(size==sizeof(struct sockaddr_un));
    assert(!strcmp(((const struct sockaddr_un *)addr)->sun_path,"/run/avb-display/request.sock"));
    requests++; return 1;
}
static int test_close(int fd) { assert(fd==42);return 0; }
#define socket test_socket
#define sendto test_sendto
#define close test_close
#include "../src/video_link.c"
int main(void) {
    static avbv_shared shared;
    uint8_t out[14],reset=0,clear=2;
    link_state=&shared;link_name="/avbvideo";
    avbv_query(1000,13,0,out); assert(requests==1 && out[1]==1);
    avbv_query(1001,13,0,out); assert(requests==1);
    avbv_query(2000,14,0,out); assert(requests==1);
    avbv_send(2000,0x40,&clear,1); assert(requests==1);
    avbv_send(2000,0x40,&reset,1); assert(requests==2);
    link_name="/isolated-test";
    avbv_query(3000,13,0,out); assert(requests==2);
    link_name="/avbvideo";link_state=NULL;
    avbv_query(4000,13,0,out); assert(requests==2 && !out[1]);
    puts("PASS display wake: CAPS2/reset only, fixed socket, nonblocking, rate limit, off/private-ring isolation");
}
