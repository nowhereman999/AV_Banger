#!/usr/bin/env python3
"""CoCoMixer protocol test: sends frames over a serial port or pty.
   Pty loopback:  socat -d -d pty,raw,echo=0,link=/tmp/cocoA pty,raw,echo=0,link=/tmp/cocoB &
                  avbangerd -d /tmp/cocoA &   ;  test_proto.py /tmp/cocoB
"""
import sys, time, argparse, os, select, termios, tty

class SerialPort:
    """Small stdlib-only serial/PTY adapter used by these protocol checks."""
    def __init__(self, path, baud, timeout=.05, fd=None):
        self.fd = os.dup(fd) if fd is not None else os.open(path, os.O_RDWR | os.O_NOCTTY)
        self.timeout = timeout
        tty.setraw(self.fd)
        attrs = termios.tcgetattr(self.fd)
        speed = getattr(termios, 'B' + str(baud), None)
        if speed is None: raise ValueError(f'unsupported baud rate: {baud}')
        attrs[4] = attrs[5] = speed
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
    def write(self, data):
        view = memoryview(data)
        while view:
            n = os.write(self.fd, view)
            view = view[n:]
    def read(self, size):
        if select.select([self.fd], [], [], self.timeout)[0]:
            return os.read(self.fd, size)
        return b''
    def flush(self): termios.tcdrain(self.fd)
    def reset_input_buffer(self): termios.tcflush(self.fd, termios.TCIFLUSH)

def frame(cmd, *data):
    b = bytes([0xAA, cmd, len(data), *data])
    return b + bytes([sum(b) & 0xFF])

def query(s, f, n, timeout=0.2):
    s.reset_input_buffer()
    t0 = time.perf_counter(); s.write(f); s.flush()
    r = b''
    while len(r) < n and time.perf_counter() - t0 < timeout:
        r += s.read(n - len(r))
    return r, (time.perf_counter() - t0) * 1000

ok = True
def check(name, cond, info=''):
    global ok
    ok &= bool(cond)
    print(f"{'PASS' if cond else 'FAIL'}  {name} {info}")

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('port', nargs='?', default='inherited-pty'); ap.add_argument('-b', '--baud', type=int, default=38400)
    ap.add_argument('--fd', type=int, help='inherited PTY descriptor for isolated runner')
    ap.add_argument('-n', '--iters', type=int, default=200); a = ap.parse_args()
    s = SerialPort(a.port, a.baud, timeout=0.05, fd=a.fd)
    hx = lambda b: ' '.join(f'{x:02X}' for x in b)

    r, _ = query(s, frame(0x2B), 6); check('version query', r == frame(0x2B, 0, 5), hx(r))
    r, _ = query(s, frame(0x2C), 6); check('sfx count', len(r) == 6 and r[:3] == b'\xAA\x2C\x02', hx(r))
    r, _ = query(s, frame(0x0C), 6); check('DY track count (AA 0C 02 H L SM)', len(r) == 6 and r == frame(0x0C, r[3], r[4]), hx(r))
    r, _ = query(s, frame(0x01), 5); check('DY status (AA 01 01 v SM)', len(r) == 5 and r == frame(0x01, r[3]), hx(r))
    bad = bytearray(frame(0x2B)); bad[-1] ^= 0x55
    r, _ = query(s, bytes(bad), 6, 0.3); check('bad checksum dropped (no reply)', r == b'', hx(r))
    r, _ = query(s, b'\x00\x7F\x6E\xAA' + frame(0x2B)[1:], 6); check('NOP/reserved bytes + resync', r == frame(0x2B, 0, 5), hx(r))
    r, _ = query(s, frame(0x29, 200), 1, 0.15); check('non-query has no reply', r == b'')
    for v in range(16): s.write(frame(0x20, v, v % 8 + 1, 120, 1))     # 16 looping voices
    time.sleep(0.1)
    r, _ = query(s, frame(0x2A), 11); check('16 voices active', len(r) == 11 and r[3:5] == b'\xFF\xFF', hx(r))
    s.write(frame(0x22)); time.sleep(0.05)
    r, _ = query(s, frame(0x2A), 11); check('stop all sfx', len(r) == 11 and r[3:5] == b'\x00\x00', hx(r))
    s.write(frame(0x29, 255))

    # ---- v0.2 short commands (fire-and-forget) ----
    st = lambda: query(s, frame(0x2A), 11)[0]
    r, _ = query(s, b'\x41\x01', 1, 0.15); check('short cmd has no reply', r == b'')
    r = st(); check('short 41 01 looped sfx -> voice active', len(r) == 11 and (r[3] | r[4]), hx(r))
    s.write(b'\x50'); time.sleep(0.03); r = st(); check('short 50 stop all sfx', r[3:5] == b'\x00\x00', hx(r))
    s.write(frame(0x20, 5, 1, 120, 1)); time.sleep(0.03); r = st(); m1 = r[3] << 8 | r[4]
    s.write(b'\x35'); time.sleep(0.03); r = st(); m2 = r[3] << 8 | r[4]
    check('short 35 stops voice 5', m1 & 0x20 and not m2 & 0x20, f'{m1:04X}->{m2:04X}')
    s.write(b'\x5B\x80\x5A\x40'); time.sleep(0.03); r = st()
    check('short 5B/5A master+music vol', r[8] == 0x80 and r[9] == 0x40, hx(r))
    s.write(b'\x5B\xFF\x43\x10'); s.write(bytes(range(0x81, 0x91))); r = st()
    check('16 one-byte sfx (81-90) start voices', (r[3] << 8 | r[4]) != 0, hx(r))
    s.write(b'\x54'); time.sleep(0.03); r = st(); check('short 54 stop everything', r[3:5] == b'\x00\x00' and r[5] == 0, hx(r))
    # 0xAA as an argument byte must not be taken as frame sync; mixed stream short+frame+short
    r, _ = query(s, b'\x00\x42\xAA\xAA\x41\x02' + frame(0x2B) + b'\x50\x7F', 6)
    check('mixed short/frame stream, AA as arg', r == frame(0x2B, 0, 5), hx(r))
    s.write(b'\x43\xFF\x5A\xFF')

    # reply timing: time from end of our write to full reply received
    ts = []
    for _ in range(a.iters):
        r, ms = query(s, frame(0x01), 5)
        if len(r) == 5: ts.append(ms)
    if ts:
        ts.sort()
        wire = 10 * (4 + 5) / a.baud * 1000   # bits on the wire at this baud (pty: ~0)
        print(f"timing over {len(ts)}: min {ts[0]:.3f} ms  median {ts[len(ts)//2]:.3f}  p99 {ts[int(len(ts)*.99)-1]:.3f}  max {ts[-1]:.3f} ms"
              f"  (incl. {wire:.1f} ms wire time on a real UART)")
        if a.fd is not None or a.port.startswith('/tmp') or 'pts' in a.port:
            check('pty round trip < 2 ms (p99)', ts[int(len(ts)*.99)-1] < 2.0)
    check('all timing queries answered', len(ts) == a.iters, f'{len(ts)}/{a.iters}')
    print('RESULT:', 'ALL PASS' if ok else 'FAILURES'); sys.exit(0 if ok else 1)

if __name__ == '__main__': main()
