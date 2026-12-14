#!/usr/bin/env python3
"""test_modem_basic_exit.py - REV-17f: PRINT #-2,"AT+EXIT" from Disk BASIC leaves modem mode (GPL-2.0-or-later).
No hardware, no sound.

Joins the two halves of the daemon that the other tests build separately:
  * src/avbmode.c  - link modes; drives the Pi TX line (BREAK held = READY, READY pulses);
  * src/modem.c    - the Hayes modem (AT parser, AT+EXIT / RESET);
wired together exactly as src/main_linux.c does (MEV_ENTER / RX / TICK / LEAVE, carrier reported back).
The CoCo side is the bit-level co-simulation of tools/test_basic.py (tools/uartsim.py waveforms):
  * Basic: Color BASIC PRINT #-2 with the ROM's wait-for-READY handshake (1.2/CoCo 3: before each
    character; 1.0/1.1: after each character);
  * Terminal: a terminal program (Twilight Term / Ultimaterm style) that sends whenever it likes,
    without waiting for READY, and whose receiver decodes the Pi TX at its own baud.

  python3 tools/test_modem_basic_exit.py [-v]
"""
import ctypes as C, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import test_basic as tb
from uartsim import send_byte, pl011_decode, parmrk

VERBOSE = '-v' in sys.argv
FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}", flush=True)
    if not ok: FAILS.append(name)

def build_modem():
    d = tempfile.mkdtemp(prefix='avbmodemx-')
    so = os.path.join(d, 'libmodem.so')
    stub = os.path.join(d, 'sz.c')
    open(stub, 'w').write('#include "modem.h"\n#include <stddef.h>\nsize_t modem_sizeof(void){return sizeof(modem_t);}\n')
    subprocess.check_call(['gcc', '-shared', '-fPIC', '-O1', '-Wall', '-Wextra', '-Werror', '-std=gnu11',
                           '-I', os.path.join(ROOT, 'src'), os.path.join(ROOT, 'src', 'modem.c'), stub, '-o', so, '-lpthread'])
    return C.CDLL(so)
mlib = build_modem()
mlib.modem_sizeof.restype = C.c_size_t
MSERIAL = C.CFUNCTYPE(None, C.c_void_p, C.POINTER(C.c_uint8), C.c_uint)
MLOG = C.CFUNCTYPE(None, C.c_void_p, C.c_char_p)
class MOps(C.Structure):
    _fields_ = [('serial', MSERIAL), ('log', MLOG)]
mlib.modem_init.argtypes = [C.c_void_p, C.POINTER(MOps), C.c_void_p]
mlib.modem_set_dir.argtypes = [C.c_void_p, C.c_char_p]
mlib.modem_set_baud.argtypes = [C.c_void_p, C.c_int]
mlib.modem_enter.argtypes = [C.c_void_p, C.c_char_p]
mlib.modem_rx.argtypes = [C.c_void_p, C.c_char_p, C.c_uint]
mlib.modem_tick.argtypes = [C.c_void_p, C.c_uint32]
for f in ('modem_active', 'modem_online', 'modem_exit_to_auto'):
    getattr(mlib, f).argtypes = [C.c_void_p]; getattr(mlib, f).restype = C.c_int
tb.lib.avbmode_modem_ended.argtypes = [tb.C.c_void_p, tb.C.c_int]
tb.lib.avbmode_modem_basic_ready.argtypes = [tb.C.c_void_p]; tb.lib.avbmode_modem_basic_ready.restype = tb.C.c_int

ENTER, RX, TICK, BREAK, LEAVE = 1, 2, 3, 4, 5

_SimOps = tb.Ops
def _ops_factory(*a):
    o = _SimOps(*a)
    cb = getattr(_CURRENT, 'cb', None)
    if cb is not None: o.modem = cb
    return o
class _CURRENT: cb = None

