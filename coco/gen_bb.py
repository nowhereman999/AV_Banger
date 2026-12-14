#!/usr/bin/env python3
"""Generates mixbb.asm (cycle-counted 6809 bit-banger driver for CoCoMixer).
Re-run after editing: python3 gen_bb.py > mixbb.asm"""
def pad(n, ind='        '):
    assert n >= 2 or n == 0, n
    out = []; k, r = divmod(n, 5)
    if r == 1: k -= 1; out += ['brn    *            ; 3', 'brn    *            ; 3']
    elif r == 2: out += ['nop                 ; 2']
    elif r == 3: out += ['brn    *            ; 3']
    elif r == 4: out += ['nop                 ; 2', 'nop                 ; 2']
    out = ['lbrn   *            ; 5'] * k + out
    return '\n'.join(ind + o for o in out) + f'\n{ind}; ---- pad {n} cycles\n' if out else ''
CPB = {0: 894886 / 38400, 1: 1789772 / 38400}
def sched(cpb, offset=0.0, n=9):
    t = [round(cpb * (k + 1) + offset) for k in range(n)]
    return [t[0]] + [t[i] - t[i-1] for i in range(1, n)], t
def tx(fast):
    iv, t = sched(CPB[fast]); s = []
    for i in range(8):
        s.append(f'''        ; bit {i}: edge at {t[i]} cyc from start edge (ideal {CPB[fast]*(i+1):.2f})
        clrb                ; 2
        lsra                ; 2  C = data bit {i}
        rolb                ; 2  B = 0000000C
        lslb                ; 2  B = 000000C0 -> $FF20 bit1
{pad(iv[i]-13)}        stb    >$FF20       ; 5  (write on last cycle) interval {iv[i]}
''')
    s.append(f'''        ; stop bit: edge at {t[8]} cyc (ideal {CPB[fast]*9:.2f})
        ldb    #2           ; 2  mark
{pad(iv[8]-7)}        stb    >$FF20       ; 5  interval {iv[8]}
''')
    worst = max(abs(t[i] - CPB[fast]*(i+1)) for i in range(9))
    hdr = (f'; TX schedule (cycles between edges): {iv}\n'
           f';   total {t[8]} cycles for 9 bit-times -> {9*(894886*(fast+1))/t[8]:.0f} baud '
           f'({(9*(894886*(fast+1))/t[8]/38400-1)*100:+.2f}%), worst edge error {worst:.2f} cyc '
           f'= {worst/CPB[fast]*100:.1f}% of a bit\n')
    return hdr + ''.join(s)
def rx(fast):
    cpb = CPB[fast]
    first = round(1.5 * cpb - 4.5)       # avg start-detect lag ~4.5 cyc (8/8/8/13 poll gaps)
    iv, t = sched(cpb, 0.5 * cpb - 4.5, 8)
    s = [f'''        ; start edge seen (poll gap 8..13 cyc, avg lag ~4.5); sample bit 0 at ~1.5 bit
        ; first sample read {first} cyc after detecting read (ideal {1.5*cpb:.1f} after edge)
{pad(first - 8)}        lda    >$FF22       ; 5  sample bit 0
''']
    for i in range(1, 8):
        s.append(f'''        lsra                ; 2  C = bit {i-1}
        rorb                ; 2  shift in LSB-first
{pad(iv[i] - 9)}        lda    >$FF22       ; 5  sample bit {i}, interval {iv[i]}
''')
    s.append('''        lsra                ; 2
        rorb                ; 2  B = received byte
''')
    return f'; RX sample intervals: {iv[1:]}\n' + ''.join(s)

print(open('mixbb_head.inc').read().rstrip())
print('        ifeq   FAST')
print('; ======== 0.89 MHz (CoCo 1/2/3 normal speed): 23.30 cycles/bit ========')
print('TXBITS  macro'); print(tx(0)); print('        endm')
print('RXBITS  macro'); print(rx(0)); print('        endm')
print('        else')
print('; ======== 1.79 MHz (CoCo 3 POKE 65497,0): 46.61 cycles/bit ========')
print('TXBITS  macro'); print(tx(1)); print('        endm')
print('RXBITS  macro'); print(rx(1)); print('        endm')
print('        endc')
print(open('mixbb_body.inc').read().rstrip())
