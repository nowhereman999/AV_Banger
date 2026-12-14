#!/usr/bin/env python3
"""v0.3 MIDI test over the control socket (same proto_feed() parser as the UART).
Checks: synth loaded, 5C packets + 5D MIDI mode (F5 exit) + AA 2F frames reach the synth
and produce non-silent audio (AA 2E query: events, voices, peak), every GM channel-voice
message type, GM reset sysex, panic (5E), MIDI volume (5F), short cmds still in sync.
Then a dense test (default 64 notes on 15 channels + drums) with daemon CPU and xruns.
Usage: python3 test_midi.py [sock] [--notes 64] [--log /tmp/cocomixer.log] [--quiet]"""
import socket, sys, time, argparse, os
ap = argparse.ArgumentParser(); ap.add_argument('sock', nargs='?', default='/tmp/cocomixer.sock')
ap.add_argument('--notes', type=int, default=64); ap.add_argument('--log', default='/tmp/cocomixer.log')
ap.add_argument('--secs', type=float, default=10)
ap.add_argument('--pid', type=int, default=int(os.environ.get('COCOMIXER_TEST_PID', '0')),
                help='exact daemon PID for CPU metrics; never discovers another process')
a = ap.parse_args()
def frame(cmd, *d):
    b = bytes([0xAA, cmd, len(d), *d]); return b + bytes([sum(b) & 0xFF])
s = socket.socket(socket.AF_UNIX); s.connect(a.sock); s.settimeout(0.5)
def query(f, n):
    s.sendall(f); r = b''
    try:
        while len(r) < n:
            chunk = s.recv(n - len(r))
            if not chunk: break
            r += chunk
    except socket.timeout: pass
    return r
def mq():
    r = query(frame(0x2E), 12)
    assert len(r) == 12 and r == frame(0x2E, *r[3:11]), r.hex(' ')
    return dict(flags=r[3], voices=r[4], ev=r[5] << 16 | r[6] << 8 | r[7], peak=r[8] << 8 | r[9], vol=r[10])
def pkt(*b): return bytes([0x5C, len(b), *b])
ok = True
def check(name, c, info=''):
    global ok; ok &= bool(c); print(f"{'PASS' if c else 'FAIL'}  {name} {info}")

check('version 0.5', query(frame(0x2B), 6) == frame(0x2B, 0, 5))
for _ in range(100):
    m = mq()
    if m['flags'] & 2: break
    time.sleep(0.1)
