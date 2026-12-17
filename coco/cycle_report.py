#!/usr/bin/env python3
"""Static cycle report for the avbdrv1 bit-banger (no hardware, no emulator).
Assembles avbdrv1.asm with lwasm's cycle-count listing for each CPU mode and speed build and
prints the cycles between serial edges (TX writes to $FF20) and between RX samples ($FF22 reads),
plus the baud rate those cycles give at a stated CPU clock. Cycle counts come from lwasm's own
tables (--6809 = 6809 and 6309 emulation mode; --6309 = 6309 NATIVE mode).
  python3 coco/cycle_report.py [--lwasm PATH] [--mhz 0.894886,1.789772]
"""
import argparse, os, re, subprocess, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
def lines(fn):
    out = []
    for l in open(fn, errors='replace'):
        m = re.search(r'[\[(](\d+)(?:\+(\d+))?(\+\?)?[\])]\s{2,}', l)
        if m: out.append((int(m.group(1)) + int(m.group(2) or 0), l[m.end():].strip()))
    return out
def gaps(L, start, edge, stop):
    i = [k for k, (c, s) in enumerate(L) if s.startswith(start)][0]
    res, acc = [], 0
    for c, s in L[i + 1:]:
        acc += c
        if edge in s.replace(' ', ''): res.append(acc); acc = 0
        if s.startswith(stop): break
    return res
def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--lwasm', default=os.environ.get('LWASM', 'lwasm'))
    ap.add_argument('--mhz', default='0.894886,1.789772'); a = ap.parse_args()
    clocks = [float(x) * 1e6 for x in a.mhz.split(',')]
    td = tempfile.mkdtemp()
    w = os.path.join(td, 'w.asm')
    open(w, 'w').write(f' opt c\n opt cd\n org $3000\n include {os.path.join(HERE, "avbdrv1.asm")}\n')
    for fast in (0, 1):
        for cpu, name in (('6809', '6809 / 6309 emulation'), ('6309', '6309 NATIVE')):
            lst = os.path.join(td, f'{cpu}_{fast}.lst')
            subprocess.run([a.lwasm, f'--{cpu}', f'-DFAST={fast}', '-f', 'raw', '-o', os.path.join(td, 'w.bin'),
                            f'--list={lst}', w], check=True)
            L = lines(lst)
            tx = gaps(L, 'stb    >$FF20       ; 5  start bit', 'stb>$FF20', 'leas   1,s')
            rx = gaps(L, 'lbra   avb_rx_end' if fast else 'bra    avb_rx_poll', 'lda>$FF22', 'stb    ,x+')
            beq = [c for c, t in L if t.startswith('beq    avb_rx_got')][0]   # the taken branch out of the poll loop
            poll = [c for c, t in L if 'bita   >$FF22' in t][0]
            k = [i for i, (c, t) in enumerate(L) if t.startswith('decb                ; ... and 13')][0]
            extra = L[k][0] + L[k + 1][0]                                # decb + bne after every 4th poll
            print(f'FAST={fast} build, {name}: TX edge gaps {tx} (sum {sum(tx)} for 9 bit times)')
            print(f'    RX: first sample {rx[0] + beq} cyc after the detecting poll read (incl. taken beq {beq}), '
                  f'then {rx[1:]}; poll read every {poll + beq} cyc (+{extra} after every 4th)')
            for clk in clocks:
                print(f'    at {clk/1e6:.6f} MHz: TX {9*clk/sum(tx):.0f} baud ({(9*clk/sum(tx)/38400-1)*100:+.1f}% vs 38400)')
main()
