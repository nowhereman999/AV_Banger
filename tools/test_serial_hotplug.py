#!/usr/bin/env python3
"""test_serial_hotplug.py - 1.4 serial port auto-selection and hotplug (docs/SERIAL.md), on ptys.

Fake "USB serial adapters" are ptys linked from a temp /dev/serial/by-id (AVB_TEST_SERIAL_BYID) or a
temp /dev with ttyUSB*/ttyACM* names (AVB_TEST_SERIAL_DEVDIR); the "GPIO UART" fallback is another
pty (AVB_TEST_SERIAL_FALLBACK). Unplugging = removing the link and closing the pty master (the daemon
then reads a hang-up, as with a pulled USB adapter). Private avbangerd, ALSA "null", own socket:
nothing is played. Checks: -d auto order, switch to a new adapter within ~2 s, fall back on unplug,
switch back, stay on a working adapter, next adapter, ttyUSB* without by-id, a fresh 38400 link after
every switch (also from 115200), AVB_SERIAL by by-id name / by-path name, explicit -d is never
switched, CPU while idle. GPL-2.0-or-later."""
import argparse, os, select, socket, subprocess, sys, tempfile, termios, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}", flush=True)
    if not ok: FAILS.append(name)
def frame(cmd, *d):
    b = bytes([len(d), cmd, *d]); return b'\x7E' + b + bytes([(-sum(b)) & 0xFF])
REQ = (0x2C, 1, 0xC2, 0, 2, 0x17)

class Port:
    """a pty standing in for a serial device; link = symlink path(s) pointing at its slave"""
    def __init__(self, *links):
        self.m, s = os.openpty(); self.slave = os.ttyname(s); os.close(s)
        self.sfd = os.open(self.slave, os.O_RDWR | os.O_NOCTTY)     # keeps the slave readable for termios
        self.links = list(links)
        for l in self.links: os.symlink(self.slave, l)
    def wp(self, b): os.write(self.m, b.replace(b'\xff', b'\xff\xff'))
    def w(self, b): os.write(self.m, b)
    def read(self, secs=0.6):
        out = b''; t0 = time.time()
        while time.time() - t0 < secs:
            r, _, _ = select.select([self.m], [], [], 0.05)
            if r:
                try: out += os.read(self.m, 256)
                except OSError: break
            elif out: break
        return out
    def drain(self): self.read(0.1)
    def speed(self): return termios.tcgetattr(self.sfd)[4]
    def ask_version(self):
        self.drain(); self.wp(frame(0x01)); r = self.read(1.0)
        return len(r) == 8 and r[:3] == b'\x7e\x04\x01' and r[4] == 4
    def unplug(self):
        for l in self.links:
            try: os.unlink(l)
            except FileNotFoundError: pass
        os.close(self.m); os.close(self.sfd)

