#!/usr/bin/env python3
"""AV_Banger 1.3 outputs integration test (silent).

Starts a private avbangerd (ALSA "null" for output 0, paced, captured) with a FAKE
/sys/class/sound tree and COCOMIXER_TEST_USBDEV=null, so "USB DACs" and the "HDMI"
output are wall-clock-paced test sinks whose audio goes to capture files. Checks the
OUTPUTS query, version/caps, the new command bytes (0D 0E 0F 3A-3F; 1.4: 24, 3B FF, frame 10; 25, frame 11), sub-only and
rear-left-only at the same time on 7.1, ALSA 5.1 channel-map remapping, pan to all
outputs, output volume, bus routing and USB hot-plug (unplug, sounds dropped, replug), and the
Bluetooth output 5 (-a test): option parsing, off by default, music only (left out of FF), bus
routing, headset off at start / disconnect mid-song / refusing / reconnect without stalling the mixer.
Never touches /sys, ALSA hardware, the serial port or another daemon.

  tools/test_outputs.py [--bin ./avbangerd] [--keep DIR]
"""
import argparse, array, math, os, shutil, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_v1
from test_v1 import Daemon, check, ROOT

USB = '/devices/platform/soc/3f980000.usb/usb1/1-1'
def plug(root, card, port, ch=2, chmap=None):
    dev = os.path.join(root, USB.lstrip('/'), port.rsplit('.', 1)[0] if port.count('.') > 1 else '', port, port + ':1.0')
    dev = os.path.normpath(dev); os.makedirs(dev, exist_ok=True)
    cd = os.path.join(root, 'class/sound', f'card{card}'); os.makedirs(cd, exist_ok=True)
    with open(os.path.join(cd, 'avb_test_channels'), 'w') as f: f.write(str(ch))
    if chmap:
        with open(os.path.join(cd, 'avb_test_chmap'), 'w') as f: f.write(chmap)
    if os.path.lexists(os.path.join(cd, 'device')): os.unlink(os.path.join(cd, 'device'))
    os.symlink(dev, os.path.join(cd, 'device'))
def unplug(root, card): shutil.rmtree(os.path.join(root, 'class/sound', f'card{card}'))

