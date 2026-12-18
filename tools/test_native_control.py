"""Exercise the actual physical-UART adapter and mode parser using inert callbacks.
No devices, command execution or power helper. GPL-2.0-or-later.
"""
import ctypes as C
import re
import tempfile
from pathlib import Path
from test_fastprint3 import ROOT, build_lib, feed, frame

HARNESS = r'''
#include "proto1.h"
#include "avbmode.h"
#include <pthread.h>
#include <string.h>
#include <assert.h>
typedef struct { proto1_t p1; } link_t;
static avbmode_t link_mode;
static link_t link0;
static pthread_mutex_t cmd_mx=PTHREAD_MUTEX_INITIALIZER;
static unsigned now;
#define plat_ms() now
#define plat_log(...) ((void)0)
#define BASIC_SLOW_HANDLER_MS 100
#define basic_wait (-2)
#define basic_answer_flush() ((void)0)
'''
STUBS = r'''
static unsigned effects;
static unsigned char report[300];
static void event(void *ctx,int ev) {
    (void)ctx;
    assert(!pthread_mutex_trylock(&cmd_mx));
    pthread_mutex_unlock(&cmd_mx);
    effects++; report[0]=ev;
}
static void capture(void *ctx,const uint8_t *b,unsigned n) {
    (void)ctx; memcpy(report,b,n);
}
static void record(void *ctx,int ev,const uint8_t *b,unsigned n) {
    (void)ctx;
    if (!n || !b) return;
    effects++; report[0]=ev; memcpy(report+1,b,n); report[n+1]=0;
}
void setup(int mode) {
    avbmode_ops_t ops={.proto=lm_proto,.printer=record,.modem=record};
    effects=0; now=100; memset(report,0,sizeof report);
    proto1_init(&link0.p1,capture,0);
    avbmode_init(&link_mode,&ops,&link0,now);
    avbmode_event_hook(&link_mode,event,0);
    if(mode)avbmode_force(&link_mode,mode,0);
}
void receive(const unsigned char *b,unsigned n) {
    avbmode_rx(&link_mode,b,n,++now);
    now+=5; avbmode_tick(&link_mode,now);
}
int state(void){return link_mode.mode;}
int rate(void){return link_mode.baud;}
int count(void){return effects;}
void result(void *out){memcpy(out,report,sizeof report);}
void finish(void){
    if(link_mode.mode==AVBM_PRINTER)avbmode_printer_ended(&link_mode);
    else avbmode_modem_ended(&link_mode,0);
}
'''
def run(tmp):
    src=(ROOT/'src/main_linux.c').read_text()
    harness=tmp/'adapter.c'
    harness.write_text(HARNESS+src[src.index('static int lm_proto('):src.index('static void lm_proto_reset(')]+STUBS)
    lib=build_lib(tmp,[harness])
    def wire(packet):
        raw=packet.replace(b'\xff',b'\xff\xff')
        lib.receive(raw,len(raw))
        out=C.create_string_buffer(300)
        lib.result(out)
        return out.value
    def send(payload):
        return wire(frame(0x38,payload))
    lib.test_init()
    assert not feed(lib,frame(0x1e,[]))[3]&64
    lib.setup(2)
    assert wire(frame(0x1e,[]))[3]&64
    cases=[(b'\1',0,38400,b'\1'),(b'\2OFF NOW',2,38400,b'\3'),
        (b'\3REBOOT NOW',2,38400,b'\4'),(b'\4',5,38400,b'\1MODEM 38400'),
        (b'\5',6,38400,b'\1PRINTER'),(b'\5LIST',6,38400,b"\1PRINTER 'LIST'"),
        (b'\6\1',2,38400,b'\3ON'),(b'\6\0',2,38400,b'\3OFF')]
    # Check every fixed packet in the callable 6809 library against the wire format.
    asm = (ROOT/'coco/controls.asm').read_text()
    labels = ['resetLink','powerOff','reboot','modem9600','printerList','debugOn','debugOff']
    expected = [cases[i][0] for i in (0,1,2)] + [bytes([4,0,0x25,0x80])] + [cases[i][0] for i in (5,6,7)]
    for label, payload in zip(labels, expected):
        line = asm.split(label+'Msg FCB ')[1].splitlines()[0]
        assert bytes(int(h,16) for h in re.findall(r'[$]([0-9A-F]{2})',line)) == frame(0x38,payload)
    for rate in (300,600,1200,2400,4800,9600,19200,38400,57600,115200):
        cases.append((b'\4'+rate.to_bytes(3,'big'),5,rate,b'\1MODEM '+str(rate).encode()))
    for payload,mode,rate,report in cases:
        pkt=frame(0x38,payload)
        for initial in (0,2):
            for cut in range(1,len(pkt)+1):
                lib.setup(initial)
                a=wire(pkt[:cut])
                if cut<len(pkt):
                    assert lib.count()==0
                    a=wire(pkt[cut:])
                assert (a,lib.state(),lib.rate(),lib.count())==(report,mode,rate,1),(initial,payload,cut,a,lib.state(),lib.rate(),lib.count())
                if mode in (5,6):
                    assert wire(b'A')==b'\2A'
                    lib.finish()
                    assert lib.state()==0 and lib.rate()==38400
        lib.setup(2)
        wire(pkt[:-1]+bytes([pkt[-1]^1]))
        assert not lib.count()
        assert not feed(lib,pkt) and not lib.count()
    for initial in (0,2):
        lib.setup(initial)
        data=frame(0x38,b'\5LIST')+b'A'
        assert wire(data)==b'\2A' and lib.count()==2,initial
    # A speed change discards stale data at the old rate.
    lib.setup(0)
    wire(frame(0x38,b'\4\0\x25\x80')+b'A')
    assert lib.rate()==9600 and lib.count()==1
    lib.setup(0)
    wire(frame(0x38,b'\4')+b'A')
    assert lib.rate()==38400 and lib.count()==2
    for bad in [b'',b'\0',b'\1x',b'\2',b'\3',b'\2REBOOT NOW',b'\3OFF NOW',b'\2OFF NOW!',b'\4\0',b'\4\0\0\0',b'\4\xff\xff\xff',b'\5A.B',b'\5ABCDEFGHI',b'\5A\0',b'\6',b'\6\2',b'\6\1\0',b'\7']:
        lib.setup(2)
        send(bad)
        assert not lib.count() and lib.state()==2 and lib.rate()==38400,bad
    print('Native controls passed, including split frames, invalid data, AUTO, FAST and exit')
if __name__=='__main__':
    with tempfile.TemporaryDirectory() as d:run(Path(d))
