"""Run the assembled optional video entry points on MC6809 without a daemon."""
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory
from test_avbdrv1 import CoCo, QSIZE, fr

here = Path(__file__).resolve().parent
with TemporaryDirectory() as tmp:
    d = Path(tmp)
    source = d/'demo.asm'
    source.write_text(f' org $3000\nAVB_QSIZE equ {QSIZE}\n include "{here}/avbdrv1.asm"\n end\n')
    for fast in (0,1):
        subprocess.run([os.environ.get('LWASM','lwasm'), '-9','-r',f'-DFAST={fast}',
                        '-DAVB_VIDEO=1',f'--symbol-dump={d}/symbols','-o',d/'code',source],check=True)
        symbols = {k:int(v,16) for k,v in re.findall(r'^(\S+)\s+EQU\s+\$([\dA-F]+)',
                    (d/'symbols').read_text(), re.I|re.M)}
        m = CoCo((d/'code').read_bytes(),0x3000,symbols,None)
        m.call('AVB_INIT')
        data = 0x4800
        for routine, args, payload, expected in [
            ('AVB_VCMD',dict(b=2,x=data),bytes([1,2]),bytes([0x40,1,2])),
            ('AVB_VDATA',dict(b=2,x=data),b'\x80A',b'\x41\x02\x80A'),
            ('AVB_VTEXT',dict(a=2,b=3,x=data),b'ABC\0',b'\x41\x06\x81\x02\x03ABC'),
            ('AVB_VNUM',dict(a=4,x=0x1234),b'',bytes([0x47,4,0x12,0x34])),
            ('AVB_VCOMMIT',{},b'',b'\x45')]:
            if payload: m.mem.load(data,payload)
            assert m.call(routine,**args)['c']==0 and m.queue()==expected, routine
            m.tx.clear()
            m.call('AVB_FLUSH')
            assert bytes(m.tx)==expected and not m.queue()
        for routine,op,reply in [('AVB_CAPS2',13,bytes([0,3])),
                                 ('AVB_VINFO',14,bytes([2,2,1,64,0,180]+[0]*8))]:
            m.tx.clear()
            for byte in fr(op,*reply):
                m.rx_bits.extend([0]+[(byte>>bit)&1 for bit in range(8)])
            result=m.call(routine)
            assert not result['c'] and bytes(m.tx)==fr(op), routine
            if op==13: assert result['x']==3
            else: assert result['a']==14 and m.peek(symbols['AVB_RX']+3,14)==reply
        assert m.call('AVB_VDATA',b=0,x=data)['c']==1 and not m.queue()
        assert m.call('AVB_VDATA',b=128,x=data)['c']==1 and not m.queue()
print('PASS all seven video calls at both driver speeds, wire bytes, framed replies, and queue rejection')
