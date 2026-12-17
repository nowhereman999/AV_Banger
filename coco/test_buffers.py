"""Local 6809 wire tests. Run with --baseline PATH to compare a previous driver."""
import argparse
import re
import subprocess
import tempfile
from pathlib import Path
import test_avbdrv1
from test_avbdrv1 import CoCo, fr, CASES

HERE = Path(__file__).resolve().parent
ORG = 0x3000
DATA = 0x5000
tone = bytes.fromhex('7e 05 37 59 0f b4 80 01 27')

def assemble(path, options, old=False):
    src = ' opt c\n opt cd\n org $3000\n include "'+str(path.resolve())+'"\nsize_end equ *\n'
    src += '''oldsend lda ,x+
 lbsr AVB_TXBYTE
 decb
 bne oldsend
 rts
'''
    if not old:
        src += ''' include "avbmacros.inc"
inline LBSR AVB_TXINLINE
 FCB $7E,$05,$37,$59,$0F,$B4,$80,$01,$27
 LDD #$FFFF
 RTS
empty LBSR AVB_TXINLINE
 RTS
macros AVB_SEND_FRAME $37,89,15,180,128,1
 AVB_SEND $80,$81
 AVB_SEND_FRAME $21
 AVB_SEND_FRAME $14,0,1,2,3,4,5,6,7
 RTS
'''
    with tempfile.TemporaryDirectory() as d:
        p = Path(d)
        subprocess.run(['lwasm','--6809','-r','-I'+str(HERE),'-o',p/'bin','--symbol-dump='+d+'/sym',
                        '--list='+d+'/lst',*['-D'+k+'=1' for k in options],'-'],input=src,text=True,check=True)
        sy = {k:int(v,16) for k,v in re.findall(r'^(\S+)\s+EQU\s+\$([\dA-F]+)',(p/'sym').read_text(),re.M)}
        m = Trace((p/'bin').read_bytes(),ORG,sy,None)
        # The emulator provides instruction semantics. Use LWASM for indexed costs.
        timing = {}
        for line in (p/'lst').read_text().splitlines():
            hit=re.match(r'^([0-9A-F]{4}) [0-9A-F]+ .*?\[(\d+)(?:\+(\d+|\?))?\]',line)
            if hit:
                pc,n,extra=hit.groups()
                timing[int(pc,16)]=(int(n)+int(extra or 0) if extra!='?' else int(n),extra=='?')
        step=m.cpu.get_and_call_next_op
        def tick():
            pc=m.cpu.program_counter.value
            cycles,branch=timing[pc]
            m.time+=cycles
            step()
            if branch and m.cpu.program_counter.value!=pc+4:
                m.time+=1
        m.cpu.get_and_call_next_op=tick
        m.time=0
        m.call('AVB_INIT')
        return m

class Trace(CoCo):
    time=0
    reply=None
    def w_ff20(self,cyc,op,addr,v):
        if hasattr(self,'dac'):
            assert v & 0xfc == self.dac
        self.edges.append(self.time)
        super().w_ff20(cyc,op,addr,v)
    def r_ff22(self,cyc,op,addr):
        if self.reply is None:
            return super().r_ff22(cyc,op,addr)
        elapsed=self.time-self.edges[-1]-self.delay
        if elapsed<0: return 255
        i,bit=divmod(int(elapsed*38400/self.clock),11)
        if i>=len(self.reply) or bit>8: return 255
        if bit==0:return 254
        return 254|((self.reply[i]>>(bit-1))&1)
    def reset(self):
        self.tx.clear()
        self.edges=[]
        self.time=0
        self.reply=None
    def stream(self,name,n):
        self.reset()
        data=bytes(range(n))
        if n:self.mem.load(DATA,data)
        r=self.call(name,b=n,x=DATA,u=0x6789,y=0x3210)
        assert self.tx==data and r['x']==DATA+n and r['b']==0 and r['u']==0x6789 and r['y']==0x3210,r
        return self.time+9
    def query(self,reply,delay,ok):
        self.reset()
        self.reply,self.delay=reply,delay
        result=self.call('AVB_QUERY',a=1,u=0x6789,x=DATA,y=0x3210)
        assert self.tx==fr(1) and result['u']==0x6789 and result['x']==DATA and result['y']==0x3210
        assert result['c']==int(not ok),(delay,reply,result,self.peek(self.s['AVB_RX'],8))
        if ok: assert result['a']==len(reply)-4 and self.peek(self.s['AVB_RX'],len(reply))==reply
        return self.time+9

