#!/usr/bin/env python3
# GPL-2.0-or-later. Extract and test real rate_request with a modeled USB FIFO.
from pathlib import Path
import re,subprocess,tempfile
r=Path(__file__).resolve().parents[1]
s=(r/'src/main_linux.c').read_text();f=s[s.index('static void rate_request('):s.index('static int rate_exit_request(')]
pre='''#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <assert.h>
static int rate_high,rate_token,confirm_used,rate_exit_pending; static unsigned confirm_start;
static unsigned now,finished; static int switches;
static int rate_link_ok(void){return 1;}
static int rate_write(int fd,unsigned c,const uint8_t*d,unsigned n){(void)fd;(void)c;(void)d;finished=now+((n+4)*11*1000000u+38399)/38400;return 0;}
static int tcdrain(int fd){(void)fd;return 0;}
static int mock_sleep(const struct timespec *a,struct timespec*b){(void)b;now+=a->tv_nsec/1000;return 0;}
#define nanosleep mock_sleep
static void usleep(unsigned us){now+=us;}
static void plat_log(const char*f,...){(void)f;}
static unsigned plat_ms(void){return now/1000;}
static int uart_set_baud(int fd,int baud){(void)fd;(void)baud;assert(now>=finished);switches++;return 0;}
'''
post='''int main(void){int fd=1;uint8_t d[]={1,0xc2,0,2,0x17,0x51};rate_request(&fd,d,5);assert(!switches);rate_request(&fd,d,6);assert(switches==1&&rate_high&&rate_token==0x51);return 0;}'''
old=re.sub(r'    /\* USB completion.*?    if \(uart_set_baud', '    usleep(2000);\n    if (uart_set_baud', f,flags=re.S)
with tempfile.TemporaryDirectory() as t:
 for name,code in [('old',old),('guarded',f)]:
  c=Path(t)/(name+'.c');exe=Path(t)/name;c.write_text(pre+code+post)
  subprocess.run(['cc',str(c),'-o',str(exe)],check=True)
  result=subprocess.run([str(exe)],capture_output=True)
  assert (result.returncode==0)==(name=='guarded'),result.stderr
  print(name, 'PASS' if result.returncode==0 else 'reproduces premature switch assertion')
print('Model only: USB completion before FIFO drain. Physical confirmation still required.')
