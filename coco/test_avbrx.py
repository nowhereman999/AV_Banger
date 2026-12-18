#!/usr/bin/env python3
"""test_avbrx.py - the AVBRX BASIC answer helper in a cycle-exact CoCo 3 (patched XRoar, -serial-fd).
GPL-2.0-or-later. No Tandy ROM: a self-written test ROM (coco/avbrxrom.py) plays the BASIC program
(PRINT #-2 timing from $95-$96, USR through stubbed INTCNV/GIVABF) and this script plays the Pi:
after each question line it answers like avbangerd does in BASIC mode (20 ms, FF, 7E 08 13 words chk)
or misbehaves on purpose. Covers 600 and 9600 baud at 0.89 MHz and at 1.79 MHz (POKE 65497, N 7/179),
extra FF preamble, a late answer, a bad checksum and no answer at all. Silent (-ao null).

  python3 coco/test_avbrx.py [--xroar PATH] [--lwasm PATH]
"""
import argparse, os, socket, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from avbrxrom import build_rom, assemble_helper

FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}"); sys.stdout.flush()
    if not ok: FAILS.append(name)

def frame(words, cmd=0x13):
    d = b''.join((w & 0xFFFF).to_bytes(2, 'big') for w in words)
    body = bytes([len(d), cmd]) + d
    return b'\x7e' + body + bytes([(-sum(body)) & 0xFF])

def hexw(words): return '=' + ','.join(f'{w & 0xFFFF:04X}' for w in (list(words) + [0] * 16)[:16])
NONE = hexw([-32768, 0, 0, 0])
# (name, delay s, preamble FFs, bytes or None, expected line)
CASES = [
    ('good', 0.02, 1, frame([123, -5, 7, 0x1F]), hexw([123, -5, 7, 0x1F])),
    ('3 x FF, 40 ms', 0.04, 3, frame([1, 2, 3, 4]), hexw([1, 2, 3, 4])),
    ('bad checksum', 0.02, 1, frame([9, 9, 9, 9])[:-1] + b'\x00', NONE),
    ('no answer', None, 0, None, NONE),
    ('late (300 ms)', 0.3, 1, frame([-1, 32767, -32768, 255]), hexw([-1, 32767, -32768, 255])),
    ('all bits', 0.02, 1, frame([0x55AA, 0x0FF0, 0x7E7E, 0x00FF]), hexw([0x55AA, 0x0FF0, 0x7E7E, 0x00FF])),
    ('LOAD answer (frame 18)', 0.02, 1, frame([1500, -200, 32767, -32768], 0x18), hexw([1500, -200, 32767, -32768])),
    ('SAVE answer (frame 16)', 0.02, 1, frame([0, 10, 2, 0], 0x16), hexw([0, 10, 2, 0])),
    # REV-8: 16-word answers (HISCORE i: 1234 'ALEX', place 1 of 3), then shorter ones leave no old words behind
    ('HISCORE answer, 16 words (frame 1D)', 0.02, 1, frame([0, 1234, 4, 71, 76, 69, 78, 0, 0, 0, 0, 0, 0, 1, 3, 0], 0x1D), hexw([0, 1234, 4, 71, 76, 69, 78, 0, 0, 0, 0, 0, 0, 1, 3, 0])),
    ('GAME answer after it (frame 1C): words 4-15 are 0', 0.02, 1, frame([0, 2, 62, 3], 0x1C), hexw([0, 2, 62, 3])),
    ('16 words of all bits', 0.02, 2, frame([0x55AA, -1, 0x7E7E, 0x00FF] * 4, 0x1D), hexw([0x55AA, -1, 0x7E7E, 0x00FF] * 4)),
    ('no answer after a long one: 8000 then 0s', None, 0, None, NONE),
    ('17 words (too long): no answer', 0.02, 1, frame(list(range(17)), 0x1D), NONE),
]
CONFIGS = [('0.89 MHz 9600', 0, 1), ('0.89 MHz 600', 0, 87), ('1.79 MHz 9600', 1, 7), ('1.79 MHz 600', 1, 179)]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--xroar', default='/workspace/xroar/src/xroar')
    ap.add_argument('--lwasm', default=os.environ.get('LWASM', '/workspace/tools/bin/lwasm'))
    a = ap.parse_args()
    helper = assemble_helper(os.path.join(HERE, 'basic', 'AVBRX.ASM'), a.lwasm)
    check('AVBRX assembles', 0 < len(helper) < 512, f'{len(helper)} bytes')
    check('AVBRX is 303 bytes (REV-8, 16 words)', len(helper) == 303, f'{len(helper)}')
    import glob, avbrx_data                                        # every sample carries the current helper
    for bas in sorted(glob.glob(os.path.join(HERE, 'basic', '*.BAS'))):
        lines = open(bas).read().splitlines()
        if any('AVBRX ANSWER READER' in l for l in lines):
            check(f'{os.path.basename(bas)} DATA = AVBRX.ASM', avbrx_data.data_of(lines) == helper and avbrx_data.block(helper)[2] in lines)
    script = [('wait', 300)]   # let XRoar settle before the first character
    for _, fast, n in CONFIGS:
        script += [('speed', fast, n), ('say', 'BASIC MODE')]   # like BASIC: a first line the speed detection may eat
        for _ in CASES: script.append(('ask', 'Q'))
    rom = build_rom(helper, script, a.lwasm)
    s1, s2 = socket.socketpair()
    env = dict(os.environ, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy', XROAR_SERIAL_PRINTER_READY='1')
    x = subprocess.Popen([a.xroar, '-c', '/dev/null', '-no-config-auto-save', '-ui', 'null', '-ao', 'null', '-machine', 'coco3', '-extbas', rom, '-no-cart',
                          '-serial-fd', str(s2.fileno())], pass_fds=(s2.fileno(),), stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
    s2.close()
    want = [(cfg, c) for cfg in CONFIGS for c in CASES]
    got, buf, k, deadline = [], b'', 0, time.time() + 120
    s1.settimeout(0.05)
    try:
        while len(got) < len(want) and time.time() < deadline and x.poll() is None:
            try: chunk = s1.recv(64)
            except socket.timeout: continue
            if not chunk: break
            buf += chunk
            while b'\r' in buf:
                line, buf = buf.split(b'\r', 1); line = line.decode('latin1')
                if line == 'Q':
                    (_, case) = want[k]; k += 1
                    name, delay, ffs, data, _exp = case
                    if data is not None:
                        time.sleep(delay); s1.sendall(b'\xff' * ffs + data)
                elif line.startswith('='):
                    got.append(line)
                    (cfg, case) = want[len(got) - 1]
                    check(f'{cfg[0]}: {case[0]}', line == case[4], f'{line} (want {case[4]})')
    finally:
        x.terminate()
        try: x.wait(timeout=3)
        except subprocess.TimeoutExpired: x.kill(); x.wait()
        s1.close()
    check('every question answered', len(got) == len(want), f'{len(got)}/{len(want)}')
    print('ALL PASS' if not FAILS else f'FAILED: {FAILS}')
    return 1 if FAILS else 0

if __name__ == '__main__':
    sys.exit(main())
