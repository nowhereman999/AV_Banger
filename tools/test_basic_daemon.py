#!/usr/bin/env python3
"""test_basic_daemon.py - AV_Banger 1.2 BASIC/AUTO link through the real avbangerd (silent).
GPL-2.0-or-later.

Runs a private avbangerd (ALSA null, own socket) on a pseudo-terminal instead of the GPIO UART.
A pty cannot produce framing errors, so the daemon runs with COCOMIXER_TEST_MARKED=1 and the
test writes the marks itself exactly as Linux delivers them with PARMRK (FF 00 00 = break).
Checks the plumbing: poll loop, mode changes, text commands reaching the mixer, VERSION over
the serial link with CAP_BASIC, and that -A off keeps the 1.1 behaviour. With AVB_LINK115200=1 it
also checks the 38400 -> 115200 handshake (0x2C request, 0x2D confirm, BREAK/timeout fallback)
while BASIC mode stays on.

  python3 tools/test_basic_daemon.py [--bin ./avbangerd]
"""
import argparse, math, os, select, socket, struct, subprocess, sys, tempfile, termios, time, wave
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}", flush=True)
    if not ok: FAILS.append(name)
def frame(cmd, *d):
    b = bytes([len(d), cmd, *d]); return b'\x7E' + b + bytes([(-sum(b)) & 0xFF])

