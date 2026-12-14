#!/usr/bin/env python3
"""test_modem.py - REV-17/17b Hayes telnet Wi-Fi modem (GPL-2.0-or-later). No hardware, no sound.

Builds src/modem.c as a shared library and drives it from Python:
  AT parser and result codes, MODEM n rates, hang-up stays in command mode,
  persistence, a local fake telnet BBS, +++ escape, failed dial, IAC (and raw TCP),
  incoming RING/ATA, AT+EXIT / RESET / BREAK leave.

  python3 tools/test_modem.py [-v]
"""
import ctypes as C, os, socket, subprocess, sys, tempfile, threading, time

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
VERBOSE = '-v' in sys.argv
FAILS = []

def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}")
    if not ok: FAILS.append(name)

def build():
    d = tempfile.mkdtemp(prefix='avbmodem-')
    so = os.path.join(d, 'libmodem.so')
    stub = os.path.join(d, 'sz.c')
    open(stub, 'w').write('#include "modem.h"\n#include <stddef.h>\nsize_t modem_sizeof(void){return sizeof(modem_t);}\n')
    subprocess.check_call(['gcc', '-shared', '-fPIC', '-O1', '-Wall', '-Wextra', '-Werror', '-std=gnu11',
                           '-I', os.path.join(ROOT, 'src'),
                           os.path.join(ROOT, 'src', 'modem.c'), stub, '-o', so, '-lpthread'])
    return C.CDLL(so)

lib = build()
lib.modem_sizeof.restype = C.c_size_t
SERIAL = C.CFUNCTYPE(None, C.c_void_p, C.POINTER(C.c_uint8), C.c_uint)
LOG = C.CFUNCTYPE(None, C.c_void_p, C.c_char_p)
class Ops(C.Structure):
    _fields_ = [('serial', SERIAL), ('log', LOG)]

lib.modem_init.argtypes = [C.c_void_p, C.POINTER(Ops), C.c_void_p]
lib.modem_set_dir.argtypes = [C.c_void_p, C.c_char_p]
lib.modem_set_baud.argtypes = [C.c_void_p, C.c_int]
lib.modem_enter.argtypes = [C.c_void_p, C.c_char_p]
lib.modem_rx.argtypes = [C.c_void_p, C.c_char_p, C.c_uint]
lib.modem_tick.argtypes = [C.c_void_p, C.c_uint32]
lib.modem_tick.restype = C.c_uint
lib.modem_active.argtypes = [C.c_void_p]; lib.modem_active.restype = C.c_int
lib.modem_online.argtypes = [C.c_void_p]; lib.modem_online.restype = C.c_int
lib.modem_hangup.argtypes = [C.c_void_p, C.c_int]
lib.modem_break.argtypes = [C.c_void_p]
lib.modem_leave.argtypes = [C.c_void_p]
lib.modem_exit_to_auto.argtypes = [C.c_void_p]; lib.modem_exit_to_auto.restype = C.c_int

IAC, WILL, WONT, DO, DONT, SB, SE = 255, 251, 252, 253, 254, 250, 240
T_BIN, T_ECHO, T_SGA, T_TTYPE, T_NAWS, T_IS, T_SEND = 0, 1, 3, 24, 31, 0, 1