def test(opts,path,old):
    m=assemble(path,opts,old)
    test_avbdrv1.QSIZE=64
    m.clock=1789772 if 'FAST' in opts else 894886
    name='oldsend' if old else 'AVB_TXBUFF'
    short=m.stream(name,9)
    t=m.stream(name,255)
    print('baseline' if old else 'new',opts,'bytes',m.s['size_end']-ORG,'9-byte cycles',short,'255-byte cycles',t,'cycles/byte',m.edges[10]-m.edges[0])
    assert len(m.edges)==2550
    schedule=[47,46,47,46,47,47,46,47,46] if 'FAST' in opts else [23,24,23,23,24,23,23,23,24]
    if 'AVB_COCO1_TIMING' in opts: schedule[0]+=4
    for i in range(0,len(m.edges),10):
        assert [m.edges[j+1]-m.edges[j] for j in range(i,i+9)]==schedule
    if not old:
        for n in (0,1,2,9,128,254):m.stream(name,n)
        m.reset()
        m.call('AVB_SETDAC',a=0xa4)
        m.dac=0xa4
        m.reset()
        r=m.call('inline',b=9)
        assert m.tx==tone and r['a']==r['b']==255
        m.reset()
        m.call('empty')
        assert not m.tx
        m.call('macros')
        assert m.tx==tone+b'\x80\x81'+fr(0x21)+fr(0x14,*range(8))
    if 'AVB_MINIMAL' in opts:return
    if not old:
        m.call('AVB_PLAY',a=5)
        m.mem.write_byte(m.s['AVB_BUSY'],1)
        m.call('AVB_SERVICE')
        assert m.queue()==b'\x85'
        m.mem.write_byte(m.s['AVB_BUSY'],0)
        m.call('AVB_FLUSH')
        for call,regs,expected in CASES:
            m.call(call,**regs)
            assert m.queue()==expected,call
            m.mem.write_byte(m.s['AVB_TAIL'],m.peek(m.s['AVB_HEAD'])[0])
        m.reset()
        m.call('AVB_PLAY',a=5)
        m.call('AVB_TXBUFF',b=0)
        assert not m.tx and m.queue()==b'\x85'
        m.call('inline',b=9)
        assert m.tx==b'\x85'+tone and not m.queue() and not m.peek(m.s['AVB_BUSY'])[0]
    reply=fr(1,1,4,0x55,0xaa)
    ticks=m.query(reply,m.clock//1000,True)
    print('8-byte query, 1 ms reply delay:',ticks,'cycles',round(ticks*1000/m.clock,3),'ms')
    if old:return
    for i in range(48):
        m.query(fr(1,*range(i%37)),(48 if 'FAST' in opts else 24) + i if 'AVB_PREPARED384' in opts else 180+i,True)
    # Straddle the 256th poll-group boundary, including arrivals between
    # individual CPU cycles. The old normal-speed loop could decode $7E as $BF.
    rollover = 11520 if 'AVB_COCO1_TIMING' in opts else 9472
    for i in range(-8,130):
        m.query(reply,rollover+i+0.25,True)
    for bad in [reply[:-1],reply[:-1]+b'\0',fr(2),b'\x7e\xff'+bytes(38),b'\0'+reply[1:]]:
        m.query(bad,500,False)
    m.query(b"",500,False)
    m.query(reply,500,True)

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--baseline',type=Path)
    args=parser.parse_args()
    for fast in ([],['FAST']):
        if args.baseline:test(fast,args.baseline,True)
        for extra in [[],['AVB_MINIMAL'],['AVB_MINIMAL','AVB_WAKE'],['AVB_RMW','AVB_STOP2','AVB_PREPARED384']]:
            test(fast+extra,HERE/'avbdrv1.asm',False)
    test(['AVB_COCO1_TIMING','AVB_RMW','AVB_STOP2','AVB_PREPARED384'],HERE/'avbdrv1.asm',False)
    print('PASS')
