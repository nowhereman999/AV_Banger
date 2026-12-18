#!/usr/bin/env python3
"""Check generated drivers and 6809 serial timing and padding with lwasm."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
# Baseline from the original assembly. TX is relative to the start edge.
# RX includes the taken BEQ after the poll that found the start bit.
TX = ((23, 24, 23, 23, 24, 23, 23, 23, 24), (47, 46, 47, 46, 47, 47, 46, 47, 46))
RX = ((30, 24, 23, 23, 24, 23, 23, 24), (65, 47, 47, 46, 47, 46, 47, 47))
PADS = {'12': 2, '21FE': 3, '33C4': 4, '3400': 5, '1F88': 6, '33C1': 7, '1E88': 8}
LINE = re.compile(r'^[0-9A-F]{4} ([0-9A-F]+)\s+\(\s*(?:AVB)?([TR]X)BITS\):\d+\s+\[(\d+)(?:\+(\d+))?\]', re.M)


def minimum(cycles):
    # Each pair of bytes supplies at most 8 cycles. One spare byte
    # can add only a NOP. A 9-cycle delay uses 7 + 2.
    pairs, rest = divmod(cycles, 8)
    return 2 * pairs + (0 if not rest else 1 if rest <= 2 else 2)


def check_listing(listing, fast):
    elapsed = {'TX': 0, 'RX': 3}
    intervals = {'TX': [], 'RX': []}
    size = cycles = runs = 0
    for code, direction, base, extra in LINE.findall(listing):
        cost = int(base) + int(extra or 0)
        elapsed[direction] += cost
        if code in PADS:
            assert cost == PADS[code], (code, cost)
            size += len(code) // 2
            cycles += cost
            continue
        if cycles:
            assert size == minimum(cycles), (direction, cycles, size)
            size = cycles = 0
            runs += 1
        if code == {'TX': 'F7FF20', 'RX': 'B6FF22'}[direction]:
            intervals[direction].append(elapsed[direction])
            elapsed[direction] = 0
    assert runs == 17 and not cycles, runs
    assert tuple(intervals['TX']) == TX[fast], intervals
    assert tuple(intervals['RX']) == RX[fast], intervals


def check_fixed(listing, source, expected):
    # Check emitted machine code, excluding other files and expanded macros.
    pattern = r'^[0-9A-F]{4} ([0-9A-F]+)\s+\([^)]*' + re.escape(source) + r'\):\d+\s+\[(\d+)(?:\+(\d+))?\]'
    runs = []
    size = cycles = 0
    for code, base, extra in re.findall(pattern, listing, re.M):
        if code in PADS:
            assert int(base) + int(extra or 0) == PADS[code]
            size += len(code) // 2
            cycles += PADS[code]
        elif cycles:
            assert size == minimum(cycles), (source, cycles, size)
            runs.append(cycles)
            size = cycles = 0
    assert runs == expected, (source, runs, expected)
    print(f'PASS {source}  {len(runs)} fixed delays at minimum size')


def check_wire(image, symbols, mix):
    # Reuse the offline PIA callbacks. MC6809 checks logic, lwasm checks timing.
    from test_avbdrv1 import CoCo
    syms = {s: int(v, 16) for s, v in re.findall(r'^(\S+) EQU \$([A-F0-9]+)', symbols, re.M)}
    if mix:
        # MIXBB uses two ORGs. Load both DECB blocks at their actual addresses.
        mem = bytearray(0x8000)
        while image[0] == 0:
            size = int.from_bytes(image[1:3], 'big')
            addr = int.from_bytes(image[3:5], 'big')
            mem[addr:addr+size] = image[5:5+size]
            image = image[5+size:]
        assert len(image) == 5 and image[0] == 255
        image = mem[0x3000:0x4000]
    coco = CoCo(image, 0x3000, syms, None)
    for i in range(256):
        dac = (i & 0xFC) | 2
        coco.ff20 = dac
        if not mix:
            coco.mem.write_byte(syms['AVB_DAC'], dac)
        args = dict(a=i, b=i ^ 0x55, x=0x1234, y=0x5678, u=0xFFFF - i)
        out = coco.call('TXBYTE' if mix else 'AVB_TXBYTE', **args)
        assert all(out[k] == v for k, v in args.items()) and not out['c'], (args, out)
        assert coco.ff20 == (2 if mix else dac) and not coco.txw, i
    assert coco.tx == bytes(range(256))
    for i in range(256):
        coco.rx_bits.append(0)
        coco.rx_bits.extend((i >> j) & 1 for j in range(8))
    args = dict(a=10, b=222, x=0x5000, y=256, u=0xFFFF)
    out = coco.call('RXN' if mix else 'avb_rxn', **args)
    assert all(out[k] == v for k, v in args.items()) and not out['c'], (args, out)
    assert coco.peek(0x5000, 256) == bytes(range(256)) and not coco.rx_bits
    print('PASS all 256 byte values in both directions, registers and DAC')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--wire', action='store_true', help='Also run offline MC6809 byte tests')
    args = parser.parse_args()
    for name in ('avbdrv', 'avbdrv1', 'mixbb'):
        generator = 'bb' if name == 'mixbb' else name
        generated = subprocess.check_output([sys.executable, f'gen_{generator}.py'], cwd=HERE)
        assert generated == (HERE / f'{name}.asm').read_bytes(), f'Stale {name}.asm'
    with tempfile.TemporaryDirectory() as folder:
        wrapper = Path(folder) / 'check.asm'
        listing = wrapper.with_suffix('.lst')
        symbols = wrapper.with_suffix('.sym')
        image = wrapper.with_suffix('.bin')
        def assemble(source, *options, mode='raw'):
            wrapper.write_text(' opt c\n opt cd\n' + source + '\n')
            subprocess.run([os.environ.get('LWASM', 'lwasm'), '--6809', '-I', HERE, '-f', mode,
                            *options, f'--list={listing}', f'--symbol-dump={symbols}',
                            '-o', image, wrapper], cwd=HERE, check=True)
            return listing.read_text()

        for fast in (0, 1):
            for name, rmw in [('avbdrv', 0), ('avbdrv', 1), ('avbdrv1', 0), ('mixbb', 0)]:
                mix = name == 'mixbb'
                origin = '' if mix else ' org $3000\n'
                text = assemble(origin + f' include "{name}.asm"', f'-DFAST={fast}',
                                f'-DAVB_RMW={rmw}', mode='decb' if mix else 'raw')
                check_listing(text, fast)
                if args.wire and name != 'avbdrv1':
                    check_wire(image.read_bytes(), symbols.read_text(), mix)
                print(f'PASS {name} FAST={fast} AVB_RMW={rmw}  {image.stat().st_size} bytes, '
                      '9 TX edges, 8 RX samples, 17 minimum-size delays')

        tx = [5, 4] * 4 + [5]
        rx = [7, 8] * 4
        check_fixed(assemble(' include "basic/AVBRX.ASM"'), 'AVBRX.ASM', [47, 27])
        check_fixed(assemble(' include "fastprint3.asm"'), 'fastprint3.asm', tx + [9] + rx[1:])
        check_fixed(assemble(''' org $2000
AVB_RX equ $4000
AVB_RXN equ $4100
rx_count equ $4101
avb_rxv equ $4102
AVB_TXBYTE equ $4105
 include "legacy/uart57600.inc"'''), 'uart57600.inc', tx + [36] + rx)


if __name__ == '__main__':
    main()