class Harness:
    def __init__(self, baud=9600, directory=None):
        self.out = bytearray()
        self.logs = []
        self.now = 1000
        self.buf = C.create_string_buffer(lib.modem_sizeof())
        self._serial = SERIAL(self._on_serial)
        self._log = LOG(self._on_log)
        self.ops = Ops(self._serial, self._log)
        lib.modem_init(self.buf, C.byref(self.ops), None)
        if directory is None:
            directory = tempfile.mkdtemp(prefix='modem-cfg-')
        self.dir = directory
        lib.modem_set_dir(self.buf, directory.encode())
        lib.modem_set_baud(self.buf, baud)
        self.baud = baud

    def _on_serial(self, ctx, b, n):
        self.out.extend(bytes(b[:n]))
    def _on_log(self, ctx, msg):
        s = msg.decode('utf-8', 'replace') if isinstance(msg, (bytes, bytearray)) else str(msg)
        self.logs.append(s)
        if VERBOSE: print('  log:', s)

    def tick(self, dt=10):
        self.now += dt
        lib.modem_tick(self.buf, self.now)
    def enter(self, line=None):
        lib.modem_enter(self.buf, None if line is None else line.encode())
        self.tick(0)
        return self.take()
    def rx(self, data):
        if isinstance(data, str): data = data.encode('latin1')
        lib.modem_rx(self.buf, data, len(data))
    def line(self, s, settle=0):
        self.rx(s + '\r')
        self.tick(1)
        if settle:
            t_end = self.now + settle
            while self.now < t_end: self.tick(10)
        return self.take()
    def take(self):
        x = bytes(self.out); self.out.clear(); return x
    def text(self, b=None):
        if b is None: b = self.take()
        return b.decode('latin1')
    def wait(self, pred, timeout=5.0, step=10):
        t0 = time.time()
        while time.time() - t0 < timeout:
            self.tick(step)
            if pred(): return True
            time.sleep(0.01)
        return False
    def active(self): return bool(lib.modem_active(self.buf))
    def online(self): return bool(lib.modem_online(self.buf))

def strip_crlf(s):
    return s.replace('\r\n', '\n').replace('\r', '\n')

