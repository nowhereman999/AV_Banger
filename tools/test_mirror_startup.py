#!/usr/bin/env python3
"""Replay hardware startup bytes through extracted production UART/parser code.
No serial devices opened. Audio dispatch is counted, never played.
"""
from pathlib import Path
import subprocess, tempfile
r=Path(__file__).resolve().parents[1]
s=(r/'src/proto1.c').read_text()
parser=s[s.index('void proto1_feed('):]
s=(r/'src/main_linux.c').read_text()
uart=s[s.index('static void rate_reset('):s.index('/* MCS7715 can deliver')]
pre=r'''#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <assert.h>
#include <stdio.h>
#include "proto1.h"
enum { T_SYNC, T_LEN, T_CMD, T_DATA, T_SUM, T_ARGS, T_BODY, T_MMODE };
#define TIMEOUT_MS 200
typedef struct { proto1_t p1; } link_t;
static int rate_high,rate_token,rate_exit_pending,rate_mirror,uart_fd,cmd_mx;
static unsigned mirror_probe,tty_mark,confirm_used,now,baud,sfx,frames,shorts;
static uint32_t confirm_start;
static int pthread_mutex_lock(int *m){(void)m;return 0;}
static int pthread_mutex_unlock(int *m){(void)m;return 0;}
static unsigned plat_ms(void){return now;}
static void plat_log(const char*f,...){(void)f;}
static int uart_set_baud(int fd,int b){(void)fd;baud=b;return 0;}
static int tcdrain(int fd){(void)fd;return 0;}
static int mock_sleep(const struct timespec*a,struct timespec*b){(void)a;(void)b;return 0;}
#define nanosleep mock_sleep
static int rate_write(int fd,unsigned cmd,const uint8_t*d,unsigned n){(void)fd;(void)cmd;(void)d;(void)n;return 0;}
void proto1_reset(proto1_t*p){p->st=T_SYNC;p->vleft=0;}
static void mixer_play_sfx(int v,int s,int vol,int flags){(void)v;(void)s;(void)vol;(void)flags;sfx++;}
void midi_in_byte(midi_in_t*m,uint8_t b){(void)m;(void)b;}
static unsigned short_need(uint8_t b){return b==1?1:0;}
static unsigned exec_short(proto1_t*p,uint8_t b,const uint8_t*a){(void)p;(void)a;shorts++;if(b==1)sfx++;return 0;}
static void body_byte(proto1_t*p,uint8_t b){(void)p;(void)b;}
static void avbv_send(uint32_t t,unsigned c,const uint8_t*d,unsigned n){(void)t;(void)c;(void)d;(void)n;}
static void dispatch(proto1_t*p,uint8_t c,const uint8_t*d,unsigned n){(void)p;frames++;if(c==0x81&&n==1)sfx++;if(c==0x33&&n==1&&(d[0]==7||d[0]==4))rate_exit_pending=1;}
static void feed(link_t*p,const uint8_t*b,unsigned n){while(n--)proto1_feed(&p->p1,*b++,now);}
'''
post=r'''
static void raw(link_t*p,const uint8_t*b,unsigned n){while(n-- && rate_high){uint8_t v=*b++;rate_byte(p,v);if(v==255)rate_byte(p,255);}}
static void packet(link_t*p,unsigned cmd,const uint8_t*d,unsigned n){uint8_t b[260],sum=n+cmd;b[0]=126;b[1]=n;b[2]=cmd;for(unsigned i=0;i<n;i++){b[3+i]=d[i];sum+=d[i];}b[3+n]=-sum;raw(p,b,n+4);}
static void start(link_t*p,int rate){memset(p,0,sizeof *p);rate_high=rate;mirror_probe=rate_token=rate_mirror=rate_exit_pending=tty_mark=0;sfx=frames=shorts=0;now=1000;}
int main(void){link_t p;uint8_t on[]={0,1},off[]={0,0},exit[]={7},sample[]={1};
start(&p,2);packet(&p,0x34,on,2);assert(rate_mirror);
unsigned f=frames;uint8_t power[]={0xfe},boot[]={0,0xfc,0xff,0,0xc7,0xfc,0,0x38};
raw(&p,power,sizeof power);now+=16000;raw(&p,boot,sizeof boot);
assert(sfx==0&&shorts==0&&frames==f); /* exact captured unwanted audio */
packet(&p,0x34,off,2);assert(rate_mirror);raw(&p,power,1);assert(!sfx);
packet(&p,0x81,sample,1);assert(sfx==1); /* intentional framed audio remains */
sfx=0;
/* high-bit bytes in a frame are data, not sound; a bad checksum is rejected */
uint8_t data[]={0xfe,0xff,0x7e,0xfc,0};packet(&p,0x0b,data,sizeof data);assert(!sfx);
uint8_t bad[]={126,1,0x81,1,0};raw(&p,bad,sizeof bad);raw(&p,power,1);assert(!sfx);
/* truncated frame must not turn the timeout's first byte into compact SFX */
uint8_t half[]={126,8,0x0b};raw(&p,half,sizeof half);now+=201;raw(&p,power,1);assert(!sfx);
packet(&p,0x33,exit,1);assert(!rate_high&&!rate_mirror&&baud==38400);
/* A new CoCo3 game session still accepts compact and short SFX, same IDs. */
start(&p,1);raw(&p,power,1);assert(sfx==1);uint8_t short_sfx[]={1,1};raw(&p,short_sfx,2);assert(sfx==2);
packet(&p,0x34,on,2);assert(!rate_mirror);raw(&p,power,1);assert(sfx==3);
/* CoCo 3 fast helper confirms token 51 then enables MIRROR as its first frame. */
uint8_t confirm[]={0x51,0xae},exit3[]={4},noise[]={0,0xe0,0xfc,0,0x1c,0xfc,0xfe};
start(&p,1);rate_token=0x51;packet(&p,0x2d,confirm,2);
assert(!rate_token);packet(&p,0x34,on,2);assert(rate_mirror);
raw(&p,noise,sizeof noise);assert(!shorts&&!sfx);
packet(&p,0x34,off,2);raw(&p,noise,sizeof noise);assert(!shorts&&!sfx);
packet(&p,0x81,sample,1);assert(sfx==1);
packet(&p,0x33,exit3,1);assert(!rate_high&&!rate_mirror&&baud==38400);
/* Same token in another client with prior traffic must keep compact audio. */
start(&p,1);rate_token=0x51;packet(&p,0x2d,confirm,2);
raw(&p,power,1);packet(&p,0x34,on,2);raw(&p,power,1);assert(!rate_mirror&&sfx==2);
/* Legacy FASTPRINT without mirror also preserves compact commands. */
start(&p,2);raw(&p,power,1);assert(sfx==1);
/* Marked BREAK still resets the protected session. */
packet(&p,0x34,on,2);rate_byte(&p,255);rate_byte(&p,0);rate_byte(&p,0);assert(!rate_high&&!rate_mirror);
puts("PASS captured startup, hide/show, framed audio, bad/truncated frames, BREAK, CoCo3 and non-mirror audio");return 0;}
'''
with tempfile.TemporaryDirectory() as t:
 c=Path(t)/'test.c';exe=Path(t)/'test';c.write_text(pre+parser+uart+post)
 subprocess.run(['cc','-std=c11','-I',str(r/'src'),str(c),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)
 # Prove the audio assertion detects the old unguarded receive path.
 c.write_text((pre+parser+uart+post).replace('proto1_feed_framed(&p->p1,b,plat_ms());','proto1_feed(&p->p1,b,plat_ms());'))
 subprocess.run(['cc','-std=c11','-I',str(r/'src'),str(c),'-o',str(exe)],check=True)
 result=subprocess.run([str(exe)],capture_output=True)
 assert result.returncode!=0, 'negative control unexpectedly passed'
 print('PASS negative control: old unguarded path triggers the captured-audio assertion')