class Daemon:
    def __init__(self, bin_, tmp, args, env_extra):
        self.base = tmp; self.sock = os.path.join(tmp, 'avb.sock'); self.logf = os.path.join(tmp, 'daemon.log')
        for d in ('sfx', 'music'): os.makedirs(os.path.join(tmp, d), exist_ok=True)
        env = dict(os.environ, COCOMIXER_TEST_MARKED='1', COCOMIXER_TEST_PACE='1'); env.pop('AVB_SERIAL', None)
        env.update(env_extra)
        self.p = subprocess.Popen([bin_, *args, '-s', self.sock, '-D', 'null', '-M', 'off', '-B', tmp, '-R', '0', '-g', '-1', '-W', '100'],
                                  env=env, stdout=open(self.logf, 'w'), stderr=subprocess.STDOUT)
        for _ in range(100):
            if os.path.exists(self.sock): break
            time.sleep(0.05)
        time.sleep(0.3)
    def log(self): return open(self.logf).read()
    def wait_log(self, s, secs=3.0, n=1):
        t0 = time.time()
        while time.time() - t0 < secs:
            if self.log().count(s) >= n: return time.time() - t0
            time.sleep(0.02)
        return None
    def cpu(self):
        with open(f'/proc/{self.p.pid}/stat') as f: x = f.read().rsplit(')', 1)[1].split()
        return (int(x[11]) + int(x[12])) / os.sysconf('SC_CLK_TCK')
    def stop(self):
        self.p.terminate()
        try: self.p.wait(5)
        except subprocess.TimeoutExpired: self.p.kill(); self.p.wait()

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    tmp = tempfile.mkdtemp(prefix='avbserial-')
    byid, bypath, dev = (os.path.join(tmp, x) for x in ('by-id', 'by-path', 'dev'))
    for d in (byid, bypath, dev): os.makedirs(d)
    env = dict(AVB_TEST_SERIAL_BYID=byid, AVB_TEST_SERIAL_BYPATH=bypath, AVB_TEST_SERIAL_DEVDIR=dev,
               AVB_TEST_SERIAL_FALLBACK=os.path.join(tmp, 'serial0'), AVB_LINK115200='1')
    gpio = Port(os.path.join(tmp, 'serial0'))
    NAME_B = 'usb-Prolific_Technology_Inc._USB-Serial_Controller_D-if00-port0'
    NAME_A = 'usb-FTDI_FT232R_USB_UART_A1B2C3-if00-port0'
    d = Daemon(a.bin, os.path.join(tmp, 'run1'), ['-d', 'auto'], env)
    ports = []
    try:
        check('auto with no adapter: GPIO fallback', d.wait_log('serial: using ' + gpio.links[0]) is not None
              and 'no USB serial adapter' in d.log(), '')
        check('fallback: VERSION over it', gpio.ask_version())
        # plug an adapter in: switch within ~2 s
        b = Port(os.path.join(byid, NAME_B)); ports.append(b)
        t = d.wait_log('serial: using ' + b.links[0], 3.0)
        check('adapter plugged in: switch within 2 s', t is not None and t < 2.2, f'{t}')
        check('log says USB serial adapter + reason', 'USB serial adapter, auto; adapter plugged in' in d.log())
        check('adapter: VERSION over it', b.ask_version())
        check('adapter at 38400', b.speed() == termios.B38400)
        check('old port no longer answers', (gpio.wp(frame(0x01)), gpio.read(0.4))[1] == b'')
        # 115200 on the adapter, then unplug it while at 115200
        b.drain(); b.wp(frame(*REQ, 0x53)); rep = b.read(0.4)
        check('adapter: 115200 request acknowledged', rep == frame(0x2C, 0, 1, 0xC2, 0, 0x53), rep.hex())
        t0 = time.time()
        while time.time() - t0 < 1 and b.speed() != termios.B115200: time.sleep(0.01)
        b.w(bytes([0x7E, 2, 0x2D, 0x53, 0xAC, 0xD2])); rep = b.read(0.4)
        check('adapter: 115200 confirmed', rep == frame(0x2D, 0, 1, 0xC2, 0) and d.wait_log('115200 confirmed') is not None, rep.hex())
        b.unplug(); ports.remove(b)
        t = d.wait_log('serial: using ' + gpio.links[0], 3.0, n=2)
        check('unplugged: back on the fallback within 2 s', t is not None and t < 2.2 and 'serial: lost ' + b.links[0] in d.log(), f'{t}')
        check('fallback after the switch: 38400 and AUTO', gpio.speed() == termios.B38400 and d.wait_log('link: AUTO (forced)') is not None)
        check('fallback: VERSION over it again', gpio.ask_version())
        gpio.drain(); gpio.wp(frame(*REQ, 0x54)); rep = gpio.read(0.4)
        check('fallback: 115200 negotiation works again (state reset)', rep == frame(0x2C, 0, 1, 0xC2, 0, 0x54), rep.hex())
        time.sleep(0.8)                                       # no confirm: back to 38400
        # the same adapter comes back (new tty): switch back
        b2 = Port(os.path.join(byid, NAME_B)); ports.append(b2)
        t = d.wait_log('serial: using ' + b2.links[0], 3.0, n=2)
        check('adapter back: switch back within 2 s', t is not None and t < 2.2, f'{t}')
        check('adapter back: VERSION', b2.ask_version())
        # a second adapter appears (sorts first): stay on the working one
        a1 = Port(os.path.join(byid, NAME_A)); ports.append(a1)
        time.sleep(2.5)
        check('second adapter plugged in: stays on the working adapter', ('serial: using ' + a1.links[0]) not in d.log() and b2.ask_version())
        # unplug the active one: next adapter, not the fallback
        b2.unplug(); ports.remove(b2)
        t = d.wait_log('serial: using ' + a1.links[0], 3.0)
        check('active adapter unplugged: next adapter within 2 s', t is not None and t < 2.2 and 'next adapter' in d.log(), f'{t}')
        check('next adapter: VERSION', a1.ask_version())
        a1.unplug(); ports.remove(a1)
        check('last adapter unplugged: fallback', d.wait_log('serial: using ' + gpio.links[0], 3.0, n=3) is not None)
        # no by-id entry (by-id missing): /dev/ttyUSB0 / ttyACM0
        acm = Port(os.path.join(dev, 'ttyACM0')); ports.append(acm)
        t = d.wait_log('serial: using ' + acm.links[0], 3.0)
        check('ttyACM0 without by-id: picked up', t is not None, f'{t}')
        check('ttyACM0: VERSION', acm.ask_version())
        acm.unplug(); ports.remove(acm)
        check('ttyACM0 unplugged: fallback', d.wait_log('serial: using ' + gpio.links[0], 3.0, n=4) is not None)
        check('daemon still running, no crash', d.p.poll() is None)
        check('no "uart read" error spam', d.log().count('uart read') == 0, str(d.log().count('uart read')))
    finally:
        d.stop()
        for p in ports: p.unplug()
    print('\n'.join(l for l in open(d.logf).read().splitlines() if 'serial:' in l))

    # AVB_SERIAL by name: by-id name and by-path name; never switched by other adapters
    x = Port(os.path.join(byid, NAME_A)); y = Port(os.path.join(bypath, 'platform-3f980000.usb-usb-0:1.3:1.0-port0'))
    d = Daemon(a.bin, os.path.join(tmp, 'run2'), ['-d', 'auto'], dict(env, AVB_SERIAL='platform-3f980000.usb-usb-0:1.3:1.0-port0'))
    try:
        check('AVB_SERIAL=<by-path name>: that port', d.wait_log('serial: using ' + y.links[0]) is not None and 'AVB_SERIAL=' in d.log())
        check('AVB_SERIAL: VERSION over it', y.ask_version())
        y.unplug()
        check('AVB_SERIAL port unplugged: lost, no fallback', d.wait_log('serial: lost', 3.0) is not None
              and ('serial: using ' + x.links[0]) not in d.log() and ('serial: using ' + gpio.links[0]) not in d.log())
        y2 = Port(os.path.join(bypath, 'platform-3f980000.usb-usb-0:1.3:1.0-port0'))
        check('AVB_SERIAL port back: reopened', d.wait_log('it is back', 3.0) is not None and y2.ask_version())
        y2.unplug()
    finally:
        d.stop(); x.unplug()
    x = Port(os.path.join(byid, NAME_B))
    d = Daemon(a.bin, os.path.join(tmp, 'run3'), ['-d', 'auto'], dict(env, AVB_SERIAL=NAME_B))
    try:
        check('AVB_SERIAL=<by-id name>: that port', d.wait_log('serial: using ' + x.links[0]) is not None and x.ask_version())
    finally:
        d.stop(); x.unplug()
    # explicit -d PATH (as -d /dev/serial0 in 1.3): never switched to an adapter
    d = Daemon(a.bin, os.path.join(tmp, 'run4'), ['-d', gpio.links[0]], env)
    x = Port(os.path.join(byid, NAME_B))
    try:
        time.sleep(2.5)
        check('explicit -d: not switched when an adapter appears', ('serial: using ' + x.links[0]) not in d.log() and gpio.ask_version())
        check('explicit -d: log says explicit device', 'explicit device' in d.log())
        x.unplug()
        x = Port(os.path.join(byid, NAME_B + '-again'))
    finally:
        d.stop(); x.unplug()
    # default without -d is auto
    x = Port(os.path.join(byid, NAME_B))
    d = Daemon(a.bin, os.path.join(tmp, 'run5'), [], env)
    try:
        check('no -d = auto: picks the adapter', d.wait_log('serial: using ' + x.links[0]) is not None and x.ask_version())
    finally:
        d.stop(); x.unplug()
    # idle CPU while on the fallback: the auto daemon looks for adapters every second, the explicit one
    # never does. Both run at the same time (same load on the machine), settle 3 s, then 10 s measured.
    gpio2 = Port(os.path.join(tmp, 'gpio2'))
    da = Daemon(a.bin, os.path.join(tmp, 'run6'), ['-d', 'auto'], env)
    de = Daemon(a.bin, os.path.join(tmp, 'run7'), ['-d', gpio2.links[0]], env)
    try:
        check('cpu test: auto daemon on the fallback', da.wait_log('serial: using ' + gpio.links[0]) is not None)
        time.sleep(3.0)
        a0, e0 = da.cpu(), de.cpu(); time.sleep(10.0)
        cpu_auto, cpu_fixed = (da.cpu() - a0) / 10.0, (de.cpu() - e0) / 10.0
        check('auto on the fallback (scanning every 1 s) costs < 1% of a core more than explicit -d',
              cpu_auto - cpu_fixed < 0.01, f'auto {cpu_auto * 100:.2f}% vs explicit {cpu_fixed * 100:.2f}% (whole daemon, ALSA null)')
    finally:
        da.stop(); de.stop(); gpio2.unplug()
    gpio.unplug()
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()
