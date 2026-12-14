#!/usr/bin/env python3
"""uartsim.py - bit-level model of the CoCo <-> Pi serial wires for AV_Banger tests (GPL-2.0-or-later).

A Line is a list of (time_us, level) transitions (level 1 = mark/idle, 0 = space/start/break).
pl011_decode() models the Pi's PL011 receiver at a given baud: edge-triggered start bit,
half-bit start check, 8 data samples at bit centres, stop sample; a word that is all zeros
including the stop sample is a BREAK (the receiver then waits for the line to go high).
Events are (time_us, byte, kind) with kind 0 = clean, 1 = framing error, 2 = break, and
parmrk() renders them the way Linux delivers them with PARMRK|INPCK set:
  clean 0xFF -> FF FF, framing error -> FF 00 byte, break -> FF 00 00.
"""

import bisect

class Line:
    def __init__(self, level=1):
        self.t = [-10**12]; self.v = [level]       # transitions, sorted by time
    def set(self, t, level):
        while len(self.t) > 1 and self.t[-1] > t:   # a newer write replaces the future
            self.t.pop(); self.v.pop()
        if self.v[-1] != level:
            if self.t[-1] == t: self.t.pop(); self.v.pop()
            if self.v[-1] != level: self.t.append(t); self.v.append(level)
    def level(self, t):
        return self.v[bisect.bisect_right(self.t, t) - 1]
    def next_edge(self, t, to_level):
        """first transition at time >= t to to_level, or None"""
        i = bisect.bisect_left(self.t, t)
        while i < len(self.t):
            if self.v[i] == to_level: return self.t[i]
            i += 1
        return None
    def low_within(self, t0, t1):
        """first time in [t0, t1] the line is low, or None"""
        if self.level(t0) == 0: return t0
        e = self.next_edge(t0, 0)
        return e if e is not None and e <= t1 else None
    def end(self): return self.t[-1]

def send_byte(line, t, byte, baud, stop_bits=1, err=0.0):
    """drive one 8N1 frame starting at t (us); err = relative bit-time error (+0.02 = 2 % slow)."""
    bt = 1e6 / baud * (1 + err)
    bits = [0] + [(byte >> i) & 1 for i in range(8)] + [1] * stop_bits
    for i, b in enumerate(bits): line.set(t + i * bt, b)
    return t + len(bits) * bt

def pl011_decode(line, baud, t0, t1, state=None):
    """PL011 receiver from t0 to t1 (us) at baud.
    Without state: returns the events. With state (('high'|'edge', t) or 'start'): returns
    (events, new_state) so decoding can continue later; a frame still arriving at t1 is
    decoded on the next call."""
    bt = 1e6 / baud; out = []
    st = state if isinstance(state, tuple) else ('high', t0)
    want_state = state is not None
    kind, t = st
    while True:
        if kind == 'high':
            if line.level(t) == 0:
                h = line.next_edge(t, 1)
                if h is None or h > t1: return (out, ('high', t)) if want_state else out
                t = h
            kind = 'edge'
        if line.level(t) == 0: kind = 'high'; continue
        e = line.next_edge(t, 0)
        if e is None or e > t1: return (out, ('edge', max(t, t1) if e is None or e > t1 else t)) if want_state else out
        if e + 9.6 * bt > t1: return (out, ('edge', t)) if want_state else out    # not finished yet
        if line.level(e + bt / 2) != 0:        # false start
            t = e + bt / 2; kind = 'high'; continue
        d = 0
        for i in range(8):
            if line.level(e + (1.5 + i) * bt): d |= 1 << i
        stop = line.level(e + 9.5 * bt)
        te = e + 9.5 * bt
        if stop: out.append((te, d, 0)); t = te; kind = 'edge'; continue
        out.append((te, 0, 2) if d == 0 else (te, d, 1))
        t = te; kind = 'high'

def parmrk(events):
    b = bytearray()
    for (_, d, k) in events:
        if k == 0: b += b'\xff\xff' if d == 0xFF else bytes([d])
        else: b += bytes([0xFF, 0, 0 if k == 2 else d])
    return bytes(b)

def low_runs(c):
    bits = [0] + [(c >> i) & 1 for i in range(8)] + [1]
    return sum(1 for i, b in enumerate(bits) if b == 0 and (i == 0 or bits[i - 1] == 1))

if __name__ == '__main__':
    import itertools, collections
    for baud in (9600, 600):
        stats = collections.Counter(); worst = {}
        for err in (-0.04, -0.02, 0.0, 0.02, 0.04):
            for c in range(0x20, 0x7F):
                L = Line(); send_byte(L, 1000, c, baud, err=err)
                ev = pl011_decode(L, 38400, 0, 1e6)
                ne = sum(1 for e in ev if e[2]); nz = sum(1 for e in ev if e[2] == 1 and e[1]); nc = sum(1 for e in ev if e[2] == 0)
                stats[(ne, nz, nc)] += 1
        print(baud, sorted(stats.items()))