class Link(tb.Sim):
    """tb.Sim (link modes + wires) plus the real modem, joined as in main_linux.c lm_modem()."""
    def __init__(self, **kw):
        self.md = C.create_string_buffer(mlib.modem_sizeof())
        self.md_out = []                  # (time_us, bytes) the modem wrote toward the CoCo
        self.ready_held = 0; self.lifted = 0; self.tx_done = -1e12; self.new_design = True
        self._ms = MSERIAL(self._md_serial); self._ml = MLOG(self._md_log)
        self.mops = MOps(self._ms, self._ml)
        mlib.modem_init(self.md, C.byref(self.mops), None)
        mlib.modem_set_dir(self.md, tempfile.mkdtemp(prefix='modemx-cfg-').encode())
        self._mcb = tb.MODEM_CB(self._link_modem)
        _CURRENT.cb = self._mcb
        tb.Ops = _ops_factory                  # Sim.__init__ builds ops through this: modem hook included before avbmode_init
        try: tb.Sim.__init__(self, **kw)
        finally: tb.Ops = _SimOps; _CURRENT.cb = None
    # modem -> CoCo, as main_linux.c lm_modem_serial() (REV-17f): if READY is held (Pi TX in BREAK), lift it,
    # leave a mark gap (2 bit times, >= 3 ms), send the bytes, wait for the transmitter to empty.
    def _md_serial(self, ctx, b, n):
        data = bytes(b[:n]); self.md_out.append((self.now, data))
        bd = self.baud if self.baud > 0 else 600
        if self.ready_held:
            self.pi.set(self.now, 1); self.ready_held = 0; self.lifted = 1
            gap = max(2 * 1e6 / bd, 3000)
        else:
            gap = 0
        t = max(self.now + 200 + gap, self.tx_free)
        for x in data: t = send_byte(self.pi, t, x, bd, stop_bits=1)
        self.tx_free = t
        self.tx_done = t
    # main_linux.c modem_ready_sync() (REV-17f), called after every avbmode tick
    def ready_sync(self):
        want = tb.lib.avbmode_modem_basic_ready(self.m) and not mlib.modem_online(self.md)
        if not self.new_design: want = 0
        if not want:
            if self.ready_held and self.mode() == 'MODEM': self.pi.set(self.now, 0 if self.brk else 1)
            self.ready_held = 0; self.lifted = 0
            return
        if self.ready_held: return
        if self.now < self.tx_free or self.now - self.tx_done < 20000: return
        self.pi.set(self.now, 0)
        self.ready_held = 1; self.lifted = 0
    def run(self, until_ms, actors=()):
        # same 100 us steps as tb.Sim.run, with modem_ready_sync() after the link tick
        step = 100.0
        while self.now < until_ms * 1000:
            self.now += step
            for a in actors: a.step(self)
            ev, self.dec = pl011_decode(self.co, self.baud, 0, self.now, self.dec)
            if self.usb and ev: ev = self.usb_filter(ev)
            self.pending += ev
            bt = 1e6 / self.baud; ms = int(self.now // 1000)
            idle = 0 if self.usb else 32 * bt
            if self.pending and (self.now >= self.pending[-1][0] + idle + self.latency or len(self.pending) >= 8):
                raw = parmrk(self.pending); self.pending = []
                tb.lib.avbmode_rx(self.m, raw, len(raw), ms); self.next_tick = 0
            if self.now >= self.next_tick:
                d = tb.lib.avbmode_tick(self.m, ms); self.next_tick = (ms + d) * 1000
                self.ready_sync()
            md = self.mode()
            if not self.modes or self.modes[-1][1] != md: self.modes.append((self.now / 1000, md))
    def _md_log(self, ctx, s):
        self.logs.append((self.now / 1000, 'modem: ' + s.decode()))
    def _link_modem(self, ctx, ev, d, n):
        ms = int(self.now // 1000)
        if ev == ENTER:
            mlib.modem_set_baud(self.md, tb.lib.avbmode_baud(self.m))
            line = bytes(d[:n]) if d else b''
            mlib.modem_enter(self.md, line)
        elif ev == RX:
            mlib.modem_rx(self.md, bytes(d[:n]), n)
            if not mlib.modem_active(self.md): tb.lib.avbmode_modem_ended(self.m, mlib.modem_exit_to_auto(self.md))
        elif ev == TICK:
            mlib.modem_tick(self.md, ms)
            if not mlib.modem_active(self.md): tb.lib.avbmode_modem_ended(self.m, mlib.modem_exit_to_auto(self.md))
        elif ev == BREAK:
            pass
        elif ev == LEAVE:
            pass
    # main_linux.c lm_pulse(): in modem mode skip a READY pulse while modem output is on the wire / was just written
    def modem_text(self):
        return b''.join(d for _, d in self.md_out)

_orig_Ops = tb.Ops
class Terminal:
    """A terminal program on the CoCo: sends its text at `baud` whenever it likes (no READY wait)."""
    def __init__(self, text, baud, start_ms):
        self.text = list(text.encode() + b'\r'); self.baud = baud; self.t = start_ms * 1000; self.sent = b''
    def busy(self): return bool(self.text)
    def step(self, sim):
        while self.text and sim.now >= self.t:
            c = self.text.pop(0)
            self.t = send_byte(sim.co, max(self.t, sim.now), c, self.baud) + 200
            self.sent += bytes([c])

def modem_bursts(sim, t0_us, t1_us):
    """end times (us) of modem output bursts toward the CoCo (writes less than 5 ms apart are one burst)"""
    ends = []
    for t, d in sim.md_out:
        if not (t0_us <= t <= t1_us): continue
        if ends and t - ends[-1] < 5000: ends[-1] = t
        else: ends.append(t)
    return ends

def terminal_rx(sim, baud, t0_us, t1_us):
    """what a terminal's receiver on the CoCo decodes from the Pi TX (clean bytes; errors/breaks marked)"""
    ev = pl011_decode(sim.pi, baud, t0_us, t1_us)
    return ev

def run_until(sim, actors, limit_ms, pred=None):
    t = sim.now / 1000
    while t < limit_ms:
        t += 50; sim.run(t, actors)
        if pred and pred(): return True
    return pred() if pred else True

def enter_modem(baud=9600, n=None, usb=None, rom12=True):
    sim = Link(usb=usb)
    lines = ('BASIC MODE', 'MODEM' if n is None else f'MODEM {n}')
    b = tb.Basic(lines, baud, start_ms=37, rom12=rom12)
    sim.run(300, [b]); tb.run_actor(sim, b, 20000)
    return sim, b

def main():
    # 1. BASIC PRINT #-2,"AT+EXIT" in modem mode: 1.2 and 1.0 ROM handshakes, 600 and 9600
    for rom12 in (True, False):
        for baud in (600, 9600):
            sim, b = enter_modem(baud, rom12=rom12)
            tag = f'{"1.2" if rom12 else "1.0"} ROM, BASIC {baud}'
            check(f'entered MODEM from BASIC ({tag})', sim.mode() == 'MODEM' and sim.baud == baud, f'{sim.mode()} {sim.baud}')
            t_in = sim.now
            x = tb.Basic(['AT+EXIT'], baud, start_ms=int(sim.now / 1000) + 100, rom12=rom12)
            run_until(sim, [x], int(sim.now / 1000) + 6000)
            check(f'BASIC PRINT #-2,"AT+EXIT" gets out of modem mode ({tag})',
                  x.sent_lines == ['AT+EXIT'] and sim.mode() == 'BASIC' and sim.baud == baud and sim.brk == 1,
                  f'sent={x.sent_lines} {sim.mode()} {sim.baud} brk={sim.brk}')
            pulses = [p for p in sim.pulses if p > t_in]
            # REV-17f: READY is held (Pi TX low), not pulsed: no pulses, line low when BASIC sent
            lvl = sim.pi.level(x.first_wait_us) if hasattr(x, 'first_wait_us') else None
            check(f'READY held (no READY pulses) while in modem ({tag})', not pulses, f'{len(pulses)} pulses')
            # back in BASIC: the next PRINT #-2 works at once (READY held)
            y = tb.Basic(['S 1'], baud, start_ms=int(sim.now / 1000) + 100, rom12=rom12)
            tb.run_actor(sim, y, int(sim.now / 1000) + 5000)
            check(f'after AT+EXIT the next BASIC line runs ({tag})', y.sent_lines == ['S 1'] and sim.mode() == 'BASIC',
                  f'{y.sent_lines} {sim.mode()}')

    # 2. MODEM n at another speed: AT+EXIT must be sent at the modem speed n
    sim, b = enter_modem(9600, n=2400)
    check('MODEM 2400 from BASIC 9600 -> MODEM at 2400', sim.mode() == 'MODEM' and sim.baud == 2400, f'{sim.mode()} {sim.baud}')
    x = tb.Basic(['AT+EXIT'], 2400, start_ms=int(sim.now / 1000) + 100)
    run_until(sim, [x], int(sim.now / 1000) + 8000)
    check('AT+EXIT at 2400 (the modem speed) leaves to BASIC at the entry baud 9600',
          x.sent_lines == ['AT+EXIT'] and sim.mode() == 'BASIC' and sim.baud == 9600 and sim.brk == 1,
          f'sent={x.sent_lines} {sim.mode()} {sim.baud} brk={sim.brk}')

    # 3. terminal program in modem mode: types AT without waiting for READY; held READY does not garble its screen
    sim, b = enter_modem(9600)
    t0 = sim.now
    term = Terminal('AT', 9600, int(sim.now / 1000) + 300)
    run_until(sim, [term], int(sim.now / 1000) + 3000)
    got = terminal_rx(sim, 9600, t0, sim.now)
    clean = bytes(d for _, d, k in got if k == 0); errs = [e for e in got if e[2]]
    check('terminal: AT typed in modem mode gets OK back', term.sent == b'AT\r' and b'OK' in clean and sim.mode() == 'MODEM',
          f'sent={term.sent} rx={clean!r} errs={len(errs)} {sim.mode()}')
    # REV-17f held READY: the Pi TX is low when idle; a PL011/8250 receiver reports nothing while it idles low,
    # but after a modem reply (echo of each typed char + OK) it reports one BREAK event when READY is held again.
    # So: no framing errors, no FF data bytes, and at most one break per modem output burst, each after a burst.
    framing = [e for e in errs if e[2] == 1]; breaks = [e for e in errs if e[2] == 2]
    ffs = [e for e in got if e[2] == 0 and e[1] == 0xFF]
    bursts = modem_bursts(sim, t0, sim.now)
    late = [b for b in breaks if not any(0 <= b[0] - tb_ < 60000 for tb_ in bursts)]
    check('terminal: no framing errors or FF bytes from held READY', not framing and not ffs,
          f'framing={len(framing)} ff={len(ffs)}')
    check('terminal: held READY shows up at most once after each modem reply, never in idle', len(breaks) <= len(bursts) and not late,
          f'breaks={[(round(t/1000,1)) for t,_,_ in breaks]} bursts={len(bursts)} idle_breaks={len(late)}')
    t1 = sim.now
    term2 = Terminal('AT+EXIT', 9600, int(sim.now / 1000) + 100)
    run_until(sim, [term2], int(sim.now / 1000) + 4000)
    check('terminal: AT+EXIT still leaves modem mode -> BASIC 9600, READY held',
          sim.mode() == 'BASIC' and sim.baud == 9600 and sim.brk == 1, f'{sim.mode()} {sim.baud} brk={sim.brk}')

    # 4. USB adapter model (lossy breaks): BASIC exit still works
    sim, b = enter_modem(9600, usb='exact')
    x = tb.Basic(['AT+EXIT'], 9600, start_ms=int(sim.now / 1000) + 100)
    run_until(sim, [x], int(sim.now / 1000) + 6000)
    check('USB adapter model: BASIC PRINT #-2,"AT+EXIT" leaves modem mode',
          x.sent_lines == ['AT+EXIT'] and sim.mode() == 'BASIC' and sim.baud == 9600, f'{x.sent_lines} {sim.mode()} {sim.baud}')

    # 5. RESET line from BASIC in modem mode -> AUTO (documented), not stuck
    sim, b = enter_modem(9600)
    x = tb.Basic(['RESET'], 9600, start_ms=int(sim.now / 1000) + 100)
    run_until(sim, [x], int(sim.now / 1000) + 6000)
    check('BASIC PRINT #-2,"RESET" in modem mode -> AUTO 38400', x.sent_lines == ['RESET'] and sim.mode() == 'AUTO',
          f'{x.sent_lines} {sim.mode()} {sim.baud}')

    # 6. the old behaviour (READY released in modem mode): BASIC PRINT #-2,"AT+EXIT" is stuck
    sim, b = enter_modem(9600)
    sim.new_design = 0; sim.pi.set(sim.now, 1); sim.ready_held = 0
    x = tb.Basic(['AT+EXIT'], 9600, start_ms=int(sim.now / 1000) + 100)
    run_until(sim, [x], int(sim.now / 1000) + 6000)
    check('old behaviour (READY released in modem): BASIC PRINT #-2,"AT+EXIT" is stuck in modem',
          x.sent_lines == [] and sim.mode() == 'MODEM', f'{x.sent_lines} {sim.mode()}')

    # 7. ML hello (CoCoWar) in modem mode still goes to FAST
    sim, b = enter_modem(9600)
    ml = tb.ML([('hello',)], start_ms=int(sim.now / 1000) + 50)
    sim.run(int(sim.now / 1000) + 400, [ml])
    check('ML hello BREAK in modem still -> FAST 38400', sim.mode() == 'FAST' and sim.baud == 38400, f'{sim.mode()} {sim.baud}')

    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    return 1 if FAILS else 0

if __name__ == '__main__':
    sys.exit(main())