check('synth enabled + soundfont loaded', m['flags'] == 3, m)
query(frame(0x2B), 6)
s.sendall(b'\x5B\x60' + pkt(0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7)); time.sleep(0.05)   # quiet master, GM reset
e0 = mq()['ev']; mq()
# 5C packets: program, CC set (running status), note on
s.sendall(pkt(0xC0, 0) + pkt(0xB0, 7, 110, 10, 64, 11, 127, 91, 70, 93, 40) + pkt(0x90, 60, 100, 64, 100, 67, 100))
time.sleep(0.3); m = mq()
check('5C packets -> events counted', m['ev'] - e0 == 1 + 5 + 3, m)
check('notes sounding (voices > 0)', m['voices'] > 0, m)
check('audio non-silent (peak > 300)', m['peak'] > 300, m)
check('short cmds in sync after 5C', query(frame(0x2B), 6) == frame(0x2B, 0, 5))
# vibrato, pitch bend, aftertouch, sustain
s.sendall(pkt(0xB0, 1, 127) + pkt(0xE0, 0, 0x60) + pkt(0xD0, 100) + pkt(0xA0, 60, 90) + pkt(0xB0, 64, 127))
time.sleep(0.2); e1 = mq()['ev']; check('mod/bend/chan+poly aftertouch/sustain accepted', e1 - m['ev'] == 5, e1 - m['ev'])
s.sendall(pkt(0x80, 60, 0, 64, 0, 67, 0)); time.sleep(0.2)
check('sustain holds notes after note off', mq()['voices'] > 0)
s.sendall(pkt(0xB0, 64, 0, 121, 0, 123, 0)); time.sleep(0.6); mq(); time.sleep(0.4)
check('sustain off + reset ctrl + all notes off -> silent', mq()['voices'] == 0, mq())
# MIDI mode: 5D ... F5 ; data bytes may be AA (as a status: poly AT ch 11) or any value
e2 = mq()['ev']
s.sendall(b'\x5D' + bytes([0xC1, 48, 0x91, 55, 90, 59, 90, 62, 90, 0xAA, 55, 10, 0x99, 36, 120, 42, 100]))
r = query(frame(0x2B), 6)          # inside MIDI mode a frame is just MIDI bytes: no reply
check('5D MIDI mode: AA frame bytes are MIDI data (no reply)', r == b'', r.hex(' '))
s.sendall(b'\xF5'); time.sleep(0.3); m = mq()
check('F5 exits; 5D stream passed AA etc. as MIDI', m['voices'] > 0 and m['ev'] - e2 >= 7, m)
check('frames work again after F5', query(frame(0x2B), 6) == frame(0x2B, 0, 5))
s.sendall(bytes([0x5D, 0x81, 55, 0, 59, 0, 62, 0, 0xF5])); time.sleep(0.05)
check('AA 2F frame MIDI', (s.sendall(frame(0x2F, 0x92, 72, 80)), time.sleep(0.2), mq())[2]['voices'] > 0)
s.sendall(b'\x5F\x40'); time.sleep(0.05); check('5F MIDI volume', mq()['vol'] == 0x40)
s.sendall(b'\x5E'); time.sleep(0.5); mq(); time.sleep(0.3)
check('5E panic silences synth', mq()['voices'] == 0)
s.sendall(b'\x5F\xFF')
# sfx still OK alongside
s.sendall(b'\x81\x82'); time.sleep(0.05); r = query(frame(0x2A), 11)
check('sfx still play alongside MIDI', (r[3] << 8 | r[4]) != 0, r.hex(' ')); s.sendall(b'\x50')

# ---- dense GM test ----
pid = a.pid if a.pid > 0 and os.path.exists(f'/proc/{a.pid}/stat') else None
def cpu_ticks(): return sum(map(int, open(f'/proc/{pid}/stat').read().rsplit(')', 1)[1].split()[11:13]))
def xr():
    try: return open(a.log, errors='ignore').read().count('XRUN')
    except OSError: return -1
progs = [0, 48, 33, 24, 40, 56, 65, 73, 19, 0, 11, 89, 4, 61, 71, 52]
setup = b''
for c in range(16):
    if c != 9: setup += pkt(0xC0 | c, progs[c]) + pkt(0xB0 | c, 7, 100, 10, (c * 37) % 128, 91, 60, 93, 30, 1, 40)
s.sendall(setup)
x0, t0, w0 = xr(), cpu_ticks() if pid else 0, time.time()
notes = bytearray()
for i in range(a.notes):
    c = i % 15; c += c >= 9
    notes += pkt(0x90 | c, 36 + (i * 7) % 60, 70 + i % 50)
s.sendall(bytes(notes))
maxv, pk, beat = 0, 0, 0
while time.time() - w0 < a.secs:
    s.sendall(pkt(0x99, 36, 110, 42, 90, 38 if beat & 1 else 44, 100)); beat += 1
    time.sleep(0.25); m = mq(); maxv = max(maxv, m['voices']); pk = max(pk, m['peak'])
dt = time.time() - w0
cpu = (cpu_ticks() - t0) / os.sysconf('SC_CLK_TCK') / dt * 100 if pid else -1
rss = int([l for l in open(f'/proc/{pid}/status') if l.startswith('VmRSS')][0].split()[1]) // 1024 if pid else -1
s.sendall(b'\x5E'); time.sleep(0.3)
x1 = xr()
print(f"dense: {a.notes} notes + drums for {dt:.1f} s: max synth voices {maxv}, peak {pk}, daemon CPU {cpu:.1f}% of one core, RSS {rss} MB, xruns +{x1 - x0}")
check('dense test: audio, no xruns', pk > 1000 and x1 - x0 == 0, f'xruns +{x1 - x0}')
s.sendall(b'\x5B\xFF')
print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(0 if ok else 1)
