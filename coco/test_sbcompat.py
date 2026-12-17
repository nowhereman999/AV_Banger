#!/usr/bin/env python3
"""test_sbcompat.py - checks the SoundBanger -> AV_Banger rename shims (no emulator, no daemon, silent).

  LWASM=lwasm python3 coco/test_sbcompat.py

* sbdrv1.asm (wrapper) builds byte-for-byte like avbdrv1.asm, incl. the low-origin build
  (ORG $0010, SETDP $3E: 1827 bytes / sha256 f21a73d7... at 0.89 MHz, 1905 / 9a0f73d2... FAST)
* the old SB_* flags give the same bytes as the AVB_* flags
* every AVB_* label has an SB_* equate of the same value; SBPRESET works; SB_QSIZE set before the include works
* sbdrv.asm + sbgame.inc (0.5 driver wrappers) build like avbdrv.asm + avbgame.inc
"""
import hashlib, os, re, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
L = os.environ.get('LWASM', 'lwasm')
N = [0, 0]
def check(name, ok, info=''):
    N[0 if ok else 1] += 1; print(('PASS  ' if ok else 'FAIL  ') + name + (f'  {info}' if info and not ok else ''))
td = tempfile.mkdtemp(prefix='avbcompat-')
def asm(name, text, *flags, fmt='raw'):
    src = os.path.join(td, name + '.asm'); open(src, 'w').write(text)
    out, sym = src[:-4] + '.bin', src[:-4] + '.sym'
    r = subprocess.run([L, '-9', '-f', fmt, *flags, '--symbol-dump=' + sym, '-o', out, src], capture_output=True, text=True)
    if r.returncode: return None, {}
    d = {}
    for line in open(sym):
        m = re.match(r'(\S+)\s+(?:EQU|equ)\s+\$([0-9A-Fa-f]+)', line)
        if m: d[m.group(1)] = int(m.group(2), 16)
    return open(out, 'rb').read(), d
inc = lambda f: f' include "{HERE}/{f}"\n'
for fast, want in ((0, ('f21a73d7f278eb90', 1827)), (1, ('9a0f73d2138b58bf', 1905))):
    F = f'-DFAST={fast}'; tag = 'FAST' if fast else '0.89 MHz'
    cw = lambda f: f' ORG $0010\n SETDP $3E\nS:\n{inc(f)}E:\n END\n'
    a, _ = asm(f'cwn{fast}', cw('avbdrv1.asm'), F); b, _ = asm(f'cwo{fast}', cw('sbdrv1.asm'), F)
    ha = hashlib.sha256(a or b'').hexdigest()
    check(f'{tag}: avbdrv1.asm low-origin build = {want[1]} bytes, sha256 {want[0]}...', a and len(a) == want[1] and ha.startswith(want[0]), f'{len(a or b"")} {ha[:16]}')
    check(f'{tag}: sbdrv1.asm wrapper builds the same bytes', a is not None and a == b)
    fl = ['PRESETS=1', 'WAKE=1', 'OUTS=1', 'RMW=1', 'QSIZE=128']
    body = f' org $3000\n{inc("avbdrv1.asm")} end\n'
    n, sn = asm(f'fn{fast}', body, F, *['-DAVB_' + x for x in fl])
    o, so = asm(f'fo{fast}', body, F, *['-DSB_' + x for x in fl])
    check(f'{tag}: old SB_* flags = new AVB_* flags (all options on)', n is not None and n == o and so.get('AVB_QSIZE') == 128)
    w, sw = asm(f'fw{fast}', f' org $3000\n{inc("sbdrv1.asm")} end\n', F, *['-DSB_' + x for x in fl])
    pub = [k for k in sw if k.startswith('AVB_')]
    flags = {'AVB_' + x.split('=')[0] for x in fl}   # set with -DSB_x on the command line here
    miss = [k for k in pub if k not in flags and sw.get('SB_' + k[4:]) != sw[k]]
    check(f'{tag}: wrapper defines SB_x = AVB_x for all {len(pub)} AVB_* labels', w == n and pub and not miss, miss[:5])
    caller = lambda p, f: (f' org $3000\nSTART lbsr {p}_INIT\n lbsr {p}_DETECT\n lda #1\n lbsr {p}_PLAY\n lbsr {p}_SERVICE\n'
                           f' ldb {p}_HEAD\n cmpb {p}_TAIL\n lda #3\n ldb #200\n lbsr {p}_PLAYV\n'
                           f' bra START\n{inc(f)}SETUP {p}PRESET 0,{p}_P_COCOPSG\n rts\n end\n')   # a macro must follow its definition
    x, _ = asm(f'cn{fast}', caller('AVB', 'avbdrv1.asm'), F, '-DAVB_PRESETS=1')
    y, _ = asm(f'co{fast}', caller('SB', 'sbdrv1.asm'), F, '-DSB_PRESETS=1')
    check(f'{tag}: a program using SB_INIT/SB_PLAY/SB_HEAD/SBPRESET... via sbdrv1.asm = the AVB_ version', x is not None and x == y)
    q1, _ = asm(f'qn{fast}', f' org $3000\nAVB_QSIZE equ 128\n{inc("avbdrv1.asm")} end\n', F)
    q2, _ = asm(f'qo{fast}', f' org $3000\nSB_QSIZE equ 128\n{inc("sbdrv1.asm")} end\n', F)
    check(f'{tag}: SB_QSIZE equ 128 before include sbdrv1.asm = AVB_QSIZE 128', q1 is not None and q1 == q2)
    g1, s1 = asm(f'gn{fast}', f' org $3000\n{inc("avbdrv.asm")}{inc("avbgame.inc")} end\n', F)
    g2, s2 = asm(f'go{fast}', f' org $3000\n{inc("sbdrv.asm")}{inc("sbgame.inc")} end\n', F)
    pub = [k for k in s2 if k.startswith('AVB_')]
    check(f'{tag}: sbdrv.asm + sbgame.inc wrappers = avbdrv.asm + avbgame.inc, SB_* aliases complete',
          g1 is not None and g1 == g2 and all(s2.get('SB_' + k[4:]) == s2[k] for k in pub))
print(f'{"ALL PASS" if not N[1] else "RESULT: FAILURES"} ({N[0]} passed, {N[1]} failed)')
sys.exit(1 if N[1] else 0)
