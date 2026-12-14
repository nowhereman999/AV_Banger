#!/usr/bin/env python3
"""Check generator reproducibility and model-isolated CoCo 1 timing selection.
Requires lwasm; no ROMs, emulator, network or hardware changes.
"""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[1]
def symbols(p):
    return {l.split()[0]:int(l.split()[-1][1:],16) for l in p.read_text().splitlines() if ' EQU $' in l}
def main():
    coco=ROOT/'coco'
    generated=subprocess.check_output(['python3','gen_avbdrv1.py'],cwd=coco)
    assert generated==(coco/'avbdrv1.asm').read_bytes(), 'Regenerate avbdrv1.asm'
    with tempfile.TemporaryDirectory(prefix='avb-coco1-timing-') as tmp:
        w=Path(tmp);results={}
        for fast in (0,1):
            for option in (None,0,1):
                name=f'{fast}-{option}';src=w/(name+'.asm');binary=w/(name+'.bin');sy=w/(name+'.sym')
                text=f' org $2000\nFAST equ {fast}\n'
                if option is not None:text+=f'AVB_COCO1_TIMING equ {option}\n'
                text+=' include "avbdrv1.asm"\ntest_tx AVBTXBITS\ntest_tx_end\ntest_rx AVBRXBITS\ntest_rx_end\n'
                src.write_text(text)
                subprocess.run(['lwasm','--6809','--format=raw','-I'+str(coco),'--output='+str(binary),'--symbol-dump='+str(sy),str(src)],check=True)
                b=binary.read_bytes();s=symbols(sy)
                results[fast,option]={'binary':b,'tx':b[s['test_tx']-0x2000:s['test_tx_end']-0x2000],'rx':b[s['test_rx']-0x2000:s['test_rx_end']-0x2000]}
            assert results[fast,None]['binary']==results[fast,0]['binary'], 'Default must keep original timing'
        assert results[1,0]['binary']==results[1,1]['binary'], 'FAST=1 must ignore CoCo1 option'
        assert results[0,1]['tx']==b'\x12\x12'+results[0,0]['tx'], 'Only two NOPs may extend start; data cadence must stay identical'
        assert results[0,1]['rx']!=results[0,0]['rx'], 'Carry-poll receive timing must be selected with TX fix'
        # Both macros have identical instructions from the first LDA >$FF22 onward.
        marker=b'\xb6\xff\x22'
        a=results[0,0]['rx'];b=results[0,1]['rx']
        assert a[a.index(marker):]==b[b.index(marker):], 'Receive data cadence unexpectedly changed'
    print('PASS: generated source, default compatibility, FAST=1 isolation, exact +4-cycle TX, selected RX timing')
if __name__=='__main__':main()