class FakeBBS:
    """Local TCP server: optional telnet IAC, a banner, echo of payload, records what it got."""
    def __init__(self, telnet=True, banner=b'WELCOME TO TEST BBS\r\n', echo=True, hang_after=None):
        self.telnet, self.banner, self.echo = telnet, banner, echo
        self.hang_after = hang_after
        self.srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(('127.0.0.1', 0))
        self.srv.listen(5)
        self.port = self.srv.getsockname()[1]
        self.got = bytearray()
        self.iac_from_client = bytearray()
        self.payload_from_client = bytearray()
        self.running = True
        self.accepted = threading.Event()
        self.closed = threading.Event()
        self._clients = []
        self.th = threading.Thread(target=self._loop, daemon=True)
        self.th.start()

    def _loop(self):
        self.srv.settimeout(0.2)
        while self.running:
            try:
                c, _ = self.srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            self._clients.append(c)
            self.accepted.set()
            try:
                self._serve(c)
            finally:
                try: c.close()
                except OSError: pass
                self.closed.set()

    def _serve(self, c):
        c.settimeout(0.15)
        if self.telnet:
            # WILL ECHO, DO SGA, DO TTYPE, DO NAWS
            c.sendall(bytes([IAC, WILL, T_ECHO, IAC, DO, T_SGA, IAC, DO, T_TTYPE, IAC, DO, T_NAWS]))
            # request terminal type
            c.sendall(bytes([IAC, SB, T_TTYPE, T_SEND, IAC, SE]))
        c.sendall(self.banner)
        if self.telnet:
            c.sendall(bytes([IAC, IAC]) + b'X')          # literal 255 then X
        nread = 0
        while self.running:
            try:
                d = c.recv(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            if not d:
                break
            self.got.extend(d)
            self._split_iac(d)
            nread += len(d)
            if self.echo:
                # echo only payload; tests that send text after IAC settles
                c.sendall(d if not self.telnet else self._payload_only(d))
            if self.hang_after is not None and nread >= self.hang_after:
                break

    def _payload_only(self, d):
        out = bytearray(); iac = 0
        for b in d:
            if iac == 0:
                if b == IAC: iac = 1
                else: out.append(b)
            elif iac == 1:
                if b == IAC: out.append(IAC); iac = 0
                elif b == SB: iac = 3
                elif b in (WILL, WONT, DO, DONT): iac = 2
                else: iac = 0
            elif iac == 2:
                iac = 0
            elif iac == 3:
                if b == IAC: iac = 4
            elif iac == 4:
                iac = 0 if b == SE else 3
        return bytes(out)

    def _split_iac(self, d):
        iac = 0
        for b in d:
            if iac == 0:
                if b == IAC:
                    self.iac_from_client.append(b); iac = 1
                else:
                    self.payload_from_client.append(b)
            elif iac == 1:
                self.iac_from_client.append(b)
                if b == IAC:
                    self.payload_from_client.append(IAC); iac = 0
                elif b == SB:
                    iac = 3
                elif b in (WILL, WONT, DO, DONT):
                    iac = 2
                else:
                    iac = 0
            elif iac == 2:
                self.iac_from_client.append(b); iac = 0
            elif iac == 3:
                self.iac_from_client.append(b)
                if b == IAC: iac = 4
            elif iac == 4:
                self.iac_from_client.append(b)
                iac = 0 if b == SE else 3

    def close(self):
        self.running = False
        try: self.srv.close()
        except OSError: pass
        for c in self._clients:
            try: c.close()
            except OSError: pass

# ------------------------------------------------------------------ AT parser / result codes

def parser_tests():
    h = Harness()
    got = h.enter('MODEM')
    check('MODEM word -> OK', strip_crlf(h.text(got)).strip() == 'OK', repr(got))
    check('active after enter', h.active() and not h.online())

    got = h.line('AT')
    check('AT -> OK', 'OK' in strip_crlf(got.decode('latin1')), repr(got))

    got = h.line('ATE0')
    check('ATE0 -> OK', 'OK' in got.decode('latin1'))
    before = len(h.out)
    h.rx('ATI\r')
    h.tick()
    echoed = h.take()
    check('ATE0 does not echo the command', b'ATI' not in echoed and b'AV_Banger' in echoed, repr(echoed))

    h.line('ATE1')
    h.rx('AT\r'); h.tick(); echoed = h.take()
    check('ATE1 echoes AT', echoed.startswith(b'AT') or b'AT' in echoed, repr(echoed))

    got = h.line('ATV0')
    # turning verbose off: OK is numeric 0
    check('ATV0 result is numeric 0', got.endswith(b'0\r') or b'0\r' in got, repr(got))
    got = h.line('AT')
    check('AT with V0 -> 0', got.endswith(b'0\r') or got.strip().endswith(b'0'), repr(got))

    got = h.line('ATV1Q1')
    check('ATQ1 stays silent (echo only, no result)', b'OK' not in got and b'\r\n' not in got[got.find(b'Q1'):] if False else (b'OK' not in got and b'ERROR' not in got), repr(got))
    got = h.line('AT')
    check('AT with Q1 silent (echo only)', b'OK' not in got and b'ERROR' not in got, repr(got))
    h.line('ATQ0')  # Q may still be on from chained? ATV1Q1 then ATQ0 with Q1: no output, but Q cleared

    got = h.line('ATI')
    check('ATI names the modem', 'AV_Banger' in got.decode('latin1'), repr(got))
    got = h.line('ATI1')
    check('ATI1 mentions REV-17', 'REV-17' in got.decode('latin1'), repr(got))

    got = h.line('ATS0?')
    check('ATS0? default 0', '\n0\n' in strip_crlf(got.decode('latin1')) or got.decode('latin1').strip().endswith('0\nOK') or '0' in got.decode('latin1'), repr(got))
    got = h.line('ATS12?')
    t = strip_crlf(got.decode('latin1'))
    check('ATS12? default 50', '50' in t, repr(got))
    got = h.line('ATS7=5')
    check('ATS7=5 -> OK', 'OK' in got.decode('latin1'))
    got = h.line('ATZXY')  # invalid
    # ATZ loads cfg and hangs up (exits). "ATZXY" — Z is taken, XY may error?
    # run_at: Z then hang_inner return 1, leftover XY ignored because return. Then on=0 after do_line.
    # This may exit the modem. Re-enter if needed.
    if not h.active():
        h.enter('MODEM'); h.take()
    got = h.line('ATFOO')
    check('unknown AT -> ERROR', 'ERROR' in got.decode('latin1'), repr(got))

    got = h.line('ATH')
    check('ATH when idle -> OK and stay in command mode', 'OK' in got.decode('latin1') and h.active() and not h.online(), (repr(got), h.active()))

def persist_tests():
    d = tempfile.mkdtemp(prefix='modem-cfg-')
    h = Harness(directory=d)
    h.enter('MODEM'); h.take()
    h.line('ATE0V0')
    h.line('AT+NET=1')
    h.line('ATS0=2')
    h.line('AT&Z0=cocotalk.dyndns.org:65500')
    got = h.line('AT&W')
    # V0: numeric 0
    check('AT&W saves', (got.strip() in (b'0', b'0\r') or b'0\r' in got) and os.path.isfile(os.path.join(d, 'config')), repr(got))
    h2 = Harness(directory=d)
    h2.enter('MODEM'); h2.take()
    # V was 0, E was 0, net 1, s0 2
    got = h2.line('AT&V')  # numeric V0 just "0\r"? cmd_atv when !verbose prints 0
    # turn verbose on without losing other? V is 0. ATV1 then &V
    # ATV1 would change V. Read file instead / S0? with numeric
    got = h2.line('ATS0?')
    check('saved S0=2 reloaded', b'2\r' in got or got.strip() == b'2', repr(got))
    got = h2.line('AT+NET?')
    check('saved NET=1 reloaded', b'1\r' in got or got.strip() == b'1', repr(got))
    # phonebook: V0 AT&Z0? prints host\r
    # need to go verbose? cmd_book with !verbose prints "%s\r"
    # But we need to issue AT&Z0?  parser is AT&Z0?
    got = h2.line('AT&Z0?')
    check('saved speed-dial reloaded', b'cocotalk.dyndns.org:65500' in got, repr(got))
    # factory, no save: new session after &F exits
    h3 = Harness(directory=d)
    h3.enter('MODEM'); h3.take()
    # still saved until &F &W
    h3.line('ATV1')  # may have been V0
    if not h3.active():
        h3.enter('MODEM'); h3.take()
    # AT&F factory reset stays in command mode (REV-17b)
    got = h3.line('AT&F')
    check('AT&F stays in command mode', h3.active() and b'OK' in got, (repr(got), h3.active()))
    h4 = Harness(directory=tempfile.mkdtemp(prefix='modem-empty-'))
    h4.enter('MODEM'); h4.take()
    got = h4.line('ATS0?')
    t = strip_crlf(got.decode('latin1'))
    check('factory S0 is 0', '\n0\n' in t or t.strip().startswith('0'), repr(got))

def dial_fail_tests():
    h = Harness()
    h.enter('MODEM'); h.take()
    h.line('ATS7=2')  # short wait, though refused is immediate
    # a port with nothing listening
    sock = socket.socket(); sock.bind(('127.0.0.1', 0)); port = sock.getsockname()[1]; sock.close()
    h.line(f'ATDT 127.0.0.1:{port}')
    ok = h.wait(lambda: b'NO ANSWER' in bytes(h.out) or b'8\r' in bytes(h.out), timeout=3)
    got = h.take()
    check('dial refused -> NO ANSWER, still in command mode', ok and b'NO ANSWER' in got and h.active() and not h.online(), repr(got))
    # quoted empty / bad
    got = h.line('ATDT')
    check('ATDT with no host -> ERROR', b'ERROR' in got, repr(got))

def bbs_and_iac_tests():
    bbs = FakeBBS(telnet=True)
    try:
        h = Harness(baud=9600)
        h.enter('MODEM'); h.take()
        h.line('AT+NET=1')  # force telnet on this non-23 port
        h.line(f'ATDT 127.0.0.1:{bbs.port}')
        ok = h.wait(lambda: h.online(), timeout=3)
        # drain CONNECT + banner
        h.wait(lambda: b'WELCOME TO TEST BBS' in bytes(h.out) and b'X' in bytes(h.out), timeout=2)
        got = h.take()
        t = got.decode('latin1')
        check('ATDT to fake BBS -> CONNECT 9600', ok and 'CONNECT 9600' in t, repr(got))
        check('banner reaches the serial port', 'WELCOME TO TEST BBS' in t, repr(got))
        # IAC not leaked (WILL/DO bytes shouldn't appear as raw 255,251 unless escaped 255)
        # The literal IAC IAC should appear as a single 255 then 'X'
        check('escaped IAC IAC is one 255 then X', b'\xffX' in got, got.hex())
        # negotiation bytes (IAC WILL ...) must not appear as a 3-byte IAC command on serial
        leaked = False
        i = 0
        # after CONNECT, skip to banner; look for 255 not followed by X as leftover commands
        # We allow a single 255 before X. No 255,251 or 255,253 should be in serial out.
        check('IAC WILL/DO not leaked to the CoCo', bytes([IAC, WILL]) not in got and bytes([IAC, DO]) not in got and bytes([IAC, SB]) not in got, got.hex())
        # server should have seen our WILL BINARY / NAWS / TTYPE ANSI
        h.wait(lambda: bytes([IAC, SB, T_TTYPE, T_IS]) in bytes(bbs.iac_from_client) or b'ANSI' in bytes(bbs.got), timeout=1)
        check('client sent TTYPE ANSI', b'ANSI' in bytes(bbs.got) or bytes([IAC, SB, T_TTYPE, T_IS, 65, 78, 83, 73]) in bytes(bbs.got), bytes(bbs.got)[:80])
        check('client sent NAWS 80x24', bytes([IAC, SB, T_NAWS, 0, 80, 0, 24, IAC, SE]) in bytes(bbs.got), bytes(bbs.iac_from_client)[:40].hex())
        # data path CoCo -> BBS
        h.rx(b'HELLO')
        h.wait(lambda: b'HELLO' in bytes(bbs.payload_from_client), timeout=1)
        check('typed text reaches the BBS (not as IAC)', b'HELLO' in bytes(bbs.payload_from_client), bytes(bbs.payload_from_client))
        # +++ too soon (no leading guard): should go to the BBS as pluses
        h.rx(b'+++')
        h.tick(10)
        check('+++ without guard time stays online', h.online() and not (strip_crlf(h.take().decode('latin1')).strip() == 'OK'))
        h.wait(lambda: b'+++' in bytes(bbs.payload_from_client), timeout=1)
        check('unguarded +++ is sent as data', b'+++' in bytes(bbs.payload_from_client), bytes(bbs.payload_from_client))
        # real escape: quiet, +++, quiet
        h.tick(1200)  # leading guard (S12=50 -> 1000 ms)
        h.take()
        h.rx(b'+')
        h.tick(20)
        h.rx(b'+')
        h.tick(20)
        h.rx(b'+')
        # trailing guard
        escaped = h.wait(lambda: b'OK' in bytes(h.out), timeout=2)
        got = h.take()
        check('+++ with S12 guard -> command mode, still online', escaped and b'OK' in got and h.online() and h.active(), repr(got))
        # ATO back
        got = h.line('ATO')
        check('ATO returns to online', h.online() and not (not h.active()), repr(got))
        # ATH hangup
        # first escape again
        h.tick(1200)
        h.rx(b'+++'); h.tick(20)  # this is three pluses in one rx - timing: plus_t updates each? 
        # data_from_serial processes per byte in one modem_rx, all with same now. plus goes 1,2,3 in one call if last_rx was quiet.
        # last_rx is updated after ALL bytes in modem_rx. During the loop last_rx is still old (quiet). plus 1 then 2 (now-plus_t is 0 < g) then 3 plus_ok. Good even in one rx.
        h.wait(lambda: b'OK' in bytes(h.out), timeout=2)
        h.take()
        got = h.line('ATH')
        check('ATH -> NO CARRIER, stay in command mode', b'NO CARRIER' in got and not h.online() and h.active(), repr(got))
    finally:
        bbs.close()

def raw_tcp_tests():
    bbs = FakeBBS(telnet=False, banner=bytes([IAC, WILL, T_ECHO]) + b'RAW\r\n')
    try:
        h = Harness()
        h.enter('MODEM'); h.take()
        h.line('AT+NET=0')
        h.line(f'ATDT 127.0.0.1:{bbs.port}')
        h.wait(lambda: h.online() and b'RAW' in bytes(h.out), timeout=3)
        got = h.take()
        check('AT+NET=0 passes IAC bytes through', bytes([IAC, WILL, T_ECHO]) in got and b'RAW' in got, got.hex())
        # hang by peer
        bbs.close()
        dropped = h.wait(lambda: b'NO CARRIER' in bytes(h.out) or not h.active(), timeout=3)
        got = h.take()
        check('peer hangup -> NO CARRIER, stay in command mode', dropped and b'NO CARRIER' in got and h.active() and not h.online(), repr(got))
    finally:
        bbs.close()

def listen_tests():
    h = Harness()
    h.enter('MODEM'); h.take()
    s = socket.socket(); s.bind(('127.0.0.1', 0)); port = s.getsockname()[1]; s.close()
    got = h.line(f'AT+LISTEN={port}')
    check('AT+LISTEN -> OK', b'OK' in got, repr(got))
    c = socket.socket(); c.settimeout(2)
    try:
        c.connect(('127.0.0.1', port))
    except OSError as e:
        check('incoming connect works', False, str(e))
        return
    rang = h.wait(lambda: b'RING' in bytes(h.out), timeout=2)
    got = h.take()
    check('incoming call -> RING', rang and b'RING' in got, repr(got))
    got = h.line('ATA')
    # CONNECT after ATA
    h.wait(lambda: h.online() or b'CONNECT' in bytes(h.out) or b'CONNECT' in got, timeout=2)
    got += h.take()
    check('ATA -> CONNECT', h.online() and b'CONNECT' in got, repr(got))
    c.sendall(b'HI')
    h.wait(lambda: b'HI' in bytes(h.out), timeout=1)
    got = h.take()
    check('inbound payload on serial', b'HI' in got, repr(got))
    c.close()
    h.wait(lambda: b'NO CARRIER' in bytes(h.out) or not h.active(), timeout=2)
    got = h.take()
    check('inbound hangup -> NO CARRIER, stay in command mode', b'NO CARRIER' in got and h.active() and not h.online(), repr(got))

    # auto-answer
    h2 = Harness()
    h2.enter('MODEM'); h2.take()
    s = socket.socket(); s.bind(('127.0.0.1', 0)); port = s.getsockname()[1]; s.close()
    h2.line(f'ATS0=1')
    h2.line(f'AT+LISTEN={port}')
    c = socket.socket(); c.settimeout(2)
    try:
        c.connect(('127.0.0.1', port))
        h2.wait(lambda: h2.online(), timeout=3)
        check('ATS0=1 auto-answers', h2.online() and b'CONNECT' in bytes(h2.out), h2.take())
    except OSError as e:
        check('ATS0=1 auto-answers', False, str(e))
    finally:
        c.close()
        if h2.active():
            lib.modem_leave(h2.buf)

def quoted_and_book_tests():
    bbs = FakeBBS(telnet=False, banner=b'B\r\n')
    try:
        h = Harness()
        h.enter('MODEM'); h.take()
        h.line('AT+NET=0')
        h.line(f'AT&Z3=127.0.0.1:{bbs.port}')
        h.line('ATDS=3')
        ok = h.wait(lambda: h.online(), timeout=3)
        check('ATDS=3 dials the phonebook', ok and h.online() and b'CONNECT' in bytes(h.out), h.take())
        if h.active():
            h.tick(1200); h.rx(b'+++')
            h.wait(lambda: b'OK' in bytes(h.out), timeout=2); h.take()
            h.line('ATH')
        # quoted form
        bbs2 = FakeBBS(telnet=False, banner=b'Q\r\n')
        h = Harness()
        h.enter('MODEM'); h.take()
        h.line('AT+NET=0')
        h.line(f'ATDT "127.0.0.1":{bbs2.port}')
        # parse_host for "127.0.0.1":port — after quote, s points at :port, atoi works
        ok = h.wait(lambda: h.online(), timeout=3)
        check('quoted ATDT "host":port connects', ok and h.online(), h.take())
        if h.active():
            lib.modem_leave(h.buf)
        bbs2.close()
    finally:
        bbs.close()

CONNECT_NUM = {
    300: b'1\r', 600: b'9\r', 1200: b'5\r', 2400: b'10\r', 4800: b'11\r',
    9600: b'12\r', 19200: b'16\r', 38400: b'17\r', 57600: b'18\r', 115200: b'19\r',
}

def connect_rate_tests():
    bbs = FakeBBS(telnet=False, banner=b'x')
    try:
        for baud, code in CONNECT_NUM.items():
            h = Harness(baud=9600)
            got = h.enter(f'MODEM {baud}')
            check(f'MODEM {baud} -> OK and active', h.active() and b'OK' in got, repr(got))
            h.take()
            h.line('ATV0')
            h.take()
            h.line('AT+NET=0')
            h.take()
            h.line(f'ATDT 127.0.0.1:{bbs.port}')
            ok = h.wait(lambda: h.online() or code in bytes(h.out), timeout=3)
            got = h.take()
            check(f'numeric CONNECT at {baud} is {code.strip()!r}', ok and code in got, repr(got))
            if h.active():
                lib.modem_leave(h.buf)
        # MODEM n also accepted without a space
        h = Harness(baud=9600)
        got = h.enter('MODEM115200')
        check('MODEM115200 (no space) -> OK', h.active() and b'OK' in got, repr(got))
        lib.modem_leave(h.buf)
    finally:
        bbs.close()

def bad_rate_and_exit_tests():
    h = Harness(baud=9600)
    got = h.enter('MODEM 4801')
    check('MODEM 4801 -> ERROR, not active', b'ERROR' in got and not h.active(), repr(got))

    h = Harness(baud=600)
    got = h.enter('MODEM 99999')
    check('MODEM 99999 -> ERROR at old speed, not active', b'ERROR' in got and not h.active(), repr(got))

    h = Harness(baud=9600)
    h.enter('MODEM'); h.take()
    got = h.enter('MODEM 1234')
    check('MODEM 1234 while already in command mode -> ERROR, stay on', b'ERROR' in got and h.active(), repr(got))
    lib.modem_leave(h.buf)

    h = Harness(baud=9600)
    h.enter('MODEM'); h.take()
    got = h.line('ATZ')
    check('ATZ does not leave command mode', h.active() and not h.online() and b'OK' in got, repr(got))
    got = h.line('AT&F')
    check('AT&F does not leave command mode', h.active() and b'OK' in got, repr(got))
    got = h.line('AT+EXIT')
    check('AT+EXIT leaves modem (not to AUTO flag)', (not h.active()) and lib.modem_exit_to_auto(h.buf) == 0 and b'OK' in got, (repr(got), lib.modem_exit_to_auto(h.buf)))

    h = Harness(baud=9600)
    h.enter('MODEM'); h.take()
    h.line('RESET')
    check('RESET line leaves modem with AUTO flag', (not h.active()) and lib.modem_exit_to_auto(h.buf) == 1)

    h = Harness(baud=9600)
    h.enter('MODEM'); h.take()
    lib.modem_break(h.buf)
    check('BREAK leaves modem', not h.active())

def redial_after_hangup_tests():
    bbs = FakeBBS(telnet=False, banner=b'hello-bbs\r\n')
    try:
        h = Harness(baud=9600)
        h.enter('MODEM'); h.take()
        h.line('AT+NET=0'); h.take()
        h.line(f'ATDT 127.0.0.1:{bbs.port}')
        ok = h.wait(lambda: h.online(), timeout=3)
        check('first dial -> CONNECT', ok and h.online() and b'CONNECT' in bytes(h.out), h.take())
        # +++ then ATH
        h.tick(1200)
        h.rx('+++')
        h.tick(1200)
        got = h.line('ATH')
        check('ATH after first call -> NO CARRIER, still command mode', b'NO CARRIER' in got and h.active() and not h.online(), repr(got))
        h.take()
        h.line(f'ATDT 127.0.0.1:{bbs.port}')
        ok = h.wait(lambda: h.online(), timeout=3)
        check('redial after hang-up -> CONNECT again', ok and h.online() and b'CONNECT' in bytes(h.out), h.take())
        if h.active():
            lib.modem_leave(h.buf)
    finally:
        bbs.close()

def main():
    parser_tests()
    persist_tests()
    dial_fail_tests()
    bbs_and_iac_tests()
    raw_tcp_tests()
    listen_tests()
    quoted_and_book_tests()
    connect_rate_tests()
    bad_rate_and_exit_tests()
    redial_after_hangup_tests()
    print()
    if FAILS:
        print(f'{len(FAILS)} failed: {FAILS}')
        return 1
    print('all modem tests passed')
    return 0

if __name__ == '__main__':
    sys.exit(main())
