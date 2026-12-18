"""Minimum-byte serial delays for the 6809 and 6309 emulation mode.

Shared by gen_avbdrv.py and gen_avbdrv1.py. Each delay must preserve
the registers and condition codes between adjacent bit operations.
"""

# Cycles, bytes, assembly. Prefer longer instructions for otherwise equal
# sequences to preserve the existing avbdrv1.asm output.
# PSHS #0 (PenguinOfEvil and DarrenA), LEAU ,U++ (DarrenA).
OPS = (
    (8, 2, 'exg    a,a'),
    (7, 2, 'leau   ,u++'),
    (6, 2, 'tfr    a,a'),
    (5, 2, 'pshs   #0'),
    (4, 2, 'leau   ,u'),
    (3, 2, 'brn    *'),
    (2, 1, 'nop'),
)


def pad(n, ind='        '):
    """Minimize encoded size first, then instruction count, at exactly n cycles."""
    if n < 0 or n == 1:
        raise ValueError(f"Cannot pad {n} cycles")
    if not n:
        return ''
    best = {0: (0, 0, [])}
    for total in range(2, n + 1):
        choices = []
        for cycles, width, op in OPS:
            if total - cycles in best:
                size, count, tail = best[total - cycles]
                choices.append((size + width, count + 1, [(op, cycles)] + tail))
        best[total] = min(choices, key=lambda x: x[:2])
    lines = [f'{ind}{op:20}; {cycles}' for op, cycles in best[n][2]]
    lines.append(f'{ind}; ---- pad {n} cycles')
    return '\n'.join(lines) + '\n'
