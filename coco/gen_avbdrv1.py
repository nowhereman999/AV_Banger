#!/usr/bin/env python3
"""Generates avbdrv1.asm (AV_Banger 1.0 game driver) from avbdrv1_head.inc + avbdrv1_body.inc.
Re-run after editing: python3 gen_avbdrv1.py > avbdrv1.asm.
AVB_COCO1_TIMING opts into the qualified CoCo 1 start and receive timing.
TX differs from gen_bb.py: every edge writes  (DAC shadow & $FC) | bit<<1  to $FF20,
so the 6-bit DAC keeps its level while a byte is sent."""
def pad(n, ind='        '):
    assert n >= 2 or n == 0, n
    # Shortest 6809 encoding for each exact delay. Tie-break on instruction count.
    # PSHS #0 (PenguinOfEvil and DarrenA), LEAU ,U++ (DarrenA).
    ops = {8:'exg    a,a', 7:'leau   ,u++', 6:'tfr    a,a', 5:'pshs   #0',
           4:'leau   ,u', 3:'brn    *', 2:'nop'}
    best = {0:(0,0,[])}
    for total in range(2,n+1):
        choices = []
        for cycles in ops:
            if total-cycles in best:
                size,count,seq = best[total-cycles]
                choices.append((size+(1 if cycles==2 else 2),count+1,[cycles]+seq))
        best[total] = min(choices, key=lambda x:x[:2])
    out = [f'{ops[c]:20}; {c}' for c in best[n][2]]
    return '\n'.join(ind + o for o in out) + f'\n{ind}; ---- pad {n} cycles\n' if out else ''
CPB = {0: 894886 / 38400, 1: 1789772 / 38400}
def sched(cpb, offset=0.0, n=9):
    t = [round(cpb * (k + 1) + offset) for k in range(n)]
    return [t[0]] + [t[i] - t[i-1] for i in range(1, n)], t
def tx(fast):
    iv, t = sched(CPB[fast]); s = []
    for i in range(8):
        s.append(f'''        ; bit {i}: edge at {t[i]} cyc from start edge (ideal {CPB[fast]*(i+1):.2f})
        ldb    ,s           ; 4  B = DAC>>1 (bit0 = 0)
        lsra                ; 2  C = data bit {i}
        adcb   #0           ; 2  B bit0 = C
        lslb                ; 2  B = DAC | bit<<1
{pad(iv[i]-15)}        stb    >$FF20       ; 5  (write on last cycle) interval {iv[i]}
''')
    s.append(f'''        ; stop bit: edge at {t[8]} cyc (ideal {CPB[fast]*9:.2f})
        ldb    ,s           ; 4
        lslb                ; 2
        orb    #2           ; 2  mark
{pad(iv[8]-13)}        stb    >$FF20       ; 5  interval {iv[8]}
''')
    worst = max(abs(t[i] - CPB[fast]*(i+1)) for i in range(9))
    hdr = (f'; TX schedule (cycles between edges): {iv}\n'
           f';   total {t[8]} cycles for 9 bit-times -> {9*(894886*(fast+1))/t[8]:.0f} baud '
           f'({(9*(894886*(fast+1))/t[8]/38400-1)*100:+.2f}%), worst edge error {worst:.2f} cyc\n')
    if fast == 0:
        hdr += ('; AVB_COCO1_TIMING adds 4 cycles to the start only: 214 cycles to stop.\n'
                '; Schedule/comments below are the unchanged default; enabled edges are +4.\n'
                '        ifne AVB_COCO1_TIMING\n'
                '        nop                 ; 2\n'
                '        nop                 ; 2\n'
                '        endc\n')
    return hdr + ''.join(s)
def rx(fast):
    cpb = CPB[fast]
    first = round(1.5 * cpb - 4.5)
    iv, t = sched(cpb, 0.5 * cpb - 4.5, 8)
    initial = pad(first - 8)
    if fast == 0:
        initial = ('        ifne AVB_COCO1_TIMING\n' + pad(15)
                   + '        else\n' + initial + '        endc\n')
    s = [f'''{initial}        lda    >$FF22       ; 5  sample bit 0
''']
    for i in range(1, 8):
        s.append(f'''        lsra                ; 2
        rorb                ; 2
{pad(iv[i] - 9)}        lda    >$FF22       ; 5  sample bit {i}, interval {iv[i]}
''')
    s.append('''        lsra                ; 2
        rorb                ; 2  B = received byte
''')
    return f'; RX sample intervals: {iv[1:]}\n' + ''.join(s)

print(open('avbdrv1_head.inc').read().rstrip())
print('        ifeq   FAST')
print('; ======== 0.89 MHz: 23.30 cycles/bit ========')
print('AVBTXBITS macro'); print(tx(0)); print('        endm')
print('AVBRXBITS macro'); print(rx(0)); print('        endm')
print('        else')
print('; ======== 1.79 MHz (CoCo 3 POKE 65497,0): 46.61 cycles/bit ========')
print('AVBTXBITS macro'); print(tx(1)); print('        endm')
print('AVBRXBITS macro'); print(rx(1)); print('        endm')
print('        endc')
body = open('avbdrv1_body.inc').read().rstrip()
for hold in (47,94):
    body = body.replace(f'        @PAD{hold}', pad(hold).rstrip())
print(body)