class Cap:
    def __init__(self, path, nch): self.path, self.nch = path, nch
    def size(self): return os.path.getsize(self.path) if os.path.exists(self.path) else 0
    def mark(self): return self.size() // (2 * self.nch) * (2 * self.nch)   # whole frames
    def rms(self, a, b=None):
        """per-channel rms between byte offsets a and b"""
        b = self.size() if b is None else b
        with open(self.path, 'rb') as f:
            a -= a % (2 * self.nch); f.seek(a); d = array.array('h'); raw = f.read(max(0, b - a)); raw = raw[:len(raw) // (2 * self.nch) * 2 * self.nch]; d.frombytes(raw)
        n = len(d) // self.nch
        return [math.sqrt(sum(d[i] ** 2 for i in range(c, len(d), self.nch)) / n) if n else 0.0 for c in range(self.nch)]

def window(d, caps, secs=0.45, pre=0.12):
    time.sleep(pre); a = [c.mark() for c in caps]; f0 = d.frames(); time.sleep(secs)
    return [c.rms(m) for c, m in zip(caps, a)], test_v1.rms(d.cap, f0, d.frames())

def lr0(d, f0, f1):
    import array as A
    with open(d.cap, 'rb') as f:
        f.seek(f0 * 4); x = A.array('h'); x.frombytes(f.read((f1 - f0) * 4))
    n = len(x) // 2 or 1
    return math.sqrt(sum(v * v for v in x[0::2]) / n), math.sqrt(sum(v * v for v in x[1::2]) / n)

def wait_out(d, o, nch, secs):
    t0 = time.time()
    while time.time() - t0 < secs:
        r = d.ask(0x0C)
        if r and r[o] == nch: return True, time.time() - t0
        time.sleep(0.05)
    return False, time.time() - t0

def bt_tests(a, base):
    """Bluetooth output 5 (-a): option parsing, music only, routing, disconnect/reconnect (test sink)."""
    import subprocess
    for bad in ('bogus', '00:11:22:33:44:5', '00:11:22:33:44:5G', 'pcm:', '001122334455'):
        p = subprocess.run([a.bin, '-n', '-a', bad], capture_output=True, text=True, timeout=10)
        check(f'-a {bad!r} rejected', p.returncode == 1 and 'Bluetooth address' in p.stderr, p.stderr.strip())
    b3 = os.path.join(base, 'bt'); test_v1.make_base(b3, False); r3 = os.path.join(b3, 'sys'); os.makedirs(os.path.join(r3, 'class/sound'))
    flag = os.path.join(r3, 'avb_test_bt'); pre = os.path.join(b3, 'out')
    os.environ.update(COCOMIXER_TEST_SYSFS=r3, COCOMIXER_TEST_OUTCAP=pre)
    d = Daemon(a.bin, b3, extra=('-U', 'off', '-H', 'off', '-a', 'test', '-S', '1'))
    o5 = Cap(pre + '.5.raw', 2)
    log = lambda: open(os.path.join(b3, 'daemon-1.log')).read()
    try:
        time.sleep(1.0)
        r = d.ask(0x0C); check('BT headset off at start: output 5 absent, query still 9 bytes', r and len(r) == 9 and r[5] == 0, r and list(r))
        check('BT not connected: logged once', log().count('output 5: Bluetooth test not connected') == 1 and 'Bluetooth plug' not in log()
              and 'Bluetooth test (output 5, music only)' in log(), '')
        open(flag, 'w').close()
        ok, dt = wait_out(d, 5, 2, 4.5)
        check('BT headset on: output 5 = stereo within the 3 s retry', ok and dt < 4.0, f'{dt:.2f} s')
        check('BT open logged', 'output 5: Bluetooth test (music only), 2 ch' in log(), '')
        # music only: sfx to "all outputs" (FF) leaves the headset out
        f0 = d.frames(); d.send(bytes([0x0E, 2, 0xFF, 0x80, 0xFF])); (g5,), r0 = window(d, [o5])
        check('0E out FF: output 0 plays, Bluetooth silent', r0 > 1000 and max(g5) < 5, f'{g5} {r0:.0f}')
        time.sleep(0.8)
        d.send(bytes([0x02, 0, 2, 0xFF, 1])); time.sleep(0.1); d.send(bytes([0x3A, 0, 0xFF])); (g5,), r0 = window(d, [o5], 0.3)
        check('3A voice -> FF: Bluetooth still silent', r0 > 1000 and max(g5) < 5, f'{g5} {r0:.0f}')
        d.send(bytes([0x03, 0xFF])); time.sleep(0.3)
        d.send(bytes([0x82])); (g5,), r0 = window(d, [o5], 0.3)
        check('1-byte sfx 82: output 0 only', r0 > 1000 and max(g5) < 5, f'{g5} {r0:.0f}')
        time.sleep(0.8)
        d.send(bytes([0x0E, 2, 0xFF, 0x80, 5])); (g5,), r0 = window(d, [o5])
        check('0E out=5 (asked for by number): plays on Bluetooth', g5[0] > 1000 and r0 < 5, f'{g5} {r0:.0f}')
        time.sleep(0.8)
        # route the chip-music bus to Bluetooth (as ROUTE 4,BT does)
        d.send(bytes([0x3B, 4, 5, 0x10, 1, 1])); (g5,), r0 = window(d, [o5], 0.6, 0.5)
        check('3B chip bus -> 5: music on Bluetooth, output 0 silent', max(g5) > 200 and r0 < 5, f'{g5} {r0:.0f}')
        d.send(bytes([0x3B, 4, 0xFF])); (g5,), r0 = window(d, [o5], 0.5, 0.4)
        check('3B chip bus -> FF (all wired): output 0 plays, Bluetooth left out', r0 > 200 and max(g5) < 5, f'{g5} {r0:.0f}')
        d.send(bytes([0x24, 4, 0x00, 0x21])); (g5,), r0 = window(d, [o5], 0.5, 0.4)
        check('24 4 0021: chip on output 0 AND Bluetooth (named)', r0 > 200 and max(g5) > 200, f'{g5} {r0:.0f}')
        d.send(bytes([0x24, 4, 0x80, 0x20])); (g5,), r0 = window(d, [o5], 0.5, 0.4)
        check('24 4 8020: all wired + Bluetooth', r0 > 200 and max(g5) > 200, f'{g5} {r0:.0f}')
        d.send(bytes([0x3B, 4, 5])); time.sleep(0.2)
        # headset switched off mid-song
        f0 = d.frames(); t0 = time.time(); os.unlink(flag)
        ok = False
        while time.time() - t0 < 2.0:
            r = d.ask(0x0C)
            if r and r[5] == 0: ok = True; break
            time.sleep(0.05)
        dt = time.time() - t0
        check('BT disconnect: output 5 absent within ~1 s', ok and dt < 1.2, f'{dt:.2f} s')
        for _ in range(20):
            if 'output 5: gone (disconnected)' in log(): break
            time.sleep(0.05)
        check('BT disconnect logged', 'output 5: gone (disconnected)' in log(), '')
        time.sleep(1.0); f1 = d.frames(); el = time.time() - t0
        check('BT disconnect: audio thread never stalls (output 0 keeps time)', (f1 - f0) / el > 0.9 * 44100, f'{(f1 - f0) / el:.0f} frames/s')
        r = d.ask(0x01); check('BT disconnect: daemon answers', r is not None and d.p.poll() is None, r and r.hex())
        # paired but refuses (e.g. connected to a phone): retried, logged once more
        with open(flag, 'w') as f: f.write('fail')
        time.sleep(3.5)
        r = d.ask(0x0C); check('BT refuses: stays absent', r and r[5] == 0, r and list(r))
        check('BT refuses: one log line per outage, not one per retry', log().count('output 5: Bluetooth test not connected') == 2, log().count('not connected'))
        open(flag, 'w').close()
        ok, dt = wait_out(d, 5, 2, 4.5)
        check('BT reconnect: output 5 back within the 3 s retry', ok and dt < 4.0, f'{dt:.2f} s')
        (g5,), r0 = window(d, [o5], 0.6, 0.5)
        check('BT reconnect: route remembered, music plays again', max(g5) > 200 and r0 < 5, f'{g5} {r0:.0f}')
        d.send(bytes([0x3B, 4, 0])); (g5,), r0 = window(d, [o5], 0.4, 0.4)
        check('3B chip bus back to 0', r0 > 200 and max(g5) < 5, f'{g5} {r0:.0f}')
        d.send(bytes([0x12, 0])); time.sleep(0.2)
        check('BT daemon alive', d.p.poll() is None)
    finally:
        d.stop()
    os.environ.pop('COCOMIXER_TEST_OUTCAP', None)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); ap.add_argument('--keep')
    a = ap.parse_args()
    base = a.keep or tempfile.mkdtemp(prefix='avbout-')
    if a.keep: shutil.rmtree(base, ignore_errors=True)
    test_v1.make_base(base, False)
    root = os.path.join(base, 'sys'); os.makedirs(os.path.join(root, 'class/sound/card0'))
    os.makedirs(os.path.join(root, 'devices/platform/soc/bcm2835_audio'))
    os.symlink(os.path.join(root, 'devices/platform/soc/bcm2835_audio'), os.path.join(root, 'class/sound/card0/device'))
    plug(root, 1, '1-1.3')                                            # socket 1-1.3 -> output 2, stereo
    plug(root, 2, '1-1.4.2', 6, 'FL FR RL RR FC LFE')                 # 5.1 USB box behind a hub on 1-1.4 -> output 3
    plug(root, 3, '1-1.1')                                            # 1-1.1 is not a socket on a Pi 3: not mapped
    pre = os.path.join(base, 'out')
    os.environ.update(COCOMIXER_TEST_SYSFS=root, COCOMIXER_TEST_USBDEV='null', COCOMIXER_TEST_OUTCAP=pre)
    d = Daemon(a.bin, base, extra=('-H', '8:test', '-S', '2'))
    o2, o3, o8 = Cap(pre + '.2.raw', 2), Cap(pre + '.3.raw', 6), Cap(pre + '.8.raw', 8)
    log = lambda: open(os.path.join(base, 'daemon-1.log')).read()
    try:
        time.sleep(1.2)
        r = d.ask(0x01); check('VERSION 1.4, caps has CAP_OUTPUTS 0x8000', r and r[1] == 4 and r[2] & 0x80, r and r.hex())
        r = d.ask(0x0C); check('OUTPUTS query: 0=2ch, 2=2ch, 3=6ch, 8=8ch', r and list(r) == [2, 0, 2, 6, 0, 0, 0, 0, 8], r and list(r))
        L = log()
        check('log: socket map + HDMI slot order', 'usb audio: card 1 on port 1-1.3 -> output 2' in L and 'card 2 on port 1-1.4.2 -> output 3' in L
              and 'card 3 on port 1-1.1 (not mapped' in L and 'FL=0 FR=1 LFE=2 FC=3 RL=4 RR=5 RLC=6 RRC=7' in L, '')
        check('log: 5.1 chmap remapped (LFE=5 FC=4 RL=2 RR=3)', 'FL=0 FR=1 LFE=5 FC=4 RL=2 RR=3' in L, '')
        check('Bluetooth audio off by default: output 5 absent, no audio writer', r and r[5] == 0 and 'output 5:' not in L and 'Bluetooth test (output 5' not in L, '')
        caps = [o2, o3, o8]
        # 0E: sfx 2 (660 Hz, 1 s) full vol, centre, on output 2 only
        d.send(bytes([0x0E, 2, 0xFF, 0x80, 2])); (g2, g3, g8), r0 = window(d, caps)
        check('0E s vol pan out=2: output 2 plays, 0/3/8 silent', g2[0] > 1000 and g2[1] > 1000 and r0 < 5 and max(g3) < 5 and max(g8) < 5, f'{g2} {r0:.0f}')
        time.sleep(0.8)
        # 3C: sub only + rear-left (RL = surround left, 4) only, at the same time, on HDMI 7.1
        d.send(bytes([0x3C, 2, 0xFF, 2, 8, 0x3C, 2, 0xFF, 4, 8])); (g2, g3, g8), r0 = window(d, caps)
        others = [g8[c] for c in (0, 1, 3, 5, 6, 7)]
        check('3C sub-only + rear-left-only together: HDMI ch2 (LFE) + ch4 (RL), rest silent', g8[2] > 1000 and g8[4] > 1000 and max(others) < 5 and r0 < 5, [round(x) for x in g8])
        time.sleep(0.8)
        d.send(bytes([0x3C, 2, 0xFF, 6, 8])); (g2, g3, g8), r0 = window(d, caps)
        check('3C back-left (6) only: HDMI ch6', g8[6] > 1000 and max(g8[c] for c in range(8) if c != 6) < 5, [round(x) for x in g8])
        time.sleep(0.8)
        d.send(bytes([0x3C, 2, 0xFF, 2, 3])); (g2, g3, g8), r0 = window(d, caps)
        check('3C sub on the 5.1 USB box: ALSA channel 5', g3[5] > 1000 and max(g3[:5]) < 5, [round(x) for x in g3])
        time.sleep(0.8)
        # 0E pan hard left to ALL outputs
        f0 = d.frames(); d.send(bytes([0x0E, 2, 0xFF, 0x00, 0xFF])); (g2, g3, g8), r0 = window(d, caps); l0, rr0 = lr0(d, f0 + 6000, d.frames())
        check('0E pan 00 out FF: every output, left side only', l0 > 1000 and rr0 < 5 and g2[0] > 1000 and g2[1] < 5 and g8[0] > 1000 and g8[1] < 5 and g3[0] > 1000 and g3[1] < 5,
              f'o0 {l0:.0f}/{rr0:.0f} o2 {g2[0]:.0f}/{g2[1]:.0f} o8 {g8[0]:.0f}/{g8[1]:.0f}')
        time.sleep(0.8)
        # 3D room angle 0x40 (right, 90 deg) on HDMI 7.1: RR (5) carries it
        d.send(bytes([0x3D, 2, 0xFF, 0x40, 8])); (g2, g3, g8), r0 = window(d, caps)
        check('3D room 90 deg on 7.1 -> RR (ch5)', g8[5] > 1000 and max(g8[c] for c in range(8) if c != 5) < 5, [round(x) for x in g8])
        time.sleep(0.8)
        # 02 on voice 0 (output 0), then 0D pan right, 3A move to output 2, 3F room on output 8
        d.send(bytes([0x02, 0, 2, 0xFF, 1])); time.sleep(0.1); d.send(bytes([0x0D, 0, 0xFF])); time.sleep(0.15)
        f0 = d.frames(); time.sleep(0.3); l0, rr0 = lr0(d, f0, d.frames())
        check('0D pan FF on a playing voice: output 0 right only', rr0 > 1000 and l0 < 5, f'{l0:.0f}/{rr0:.0f}')
        d.send(bytes([0x3A, 0, 2])); (g2, g3, g8), r0 = window(d, caps, 0.3)
        check('3A voice -> output 2 (keeps its pan)', g2[1] > 1000 and g2[0] < 5 and r0 < 5, f'{g2} {r0:.0f}')
        d.send(bytes([0x3A, 0, 8, 0x3F, 0, 0x80])); (g2, g3, g8), r0 = window(d, caps, 0.3)
        check('3A -> 8 + 3F angle 80 (back): RLC+RRC', g8[6] > 700 and g8[7] > 700 and max(g8[:6]) < 5 and max(g2) < 5, [round(x) for x in g8])
        d.send(bytes([0x03, 0xFF])); time.sleep(0.3)
        # 0F output volume: output 2 left off
        d.send(bytes([0x0F, 2, 0x00, 0xFF, 0x0E, 2, 0xFF, 0x80, 2])); (g2, g3, g8), r0 = window(d, caps)
        check('0F out 2 L=0 R=FF: only right plays', g2[1] > 1000 and g2[0] < 5, g2)
        d.send(bytes([0x0F, 2, 0xFF, 0xFF])); time.sleep(0.8)
        # 3E speaker volume: mute HDMI LFE, then sub-only sound is silent
        d.send(bytes([0x3E, 8, 2, 0x00, 0x3C, 2, 0xFF, 2, 8])); (g2, g3, g8), r0 = window(d, caps)
        check('3E out 8 spk LFE vol 0: sub-only sfx silent', max(g8) < 5, [round(x) for x in g8])
        d.send(bytes([0x3E, 8, 2, 0xFF])); time.sleep(0.8)
        # 3B route chip bus (4) to output 2, play chip tune 1 (VGM)
        d.send(bytes([0x3B, 4, 2, 0x10, 1, 1])); (g2, g3, g8), r0 = window(d, caps, 0.6, 0.5)
        check('3B chip bus -> output 2: chip plays there, output 0 silent', max(g2) > 200 and r0 < 5, f'{g2} {r0:.0f}')
        d.send(bytes([0x3B, 4, 0])); (g2, g3, g8), r0 = window(d, caps, 0.4, 0.3)
        check('3B chip bus back to 0', r0 > 200 and max(g2) < 5, f'{g2} {r0:.0f}')
        # 1.4 multi-route: 24 bus maskH maskL, 3B bus FF, ROUTES query (frame 10), CAPS2 bit 0040
        r = d.ask(0x0D); check('CAPS2 has 0040 (multi-route)', r and len(r) == 2 and r[1] & 0x40, r and r.hex())
        r = d.ask(0x10); check('ROUTES query: 10 bytes, every bus on output 0 (0001)', r == bytes([0, 1] * 5), r and r.hex())
        d.send(bytes([0x24, 4, 0x00, 0x0D])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        check('24 4 000D: chip on output 0 AND 2 AND 3 (not HDMI)', r0 > 200 and max(g2) > 200 and max(g3) > 200 and max(g8) < 5,
              f'{[round(x) for x in g2]} {[round(x) for x in g3[:2]]} {max(g8):.0f} {r0:.0f}')
        r = d.ask(0x10); check('ROUTES query: bus 4 = 000D', r and r[6:8] == b'\x00\x0d' and r[:6] == bytes([0, 1] * 3), r and r.hex())
        d.send(bytes([0x24, 4, 0x01, 0x04])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        check('24 4 0104: chip on output 2 AND HDMI, output 0 silent', r0 < 5 and max(g2) > 200 and max(g3) < 5 and max(g8) > 200, f'{max(g2):.0f} {max(g8):.0f} {r0:.0f}')
        d.send(bytes([0x3B, 4, 0xFF])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        check('3B 4 FF: chip on every wired output (0, 2, 3, HDMI)', r0 > 200 and max(g2) > 200 and max(g3) > 200 and max(g8) > 200, f'{r0:.0f}')
        r = d.ask(0x10); check('ROUTES query: bus 4 = 8000 (all wired)', r and r[6:8] == b'\x80\x00', r and r.hex())
        d.send(bytes([0x24, 4, 0x00, 0x00])); r = d.ask(0x10); check('24 with mask 0000 ignored', r and r[6:8] == b'\x80\x00', r and r.hex())
        d.send(bytes([0x3B, 4, 0])); (g2, g3, g8), r0 = window(d, caps, 0.4, 0.3)
        r = d.ask(0x10); check('3B 4 0 after a multi-route: output 0 only again (backward compatible)', r0 > 200 and max(g2) < 5 and max(g8) < 5 and r == bytes([0, 1] * 5), r and r.hex())
        # 1.4 bus placement: 25 bus mode pos, PLACES query (frame 11), CAPS2 bit 0080
        r = d.ask(0x0D); check('CAPS2 has 0080 (bus placement)', r and len(r) == 2 and r[1] & 0x80, r and r.hex())
        r = d.ask(0x11); check('PLACES query: 10 bytes, every bus front (00 00)', r == bytes(10), r and r.hex())
        d.send(bytes([0x3B, 4, 8, 0x25, 4, 1, 0x80])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        check('25 04 01 80: chip music on HDMI from behind (BL/BR), front pair silent', max(g8[6], g8[7]) > 200 and max(g8[:6]) < 5 and r0 < 5, [round(x) for x in g8])
        r = d.ask(0x11); check('PLACES query: bus 4 = 01 80', r and r[6:8] == b'\x01\x80' and r[:6] == bytes(6), r and r.hex())
        d.send(bytes([0x25, 4, 2, 2])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        check('25 04 02 02: chip music on the HDMI sub only', g8[2] > 200 and max(g8[c] for c in range(8) if c != 2) < 5, [round(x) for x in g8])
        d.send(bytes([0x25, 4, 3, 0xFB])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        check('25 04 03 FB: chip music on all HDMI speakers but the sub', g8[3] > 200 and g8[2] < 5 and sum(1 for c in (0, 1, 4, 5, 6, 7) if g8[c] > 200) >= 3, [round(x) for x in g8])
        d.send(bytes([0x25, 4, 3, 0xA0])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        check('25 04 03 A0 (SR+BR, one side): both speakers play, nothing else', g8[5] > 200 and g8[7] > 200 and max(g8[c] for c in (0, 1, 2, 3, 4, 6)) < 5, [round(x) for x in g8])
        d.send(bytes([0x24, 4, 0x01, 0x08, 0x25, 4, 1, 0x80])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        check('24 04 0108 + 25 04 01 80: behind on the 5.1 USB box too (ALSA RL/RR = ch 2/3)', max(g3[2], g3[3]) > 200 and max(g3[0], g3[1], g3[4], g3[5]) < 5
              and max(g8[6], g8[7]) > 200, f'{[round(x) for x in g3]} {[round(x) for x in g8]}')
        d.send(bytes([0x25, 0, 0, 0])); (g2, g3, g8), r0 = window(d, caps, 0.5, 0.4)
        r = d.ask(0x11); check('25 00 00 00: reset, front pair again, PLACES all 00', max(g8[0], g8[1]) > 200 and max(g8[2:]) < 5 and r == bytes(10), f'{[round(x) for x in g8]} {r and r.hex()}')
        d.send(bytes([0x3B, 4, 0])); time.sleep(0.2)
        d.send(bytes([0x12, 0])); time.sleep(0.3)
        # hot-plug: unplug output 2
        unplug(root, 1); t0 = time.time(); gone = False
        while time.time() - t0 < 2.0:
            r = d.ask(0x0C)
            if r and r[2] == 0: gone = True; break
            time.sleep(0.05)
        dt = time.time() - t0
        check('unplug: output 2 absent within ~1 s', gone and dt < 1.2, f'{dt:.2f} s')
        for _ in range(20):                     # the log line comes after the writer thread has been joined
            if 'output 2: gone (unplugged)' in log(): break
            time.sleep(0.05)
        check('unplug logged', 'output 2: gone (unplugged)' in log(), '')
        d.send(bytes([0x0E, 2, 0xFF, 0x80, 2])); time.sleep(0.3); r = d.ask(0x02)
        f0 = d.frames(); time.sleep(0.3)
        check('sfx to a missing output: dropped silently (output 0 silent, daemon fine)', r is not None and test_v1.rms(d.cap, f0, d.frames()) < 5, r and r.hex())
        time.sleep(0.8)
        plug(root, 1, '1-1.3'); t0 = time.time(); back = False
        while time.time() - t0 < 2.0:
            r = d.ask(0x0C)
            if r and r[2] == 2: back = True; break
            time.sleep(0.05)
        dt = time.time() - t0
        check('replug: output 2 back within ~1 s', back and dt < 1.2, f'{dt:.2f} s')
        d.send(bytes([0x0E, 2, 0xFF, 0x80, 2])); (g2, g3, g8), r0 = window(d, caps, 0.4, 0.25)
        check('replug: plays again', g2[0] > 1000, g2)
        time.sleep(0.8)
        # failed open (busy device): stays absent, retried, logged once
        plug(root, 4, '1-1.5'); open(os.path.join(root, 'class/sound/card4/avb_test_fail'), 'w').close(); time.sleep(1.2)
        r = d.ask(0x0C); check('device that will not open: output 4 stays absent', r and r[4] == 0, r and list(r))
        # legacy 1.2 bytes still behave: 01 / 80+ on output 0
        f0 = d.frames(); d.send(b'\x82'); time.sleep(0.4); g = test_v1.rms(d.cap, f0, d.frames())
        (g2, g3, g8), _ = window(d, caps, 0.2, 0)
        check('1-byte sfx 82 still plays on output 0 only', g > 1000 and max(g2) < 5, f'{g:.0f}')
        check('failed open logged once', log().count('output 4: card 4 will not open') == 1, '')
        st = [l for l in log().splitlines() if 'outs_under=' in l]
        import re
        m = re.search(r'outs_under=(\d+) outs_fix=(\d+)', st[-1]) if st else None
        check('rings steady: no underrun loop over the run (0 / 0 on an idle machine)', m and int(m.group(1)) <= 50, m and m.group(0))
        check('daemon alive', d.p.poll() is None)
    finally:
        d.stop()
    bt_tests(a, base)
    # clock drift: fake USB devices 500 ppm fast / slow vs output 0 (real ones: ~100 ppm; the fix rate
    # limit is 50 frames/s = 1100 ppm). Both daemons run at once; a fix starts once the ring is 1 period off.
    import re
    runs = []
    for ppm in ('500', '-500'):
        b2 = os.path.join(base, 'drift' + ppm); test_v1.make_base(b2, False); r2 = os.path.join(b2, 'sys')
        os.makedirs(os.path.join(r2, 'class/sound')); plug(r2, 1, '1-1.3')
        os.environ.update(COCOMIXER_TEST_SKEW_PPM=ppm, COCOMIXER_TEST_SYSFS=r2); os.environ.pop('COCOMIXER_TEST_OUTCAP', None)
        runs.append((ppm, b2, Daemon(a.bin, b2, extra=('-S', '1', '-H', 'off'))))
    try:
        time.sleep(1.0)
        for ppm, b2, d in runs: d.send(bytes([0x3B, 4, 1, 0x10, 1, 1]))
        time.sleep(44)
        for ppm, b2, d in runs:
            st = [l for l in open(os.path.join(b2, 'daemon-1.log')).read().splitlines() if 'outs_under=' in l]
            m = re.search(r'outs_under=(\d+) outs_fix=(\d+)', st[-1]) if st else None
            ok = m and int(m.group(1)) <= 2 and int(m.group(2)) > 30
            check(f'drift {ppm} ppm: corrected a frame at a time, no underruns', ok, m and m.group(0))
    finally:
        for ppm, b2, d in runs: d.stop()
    del os.environ['COCOMIXER_TEST_SKEW_PPM']
    print('ALL PASS' if test_v1.ok_all else 'SOME FAILED')
    if not a.keep: shutil.rmtree(base, ignore_errors=True)
    sys.exit(0 if test_v1.ok_all else 1)

if __name__ == '__main__': main()