class Run:
    def __init__(self, bin_, extra=(), env_extra=None, sfx_files=()):
        self.base = tempfile.mkdtemp(prefix='avbbasic-')
        os.makedirs(os.path.join(self.base, 'sfx')); os.makedirs(os.path.join(self.base, 'music'))
        with wave.open(os.path.join(self.base, 'sfx', '001.wav'), 'wb') as w:       # 2 s tone (never audible: ALSA null)
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050)
            w.writeframes(b''.join(struct.pack('<h', int(8000 * math.sin(i * 0.1))) for i in range(44100)))
        for sample in sfx_files:
            import shutil; shutil.copy(sample, os.path.join(self.base, 'sfx', os.path.basename(sample)))
        os.makedirs(os.path.join(self.base, 'chip'))
        tune = os.path.join(ROOT, 'testassets', 'gen', '001-sn76489.vgm')         # chip tune for CHIP n (silent)
        if os.path.exists(tune):
            import shutil; shutil.copy(tune, os.path.join(self.base, 'chip', '003-test tune.vgm'))
        # 1.4 music names: 006-name.ext like songs/chip; 007.wav (exact) wins over 007-other.wav
        for t in ('004', '300', '006-Solsbury-Hill', '007', '007-other'):          # music tracks for MUSIC n (silent)
            with wave.open(os.path.join(self.base, 'music', t + '.wav'), 'wb') as w:
                w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
                w.writeframes(b''.join(struct.pack('<hh', int(4000 * math.sin(i * 0.05)), 0) for i in range(88200)))
        self.m, s = os.openpty(); self.slave = os.ttyname(s); os.close(s)
        self.sock = os.path.join(self.base, 'avb.sock'); self.logf = os.path.join(self.base, 'daemon.log')
        env = dict(os.environ, COCOMIXER_TEST_MARKED='1', COCOMIXER_TEST_PACE='1')
        env.pop('AVB_LINK115200', None); env.update(env_extra or {})
        self.sfd = os.open(self.slave, os.O_RDWR | os.O_NOCTTY)        # only for reading the line speed
        self.p = subprocess.Popen([bin_, '-d', self.slave, '-s', self.sock, '-D', 'null', '-M', 'off', '-B', self.base,
                                   '-R', '0', '-g', '-1', *extra], env=env, stdout=open(self.logf, 'w'), stderr=subprocess.STDOUT)
        for _ in range(100):
            if os.path.exists(self.sock): break
            time.sleep(0.05)
        self.c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); self.c.connect(self.sock); self.c.settimeout(0.5)
        time.sleep(0.2)
    def w(self, b): os.write(self.m, b)
    def wp(self, b): os.write(self.m, b.replace(b'\xff', b'\xff\xff'))   # protocol bytes: data FF arrives as FF FF
    def read(self, secs=0.5):
        out = b''; t0 = time.time()
        while time.time() - t0 < secs:
            r, _, _ = select.select([self.m], [], [], 0.05)
            if r: out += os.read(self.m, 256)
            elif out: break
        return out
    def log(self): return open(self.logf).read()
    def speed(self): return termios.tcgetattr(self.sfd)[4]
    def wait_speed(self, sp, secs=1.0):
        t0 = time.time()
        while time.time() - t0 < secs:
            if self.speed() == sp: return True
            time.sleep(0.005)
        return False
    def wait_log(self, s, secs=2.0, n=1):
        t0 = time.time()
        while time.time() - t0 < secs:
            if self.log().count(s) >= n: return True
            time.sleep(0.02)
        return False
    def voices(self):
        self.c.sendall(frame(0x02)); r = self.c.recv(64)
        return r[3] << 8 | r[4] if len(r) >= 5 and r[0] == 0x7E else -1
    def stop(self):
        self.p.terminate()
        try: self.p.wait(5)
        except subprocess.TimeoutExpired: self.p.kill(); self.p.wait()
        os.close(self.m); os.close(self.sfd)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    r = Run(a.bin, ['-W', '100', '-I', '3'])
    try:
        check('daemon starts in AUTO', r.wait_log('link: AUTO at 38400'), '')
        r.wp(frame(0x01)); rep = r.read(1.0)
        ok = len(rep) == 8 and rep[:3] == b'\x7e\x04\x01' and rep[3] == 1 and rep[4] == 4
        caps = rep[5] << 8 | rep[6] if ok else 0
        check('VERSION over the serial link: 1.4', ok, rep.hex())
        check('VERSION caps include CAP_BASIC 0x4000', caps & 0x4000, f'0x{caps:04X}')
        check('valid frame locks FAST', r.wait_log('link: FAST 38400'))
        r.w(bytes([0x0A])); check('stop-all (0A) -> AUTO', r.wait_log('link: AUTO (stop-all)'))
        # first character of a 600-baud line as the PL011 reports it at 38400: one break per low run
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        check('slow breaks -> BASIC 600', r.wait_log('link: BASIC 600'))
        r.w(b'ASIC MODE\r')                                       # "B" was spent on detection
        check('first line "BASIC MODE" restored', r.wait_log('link: BASIC MODE at 600'))
        r.w(b'S1\r'); time.sleep(0.3)
        v = r.voices(); check('"S1" plays sfx 1', v > 0, f'voices 0x{v:04X}')
        r.w(b'STOP\r'); time.sleep(0.2)
        v = r.voices(); check('"STOP" stops it', v == 0, f'voices 0x{v:04X}')
        r.w(b'\xff\x00\x00'); check('one lone BREAK in BASIC = ML hello -> FAST', r.wait_log('ML hello'))
        r.wp(frame(0x0B, 0x55)); rep = r.read(1.0)
        check('PING answered after the hello', rep == frame(0x0B, 0x55), rep.hex())
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        # 9600: a short burst with framing errors, then the line at 9600
        n0 = r.log().count('link: BASIC 9600')
        r.w(b'\x80\xff\x00\x00\xf8'); check('9600 burst -> BASIC 9600', r.wait_log('link: BASIC 9600'))
        r.w(b'FX 1\r'); time.sleep(0.3)                        # "S" was spent: SFX 1 restored
        v = r.voices(); check('first line "SFX 1" restored and played', v > 0, f'voices 0x{v:04X}')
        r.w(b'S1:STOP\r'); time.sleep(0.2)
        check('"S1:STOP" -> silent', r.voices() == 0)
        # collision questions: the answer comes after the line (FF preamble, frame 13, -32768 = no renderer here)
        none = b'\xff' + frame(0x13, 0x80, 0, 0, 0, 0, 0, 0, 0)
        t0 = time.time(); r.w(b'WHERE 0\r'); rep = r.read(1.0); dt = (time.time() - t0) * 1000
        check('BASIC "WHERE 0" answered: FF 7E 08 13 8000 0000 0000 0000', rep == none and dt >= 15, f'{rep.hex()} {dt:.0f} ms')
        r.w(b'HIT 0,1:S1:HIT 0\r'); rep = r.read(1.0)
        check('BASIC "HIT 0,1:S1:HIT 0": one answer (the last question), S1 still plays', rep == none and r.voices() > 0, rep.hex())
        r.w(b'STOP\r'); time.sleep(0.2)
        r.w(b'HITTILE 0\r'); rep = r.read(0.5)
        check('BASIC malformed "HITTILE 0": no answer', rep == b'', rep.hex())
        r.w(b'S1:STOP\r'); time.sleep(0.2)
        check('BASIC still works after the questions', r.voices() == 0 and r.p.poll() is None)
        # 1.4 sound (CAPS2 0800): WAIT SFX holds the line (the next line runs once the sfx has ended), short words,
        # VOL bus,v, BUSPAN, ML frame 15
        def playing():
            r.c.sendall(frame(0x06)); x = r.c.recv(64)
            return len(x) >= 10 and x[2] == 0x06 and x[3] == 1
        def until(f, secs):
            t0 = time.time()
            while time.time() - t0 < secs:
                if f(): return time.time() - t0
                time.sleep(0.01)
            return None
        r.w(b'S1\rWAIT SFX 1\rMU 4\r'); time.sleep(0.3)
        check('WAIT SFX 1: the next line waits while sfx 1 (2 s) plays', r.voices() > 0 and not playing())
        dt = until(playing, 4.0)
        check('WAIT SFX 1: the next line ("MU 4") runs when it ends (~2 s)', dt is not None and 1.2 < dt + 0.3 < 2.8, f'{dt}')
        check('WAIT SFX logged', r.wait_log('BASIC: WAIT SFX 1 done'))
        r.w(b'XM\r'); until(lambda: not playing(), 1.0)
        t0 = time.time(); r.w(b'WS\rMUSIC 4\r'); dt = until(playing, 2.0)
        check('WAIT SFX with nothing playing: no wait', dt is not None and dt < 0.5, f'{dt}')
        r.w(b'XM:S1\r'); until(lambda: not playing() and r.voices() > 0, 1.0)
        r.w(b'WAIT SFX 9\rMU 4\r'); dt = until(playing, 2.0)
        check('WAIT SFX 9 while only sfx 1 plays: no wait', dt is not None and dt < 0.5 and r.voices() > 0, f'{dt}')
        r.w(b'STOP\r'); time.sleep(0.2)
        r.c.sendall(bytes([0x02, 3, 1, 200, 1])); time.sleep(0.1)                    # ML: sfx 1 looping on voice 3
        r.c.sendall(frame(0x15)); x = r.c.recv(64)
        check('ML frame 15 (any): 7E 04 15 once loops any s = 00 01 01 00', x == frame(0x15, 0, 1, 1, 0), x.hex())
        r.c.sendall(frame(0x15, 1)); x = r.c.recv(64)
        check('ML frame 15 sfx 1', x == frame(0x15, 0, 1, 0, 1), x.hex())
        r.w(b'WS\rMU 4\r'); dt = until(playing, 2.0)
        check('WAIT SFX ignores looping voices (they never end)', dt is not None and dt < 0.5, f'{dt}')
        r.w(b'STOP\r'); time.sleep(0.2)
        r.w(b'VOL 6,8:BUSPAN 6,0:VC 0,255:S1\r'); time.sleep(0.3)
        check('VOL 6,8:BUSPAN 6,0:VC 0,255:S1 accepted, S1 plays', r.voices() > 0 and 'not understood' not in r.log()[-400:])
        r.w(b'VOL 6,15:BP 0,128:STOP\r'); time.sleep(0.2)
        r.c.sendall(frame(0x0D)); x = r.c.recv(64)
        check('CAPS2 has 0800 (short words, sound)', len(x) >= 6 and x[2] == 0x0D and x[3] & 0x08, x.hex())
        # 1.4: MUSIC n plays music/NNN.* on the stream, STOP MUSIC / STOP stop it
        def stream():
            r.c.sendall(frame(0x06)); x = r.c.recv(64)
            return (x[3], x[4] << 8 | x[5]) if len(x) >= 10 and x[2] == 0x06 else (-1, -1)
        r.w(b'MUSIC 4\r'); time.sleep(0.4)
        st = stream(); check('"MUSIC 4" plays music/004 on the stream', st == (1, 4) and r.wait_log('music: playing track 4'), str(st))
        r.w(b'STOP MUSIC\r'); time.sleep(0.3)
        st = stream(); check('"STOP MUSIC" stops the stream', st[0] == 0, str(st))
        r.w(b'MUSIC 4,1:VOL 12\r'); time.sleep(0.4)
        st = stream(); check('"MUSIC 4,1" loops track 4', st == (1, 4), str(st))
        r.w(b'STOP\r'); time.sleep(0.3)
        st = stream(); check('plain "STOP" stops the music too', st[0] == 0, str(st))
        r.w(b'MUSIC 300\r'); time.sleep(0.4)
        st = stream(); check('"MUSIC 300" (above 255) plays music/300', st == (1, 300), str(st))
        r.w(b'MUSIC 0\r'); time.sleep(0.3)
        check('"MUSIC 0" stops', stream()[0] == 0)
        r.w(b'MUSIC 6\r'); time.sleep(0.4)
        started = r.wait_log('music: playing track 6 (wav): 006-Solsbury-Hill.wav', secs=5)
        st = stream(); check('1.4 "MUSIC 6" plays music/006-Solsbury-Hill.wav', started and st == (1, 6), str(st))
        r.w(b'MUSIC 7\r'); check('1.4 "MUSIC 7": exact 007.wav wins over 007-other.wav', r.wait_log('music: playing track 7 (wav): 007.wav'))
        r.w(b'STOP MUSIC\r'); time.sleep(0.3)
        # 1.4: CHIP n[,loop] / STOP CHIP / CHIP 0 / STOP on bus 4 (chip/003-test tune.vgm)
        def chip():
            r.c.sendall(frame(0x03)); x = r.c.recv(64)
            return (x[3] & 3, bool(x[3] & 0x80), x[4] << 8 | x[5]) if len(x) >= 14 and x[2] == 0x03 else (-1, False, -1)
        r.w(b'CHIP 3\r')
        # Pi 3 SID filter-table prewarm runs on the shared chip worker.
        # Wait for that worker rather than assuming desktop startup latency.
        deadline = time.monotonic() + 60
        while chip()[0] == 3 and time.monotonic() < deadline:
            time.sleep(0.05)
        st = chip(); check('1.4 "CHIP 3" plays chip/003-*.vgm once', st == (1, False, 3), str(st))
        r.w(b'STOP CHIP\r'); time.sleep(0.3)
        st = chip(); check('1.4 "STOP CHIP" stops it', st[0] == 0, str(st))
        r.w(b'CHIP 3,1\r'); time.sleep(0.4)
        st = chip(); check('1.4 "CHIP 3,1" loops tune 3', st == (1, True, 3), str(st))
        r.w(b'CHIP 0\r'); time.sleep(0.3)
        check('1.4 "CHIP 0" stops', chip()[0] == 0, str(chip()))
        r.w(b'CHIP 3,1:MUSIC 4\r'); time.sleep(0.4)
        check('1.4 "CHIP 3,1:MUSIC 4" plays both', chip()[0] == 1 and stream() == (1, 4), f'{chip()} {stream()}')
        r.w(b'STOP\r'); time.sleep(0.3)
        check('1.4 plain "STOP" stops chip music and the stream', chip()[0] == 0 and stream()[0] == 0, f'{chip()} {stream()}')
        # 1.4 positions: MUSIC n,loop,pos / MUSIC n,pos / SEEK bus,pos, frame 12 position query, CAPS2 0100
        def pos(bus=1):
            r.c.sendall(frame(0x12, bus)); x = r.c.recv(64)
            if len(x) < 14 or x[2] != 0x12: return None
            return x[4], int.from_bytes(x[5:9], 'big'), int.from_bytes(x[9:13], 'big')
        r.c.sendall(frame(0x0D)); x = r.c.recv(64)
        check('CAPS2 has the seek bit 0x0100 (with 0040 routes, 0080 places)', len(x) >= 6 and x[2] == 0x0D and x[3] & 0x01 and x[4] & 0xC0 == 0xC0, x.hex())
        r.w(b'MUSIC 4,0,1.5\r')
        check('"MUSIC 4,0,1.5" starts track 4 at 1.5 s', r.wait_log('music: playing track 4 (wav) from 0:01.500'))
        p = pos(); check('position query: playing, ~1.5 s of 2.0 s', p and p[0] == 1 and 1500 <= p[1] <= 2000 and p[2] == 2000, str(p))
        time.sleep(0.8)
        check('... and ends 0.5 s later (STREAM_END)', stream()[0] == 0, str(stream()))
        r.w(b'MUSIC 4,1\r'); time.sleep(0.3)
        r.w(b'SEEK 1,0:00.5\r'); check('"SEEK 1,0:00.5" while looping', r.wait_log('music: seek to 0:00.500'))
        r.w(b'SEEK 1,75%\r'); check('"SEEK 1,75%" = 1.5 s of 2 s', r.wait_log('music: seek to 0:01.500'))
        r.w(b'SEEK 1,5\r'); check('"SEEK 1,5" on a looping 2 s track wraps to 1 s', r.wait_log('music: seek to 0:01.000'))
        r.w(b'SEEK 3,10\r'); check('"SEEK 3,10" refused with a log line', r.wait_log('seek: bus 3 has no seek'))
        r.w(b'SEEK 2,10\r'); check('"SEEK 2,10" with no song: logged', r.wait_log('seek: bus 2 (songs): no song playing'))
        st = stream(); check('track 4 still looping after the seeks', st == (1, 4), str(st))
        r.w(b'SEEK 1,9\r'); time.sleep(0.2)
        r.w(b'STOP MUSIC\r'); time.sleep(0.3)
        r.w(b'MUSIC 4,2:30\r'); check('"MUSIC 4,2:30" past the end of a 2 s track: ends at once', r.wait_log('start position is past the end'))
        time.sleep(0.3); check('... stream stopped', stream()[0] == 0, str(stream()))
        r.w(b'MUSIC 4\r'); time.sleep(0.3)
        r.w(b'SEEK 1,0:09\r'); check('"SEEK 1,0:09" past the end (no loop): track ends', r.wait_log('track ends'))
        time.sleep(0.3); check('... stream stopped', stream()[0] == 0, str(stream()))
        r.w(b'SEEK 1,1\r'); check('"SEEK 1,1" with nothing playing: logged', r.wait_log('seek: bus 1 (stream): nothing playing'))
        r.w(b'MUSIC 4,1\r'); time.sleep(0.3); r.c.sendall(b'\x22'); time.sleep(0.2)          # pause, then seek
        n0 = r.log().count('music: seek to 0:01.250')
        r.w(b'SEEK 1,1.25\r'); r.wait_log('music: seek to 0:01.250', n=n0 + 1); time.sleep(0.3)
        p = pos(); check('SEEK while paused: stays paused at the position', p and p[0] == 2 and 1250 <= p[1] <= 1260, str(p))
        r.c.sendall(b'\x23'); time.sleep(0.3); p = pos()
        check('... resume plays on from there', p and p[0] == 1 and p[1] > 1260, str(p))
        r.w(b'STOP MUSIC\r'); time.sleep(0.2)
        r.w(b'MUSIC 300,1,50%\r'); check('"MUSIC 300,1,50%" starts track 300 at 1 s', r.wait_log('music: playing track 300 (wav) loop from 0:01.000'))
        r.w(b'STOP MUSIC\r'); time.sleep(0.2)
        def routes():
            r.c.sendall(frame(0x10)); x = r.c.recv(64)
            return x[3:13] if len(x) >= 14 and x[2] == 0x10 else b''
        r.w(b'ROUTE 2,0,8,1\r'); time.sleep(0.2)
        check('BASIC "ROUTE 2,0,8,1": songs on jack + HDMI + USB 1 (mask 0103)', routes() == bytes([0, 1, 1, 3, 0, 1, 0, 1, 0, 1]), routes().hex())
        r.w(b'ROUTE 0,255\r'); time.sleep(0.2)
        check('BASIC "ROUTE 0,255": every bus on all wired outputs (8000)', routes() == bytes([0x80, 0] * 5), routes().hex())
        r.w(b'ROUTE 4,0,BT:ROUTE 0,0\r'); time.sleep(0.2)
        check('BASIC "ROUTE 4,0,BT:ROUTE 0,0": back to output 0 (1.3 form)', routes() == bytes([0, 1] * 5), routes().hex())
        def places():
            r.c.sendall(frame(0x11)); x = r.c.recv(64)
            return x[3:13] if len(x) >= 14 and x[2] == 0x11 else b''
        r.w(b'BUSROOM 2,180\r'); time.sleep(0.2)
        check('BASIC "BUSROOM 2,180": songs from behind (01 80)', places() == bytes([0, 0, 1, 0x80, 0, 0, 0, 0, 0, 0]), places().hex())
        r.w(b'BUSSPK 4,2:BUSFILL 3\r'); time.sleep(0.2)
        check('BASIC "BUSSPK 4,2:BUSFILL 3": chip on the sub, live MIDI fill', places() == bytes([0, 0, 1, 0x80, 3, 0xFB, 2, 2, 0, 0]), places().hex())
        r.w(b'BUSSPK 1,6,7\r'); time.sleep(0.2)
        check('BASIC "BUSSPK 1,6,7": stream on the back pair (mask C0)', places()[:2] == bytes([3, 0xC0]), places().hex())
        r.w(b'BUSFRONT 0\r'); time.sleep(0.2)
        check('BASIC "BUSFRONT 0": every bus back to front L/R', places() == bytes(10), places().hex())
        check('BASIC idle 3 s -> AUTO', r.wait_log('link: AUTO (BASIC idle', 4.5))
        r.w(b'\x80\xff\x00\x00\xf8'); r.wait_log('link: BASIC 9600', 1, n=2); r.w(b'BASIC MODE\r'); time.sleep(0.05)
        r.w(b'\xff\x00\x00\xff\x00\x05\xff\x00\x00')        # e.g. 600-baud text while locked at 9600
        # REV-16: the speed is sticky; 3 bad bytes in one burst (R1) are another speed
        check('BASIC: several framing errors -> AUTO', r.wait_log('speed lost (was BASIC 9600: bad bytes in a burst)') and r.wait_log('link: AUTO (other speed)'))
        r.w(b'\x80\xff\x00\x00\xf8'); r.wait_log('link: BASIC 9600', 1, n=3); r.w(b'BASIC MODE\r')
        r.w(b'RESET\r'); check('RESET -> AUTO', r.wait_log('link: AUTO (RESET)'))
        check('daemon still running', r.p.poll() is None)
        check('pty port: lossy-break (USB adapter) rules on', 'link: break reports lossy' in r.log())
    finally:
        r.stop()
    r = Run(a.bin, [], {'AVB_SERIAL_BREAKS': 'exact'})
    try:
        check('AVB_SERIAL_BREAKS=exact: GPIO rules forced', r.wait_log('link: break reports exact', 2))
    finally:
        r.stop()
    # -A off: exactly the 1.1 link (no marks, no modes)
    r = Run(a.bin, ['-A', 'off'])
    try:
        r.w(frame(0x01)); rep = r.read(1.0)                    # no marks with -A off: FF is plain FF
        caps = rep[5] << 8 | rep[6] if len(rep) == 8 else 0
        check('-A off: VERSION 1.4 without CAP_BASIC', len(rep) == 8 and not caps & 0x4000, rep.hex())
        check('-A off: no link mode messages', 'link:' not in r.log())
        r.w(bytes([0x81])); time.sleep(0.3); check('-A off: one-byte sfx plays', r.voices() > 0)
    finally:
        r.stop()
    # BASIC mode on + AVB_LINK115200=1: a CoCo 3 program can still switch the link to 115200
    REQ = (0x2C, 1, 0xC2, 0, 2, 0x17)
    r = Run(a.bin, ['-W', '100', '-I', '3'], {'AVB_LINK115200': '1'})
    try:
        check('115200+BASIC: starts in AUTO with negotiation enabled',
              r.wait_log('link: AUTO at 38400') and 'negotiated 115200 enabled from AUTO/FAST 38400' in r.log())
        r.wp(frame(0x0D)); rep = r.read(1.0)
        check('115200+BASIC: CAPS2 advertises the link-rate bit 0x20', len(rep) == 6 and rep[2] == 0x0D and rep[4] & 0x20, rep.hex())
        r.wp(frame(0x01)); rep = r.read(1.0)
        caps = rep[5] << 8 | rep[6] if len(rep) == 8 else 0
        check('115200+BASIC: VERSION 1.4 keeps CAP_BASIC', len(rep) == 8 and rep[4] == 4 and caps & 0x4000, rep.hex())
        r.w(bytes([0x0A])); r.wait_log('link: AUTO (stop-all)')
        # BASIC 9600 still works with the option on, and a request there is not taken
        r.w(b'\x80\xff\x00\x00\xf8'); check('115200+BASIC: 9600 burst -> BASIC 9600', r.wait_log('link: BASIC 9600'))
        r.w(b'FX 1\r'); time.sleep(0.3)
        check('115200+BASIC: BASIC "SFX 1" plays', r.voices() > 0)
        r.w(b'S1:STOP\r'); time.sleep(0.2)
        r.wp(frame(*REQ, 0x41)); rep = r.read(0.4)
        # REV-16: a binary frame is 3+ non-text bytes at 9600 = another speed (R1): not taken, the link looks again (AUTO 38400)
        check('115200+BASIC: request in BASIC 9600 not taken', 0x2C not in rep[:3] and r.speed() != termios.B115200, rep.hex())
        check('115200+BASIC: binary frame in BASIC 9600 -> AUTO 38400 (sticky speed lost)', r.wait_log('link: AUTO (other speed)') and r.wait_speed(termios.B38400))
        # from AUTO, no confirm: 115200 for 500 ms, then back to AUTO 38400
        r.wp(frame(*REQ, 0x53)); rep = r.read(0.3)
        check('115200+BASIC: request from AUTO acknowledged', rep == frame(0x2C, 0, 1, 0xC2, 0, 0x53), rep.hex())
        check('115200+BASIC: line switched to 115200', r.wait_speed(termios.B115200))
        check('115200+BASIC: no confirm -> 38400 AUTO', r.wait_log('recovered startup rate 38400', 2.0)
              and r.wait_speed(termios.B38400) and r.wait_log('link: AUTO (forced)'))
        r.wp(frame(0x0B, 0x31)); rep = r.read(1.0)
        check('115200+BASIC: PING at 38400 after the fallback', rep == frame(0x0B, 0x31), rep.hex())
        # from FAST (the PING locked it), with confirm, as COCOWAR does it
        r.wp(frame(*REQ, 0x53)); rep = r.read(0.3)
        check('115200+BASIC: request from FAST acknowledged', rep == frame(0x2C, 0, 1, 0xC2, 0, 0x53), rep.hex())
        r.wait_speed(termios.B115200)
        t0 = time.time(); r.w(bytes([0x7E, 2, 0x2D, 0x53, 0xAC, 0xD2]))
        select.select([r.m], [], [], 0.3); dt = (time.time() - t0) * 1000; rep = r.read(0.3)
        check('115200+BASIC: confirm answered well inside 73 ms', rep == frame(0x2D, 0, 1, 0xC2, 0) and dt < 73, f'{rep.hex()} {dt:.1f} ms')
        check('115200+BASIC: log says confirmed', r.wait_log('115200 confirmed'))
        r.wp(frame(0x0B, 0xFF, 0x00)); rep = r.read(1.0)
        check('115200+BASIC: PING with FF 00 data at 115200', rep == frame(0x0B, 0xFF, 0x00), rep.hex())
        r.w(bytes([0x0A])); time.sleep(4.0)                    # stop-all and > FAST idle: link stays at 115200
        r.wp(frame(0x0B, 0x22)); rep = r.read(1.0)
        check('115200+BASIC: stop-all and idle keep 115200', rep == frame(0x0B, 0x22) and r.speed() == termios.B115200, rep.hex())
        r.w(b'\xff\x00\x00')                                   # BREAK (COCOWAR exit / recover)
        check('115200+BASIC: BREAK -> 38400 AUTO', r.wait_log('recovered startup rate 38400', 2.0, n=2)
              and r.wait_speed(termios.B38400) and r.wait_log('link: AUTO (forced)', n=2))
        r.w(b'\x80\xff\x00\x00\xf8'); check('115200+BASIC: BASIC 9600 works after leaving 115200', r.wait_log('link: BASIC 9600', n=2))
        r.w(b'FX 1\r'); time.sleep(0.3)
        check('115200+BASIC: "SFX 1" plays after leaving 115200', r.voices() > 0)
        check('115200+BASIC: daemon still running', r.p.poll() is None)
    finally:
        r.stop()
    # WAIT SFX gives up after AVB_WAIT_SFX_MAX_MS (10 s by default)
    r = Run(a.bin, ['-W', '100'], {'AVB_WAIT_SFX_MAX_MS': '600'})
    try:
        r.w(b'\x80\xff\x00\x00\xf8'); r.wait_log('link: BASIC 9600')
        r.w(b'BASIC MODE\r'); r.wait_log('link: BASIC MODE')
        t0 = time.time(); r.w(b'S1\rWS\rSTOP\r')
        ok = r.wait_log('WAIT SFX gave up after 600 ms', 3.0); dt = time.time() - t0
        time.sleep(0.2)
        check('WAIT SFX gives up after its limit, then the next line runs', ok and dt < 1.5 and r.voices() == 0, f'{dt:.2f} s')
    finally:
        r.stop()
    # without AVB_LINK115200 the request is ignored, as in 1.4
    r = Run(a.bin, ['-W', '100'])
    try:
        r.wp(frame(0x0D)); rep = r.read(1.0)
        check('BASIC only: CAPS2 link-rate bit clear', len(rep) == 6 and not rep[4] & 0x20, rep.hex())
        r.wp(frame(*REQ, 0x53)); rep = r.read(0.4)
        check('BASIC only: request ignored, line stays 38400', rep == b'' and r.speed() == termios.B38400, rep.hex())
    finally:
        r.stop()
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    return 1 if FAILS else 0

if __name__ == '__main__':
    sys.exit(main())
