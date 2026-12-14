#!/usr/bin/env python3
"""test_listen_speed.py - REV-11: BASIC listening after a BASIC session idles out, on a USB serial adapter
(GPL-2.0-or-later). No hardware, no sound.

The bug (the test CoCo 3, 28 Nov 2026): a BASIC session at 600 baud (ROUTE 0,8) idled out; the Pi then listened
at 600 around each READY pulse.  AVBHIT switches BASIC to 9600 (POKE 150,1) and sends BASIC MODE + WHERE 0:
the 9600 text read at 600 was lost, the Pi never saw the line, the CoCo printed NO ANSWER.  Only RESET helped.

Uses the bit-level co-simulation of test_basic.py (src/avbmode.c as a shared library, real waveforms, USB
adapter models).  Run:  python3 tools/test_listen_speed.py [-v]
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_basic as tb
from test_basic import Sim, Basic, run_actor, check, FAILS

MODELS = ('exact', 'first', 'long', 'late', 'drop')
WHERE = ('frame', 0x13, bytes([0, 0, 0, 0]))
WAIT_MS = 17000          # pause between sessions: longer than BASIC idle (15 s)
FAST_MS = 1200           # a CoCo program waits about this long for a reply: WHERE must be through by then
SLOW_MS = {'long': 2200}  # the 'long' adapter model hides every low run under 4 bits at 600 baud: each lost first letter costs a READY pulse

def session(model, k, speeds, lines, misread=None, silent=None):
    """one Basic() run per speed, separated by a pause longer than BASIC idle; returns the sim and, for the
    last session, the time its program started (ms).  k = 0.. shifts the phase against the READY pulses."""
    sim = Sim(usb=model, seed=k, misread=misread, silent=silent); t = 37 + 61 * k + 7.3 * k
    for baud, ln in zip(speeds, lines):
        t0 = t
        b = Basic(ln, baud, start_ms=t); sim.run(t, [b]); run_actor(sim, b, t + 12000)
        t = sim.now / 1000 + WAIT_MS + 7.3 * k
    return sim, t0

def lat(sim, t0, cmd):
    """ms from the program start until the command arrived (None = never)"""
    for c, t in zip(sim.proto.cmds, sim.cmd_t):
        if c == cmd and t >= t0: return t - t0
    return None

def case(name, speeds, lines, first, second, nphase=6, misread=None, models=MODELS, silent=None):
    """second (the line after the first) must arrive promptly in every model and phase; the first line's
    command (whole or with letters restored) is a bonus only counted when `first` is not None"""
    bad = []; worst = 0
    for model in models:
        for k in range(nphase):
            sim, t0 = session(model, k, speeds, lines, misread, silent)
            l = lat(sim, t0, second)
            if l is None or l > SLOW_MS.get(model, FAST_MS): bad.append((model, k, l, [c for c in sim.proto.cmds][-3:]))
            else: worst = max(worst, l)
    check(name, not bad, f'{len(bad)} bad of {len(models) * nphase}, slowest {worst:.0f} ms: {bad[:2]}')

def main():
    # 600 session, idle, then the AVBHIT sequence at 9600: BASIC MODE + WHERE 0 right behind it
    for mr, tag in ((None, ''), (9600, ' (adapter misreads the 9600 text as a printable letter + FF bytes)')):
        case('USB 600 session, idle, then 9600 "BASIC MODE" + "WHERE 0": WHERE runs at once' + tag,
             (600, 9600), (['BASIC MODE', 'S5'], ['BASIC MODE', 'WHERE 0']), None, WHERE, misread=mr)
    # REV-12 (Field test 10:43): the adapter may not report 9600 text at 600 at all (silent): the listening window must not be the only
    # way in. AVBSAVE: 600 ROUTE, idle, then 9600 BASIC MODE, ~4 s of POKEs, then GAME: the GAME query must run.
    for sl in (9600,):
        bad = []
        for model in ('exact', 'first', 'long', 'late', 'drop'):
            for k in range(6):
                sim = Sim(usb=model, seed=k); t = 37 + 61 * k + 7.3 * k
                b = Basic(['ROUTE 0,8'], 600, start_ms=t); sim.run(t, [b]); run_actor(sim, b, t + 12000)
                t = sim.now / 1000 + WAIT_MS + 7.3 * k; sim.silent = sl      # from here on the CoCo talks at 9600
                b = Basic(['BASIC MODE'], 9600, start_ms=t); sim.run(t, [b]); run_actor(sim, b, t + 12000)
                t = sim.now / 1000 + 4000
                b = Basic(["GAME 'AVBDEMO'"], 9600, start_ms=t); sim.run(t, [b]); run_actor(sim, b, t + 12000)
                if ('frame', 28, b'AVBDEMO') not in sim.proto.cmds: bad.append((model, k, sim.proto.cmds, [x for _, x in sim.logs][-3:]))
        check('USB 600 ROUTE, idle, then 9600 BASIC MODE, 4 s, GAME query (the adapter shows no 9600 text at 600): GAME runs', not bad, f'{len(bad)} bad of 30: {bad[:2]}')
    # the reverse: a 9600 session, idle, then 600
    case('USB 9600 session, idle, then 600 "BASIC MODE" + "WHERE 0": WHERE runs at once',
         (9600, 600), (['BASIC MODE', 'S5'], ['BASIC MODE', 'WHERE 0']), None, WHERE)
    # one line only, at the other speed (first line may lose letters: restored when only one keyword fits)
    for sp in ((600, 9600), (9600, 600)):
        bad = []
        for model in ('exact', 'first', 'long'):
            for k in range(6):
                sim, t0 = session(model, k, sp, (['BASIC MODE', 'S5'], ['VOL 12']))
                l = lat(sim, t0, (8, 0, 204))
                if l is not None and l > FAST_MS: bad.append((model, k, l))
                # a lost letter may drop it, but nothing else may ever play
                if [c for c in sim.proto.cmds[1:] if c != (8, 0, 204)]: bad.append((model, k, sim.proto.cmds))
        check(f'USB {sp[0]} then {sp[1]}: a single first line is run whole/restored or dropped, never played wrong', not bad, f'{bad[:2]}')
    # the same speed again still arrives whole (the listening benefit): no letter lost on the first line
    for baud in (600, 9600):
        bad = []
        for model in MODELS:
            for k in range(4):
                sim, t0 = session(model, k, (baud, baud), (['BASIC MODE', 'S5'], ['VOL 12', 'WHERE 0']))
                logs = [x for _, x in sim.logs]
                ok = sim.proto.cmds == [(1, 5), (8, 0, 204), WHERE] and 'link: BASIC %d (BASIC text in the READY window (USB adapter))' % baud in logs
                if model in ('late', 'drop') and not ok: ok = sim.proto.cmds[-1] == WHERE      # lossy flags may spoil the probe: then the normal detection
                if not ok: bad.append((model, k, sim.proto.cmds, [x for x in logs if 'BASIC' in x][-3:]))
        check(f'USB {baud} session, idle, then {baud} again: first line arrives whole through the listening window', not bad, f'{bad[:2]}')
    # several switches in a row
    for sp in ((600, 9600, 600, 9600), (9600, 9600, 600, 600, 9600, 600)):
        bad = []
        for model in ('exact', 'first', 'long'):
            for k in range(4):
                ls = [['BASIC MODE', 'S%d' % (5 + i)] for i in range(len(sp))]
                ls[-1] = ['BASIC MODE', 'WHERE 0']
                sim, t0 = session(model, k, sp, ls)
                if lat(sim, t0, WHERE) is None or lat(sim, t0, WHERE) > SLOW_MS.get(model, FAST_MS): bad.append((model, k, sim.proto.cmds[-4:]))
        check(f'USB sessions at {sp} with idle pauses: the last WHERE runs at once', not bad, f'{bad[:2]}')
    # an ML program after a session at either speed still gets in (hello, one retry of the first query allowed)
    for baud in (600, 9600):
        bad = []
        for model in ('exact', 'first'):
            for k in range(8):
                sim = Sim(usb=model, seed=k); b = Basic(['BASIC MODE', 'S5'], baud, start_ms=20); sim.run(20, [b]); run_actor(sim, b, 3000)
                t = sim.now / 1000 + 16000 + k * 31
                ml = tb.ML([('hello',), ('query', 1), ('wait', 200), ('query', 1), ('send', b'\x87')], start_ms=t); run_actor(sim, ml, t + 4000)
                if not (ml.results[-1:] == [True] and sim.proto.cmds[-1] == ('sfx', 7)): bad.append((model, k, ml.results, sim.proto.cmds[-2:]))
        check(f'USB {baud} session, idle, then an ML program with hello: it gets in', not bad, f'{bad[:2]}')
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__': main()
