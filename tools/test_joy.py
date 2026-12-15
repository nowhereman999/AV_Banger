#!/usr/bin/env python3
"""test_joy.py - 1.4 USB gamepads (JOY, frame 1A, CAPS2 8000) through the real avbangerd (silent).
GPL-2.0-or-later. No /dev/uinput needed: AVB_JOY_DIR points the daemon at a folder of FIFOs and tools/joyshim.c
(LD_PRELOAD) answers the evdev ioctls for them, so the daemon's own discovery and event code (src/joy_linux.c)
runs; the test writes struct input_event records into the FIFO like the kernel would.

  python3 tools/test_joy.py [--bin ./avbangerd]
"""
import argparse, os, struct, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, frame, check, FAILS
EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
def ev(t, c, v): return struct.pack('llHHi', 0, 0, t, c, v)
def ask(r, cmd, *d):
    r.c.sendall(frame(cmd, *d)); t0 = time.time(); x = b''
    while time.time() - t0 < 1.0:
        try: x += r.c.recv(512)
        except Exception: pass
        if len(x) >= 2 and len(x) >= x[1] + 4: break
    return x
def joy(r, n, part=0):
    x = ask(r, 0x1A, n, part)
    return list(struct.unpack('>hhhh', x[3:11])) if len(x) == 12 and x[2] == 0x1A else None
def remote(r):
    x = ask(r, 0x2F)
    return list(struct.unpack('>hhhh', x[3:11])) if len(x) == 12 and x[2] == 0x2F else None

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    td = tempfile.mkdtemp(prefix='avbjoy-'); shim = os.path.join(td, 'joyshim.so')
    subprocess.run(['gcc', '-shared', '-fPIC', '-O1', '-o', shim, os.path.join(HERE, 'joyshim.c'), '-ldl'], check=True)
    jd = os.path.join(td, 'input'); os.makedirs(jd)
    os.mkfifo(os.path.join(jd, 'event9'))                      # a "keyboard": not a pad
    os.mkfifo(os.path.join(jd, 'event3'))
    k9 = os.open(os.path.join(jd, 'event9'), os.O_RDWR)
    p0 = os.open(os.path.join(jd, 'event3'), os.O_RDWR)        # pad 0 (RDWR: the FIFO stays open while the test writes)
    r = Run(a.bin, ['-W', '100', '-I', '3'], {'AVB_JOY_DIR': jd, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'})
    try:
        check('log: watching the folder', r.wait_log('joy: watching'))
        check('pad 0 found (the keyboard is not a pad)', r.wait_log('joy: pad 0 = ') and 'event9' not in r.log().split('joy: pad 0 = ')[1].split('\n')[0], r.log()[-300:])
        x = ask(r, 0x0D); c2 = x[3] << 8 | x[4] if len(x) >= 6 else -1
        check('CAPS2 has 8000 (JOY)', c2 >= 0 and c2 & 0x8000, f'0x{c2:04X}')
        check('pad 0 at rest: 0 0 0 0 (sticks centred -32768..32767 -> about 0)', joy(r, 0) == [0, 0, 0, 0], str(joy(r, 0)))
        check('no pad 1: 8000 0 0 0', joy(r, 1) == [-32768, 0, 0, 0], str(joy(r, 1)))
        check('pads count (part 2) = 1', joy(r, 0, 2) == [1, 0, 0, 0], str(joy(r, 0, 2)))
        os.write(p0, ev(EV_ABS, 0, -32768) + ev(EV_ABS, 1, 32767) + ev(EV_KEY, 0x130, 1) + ev(EV_KEY, 0x13B, 1)
                 + ev(EV_ABS, 0x10, 1) + ev(EV_ABS, 0x11, -1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('stick left/down, A + START, hat up-right: -127 127 0x801 9', joy(r, 0) == [-127, 127, 0x801, 1 | 8], str(joy(r, 0)))
        os.write(p0, ev(EV_ABS, 3, 16384) + ev(EV_ABS, 4, -16384) + ev(EV_ABS, 2, 1023) + ev(EV_ABS, 5, 512)
                 + ev(EV_KEY, 0x130, 0) + ev(EV_ABS, 0x10, 0) + ev(EV_ABS, 0x11, 0) + ev(EV_KEY, 0x222, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('right stick + triggers (part 1): 64 -63 255 128', joy(r, 0, 1) == [64, -63, 255, 128], str(joy(r, 0, 1)))
        check('A released, dpad-left button: buttons 0x800, dpad 4', joy(r, 0)[2:] == [0x800, 4], str(joy(r, 0)))
        # REV-13 part 3: steps for a slow loop (stick with a dead zone, d-pad = a full step) and presses latched until read
        check('part 3 default speed 8: d-pad left + stick down: -8 8, presses A+START 0x801, held 0x800', joy(r, 0, 3) == [-8, 8, 0x801, 0x800], str(joy(r, 0, 3)))
        check('part 3 again: the presses are gone', joy(r, 0, 3) == [-8, 8, 0, 0x800], str(joy(r, 0, 3)))
        x = ask(r, 0x1A, 0, 3, 20); w = list(struct.unpack('>hhhh', x[3:11])) if len(x) == 12 else None
        check('part 3 speed 20: -20 20 0 0x800', w == [-20, 20, 0, 0x800], str(w))
        x = ask(r, 0x1A, 1, 3, 20)
        check('part 3, no pad 1: 8000 0 0 0', len(x) == 12 and list(struct.unpack('>hhhh', x[3:11])) == [-32768, 0, 0, 0], x.hex())
        os.write(p0, ev(EV_KEY, 0x131, 1) + ev(EV_SYN, 0, 0) + ev(EV_KEY, 0x131, 0) + ev(EV_KEY, 0x132, 1) + ev(EV_KEY, 0x132, 2)
                 + ev(EV_KEY, 0x222, 0) + ev(EV_ABS, 0, 3000) + ev(EV_ABS, 1, 0) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = joy(r, 0, 3)
        check('part 3: B pressed and released between reads is not lost (0x002 + X 0x004, auto-repeat once): dead zone x (12) and y (0) = 0 0',
              w == [0, 0, 0x006, 0x804], str(w))
        os.write(p0, ev(EV_ABS, 0, 6000) + ev(EV_ABS, 1, -32768) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = joy(r, 0, 3)
        check('part 3: a little beyond the dead zone is a step of 1, full up is -8: 1 -8', w[:2] == [1, -8], str(w))
        os.write(p0, ev(EV_ABS, 0, 0) + ev(EV_ABS, 1, 0) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        os.write(p0, ev(EV_KEY, 0x132, 0) + ev(EV_ABS, 0, -32768) + ev(EV_ABS, 1, 32767) + ev(EV_KEY, 0x222, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)   # back to the old state
        joy(r, 0, 3)
        check('wrong length (3 bytes, part 0): no answer', ask(r, 0x1A, 0, 0, 0) == b'')
        check('3 bytes with part 3 but speed 0 still answers (default speed)', len(ask(r, 0x1A, 0, 3, 0)) == 12)
        # BASIC: JOY answers after the line, FF + frame 1A, like WHERE (AVBRX reads it)
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        r.w(b'JOY 0\r'); rep = r.read(1.0)
        check('BASIC JOY 0: FF + frame 1A -127 127 0x800 4', rep == b'\xff' + frame(0x1A, *struct.pack('>hhhh', -127, 127, 0x800, 4)), rep.hex())
        r.w(b'JOY 0,3,12\r'); rep = r.read(1.0)
        check('BASIC JOY 0,3,12: FF + frame 1A -12 12 0 0x800', rep == b'\xff' + frame(0x1A, *struct.pack('>hhhh', -12, 12, 0, 0x800)), rep.hex())
        r.w(b'JOY 0,3\r'); rep = r.read(1.0)
        check('BASIC JOY 0,3: default speed 8', rep == b'\xff' + frame(0x1A, *struct.pack('>hhhh', -8, 8, 0, 0x800)), rep.hex())
        for bad in (b'JOY 0,1,5\r', b'JOY 0,3,0\r', b'JOY 0,3,128\r', b'JOY 0,4\r', b'JOY 0,3,5,6\r'):
            r.w(bad); rep = r.read(0.5)
            check(f'BASIC {bad[:-1].decode()}: no answer', rep == b'', rep.hex())
        r.w(b'JY 2\r'); rep = r.read(1.0)
        check('BASIC JY 2 (no pad): FF + frame 1A 8000 0 0 0', rep == b'\xff' + frame(0x1A, 0x80, 0, 0, 0, 0, 0, 0, 0), rep.hex())
        # unplug: the FIFO's last writer closes -> EOF -> pad gone; plug a new one in: found within a second
        os.close(p0); check('unplug: pad 0 gone', r.wait_log('joy: pad 0 (') and 'gone' in r.log())
        os.unlink(os.path.join(jd, 'event3')); os.mkfifo(os.path.join(jd, 'event4')); p0 = os.open(os.path.join(jd, 'event4'), os.O_RDWR)
        t0 = time.time()
        while time.time() - t0 < 3 and 'event4' not in r.log(): time.sleep(0.1)
        check('plug in again: pad 0 = event4 within ~1 s', 'event4' in r.log(), f'{time.time() - t0:.1f} s')
    finally:
        r.stop()
        for fd in (k9, p0):
            try: os.close(fd)
            except OSError: pass
    # BLE remote-style (event7): arrow keys + Enter, BUS_BLUETOOTH, no analog stick. USB arrows (if we added one) are not a pad.
    jd3 = os.path.join(td, 'input3'); os.makedirs(jd3)
    os.mkfifo(os.path.join(jd3, 'event3'))   # USB stick pad 0 (lowest event number)
    os.mkfifo(os.path.join(jd3, 'event7'))   # BLE remote -> pad 1
    p_usb = os.open(os.path.join(jd3, 'event3'), os.O_RDWR)
    p_rem = os.open(os.path.join(jd3, 'event7'), os.O_RDWR)
    r = Run(a.bin, ['-W', '100', '-I', '3'], {'AVB_JOY_DIR': jd3, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'})
    try:
        check('USB pad is pad 0, remote is pad 1', r.wait_log('joy: pad 0 = ') and r.wait_log('joy: pad 1 = ')
              and 'event3' in r.log().split('joy: pad 0 = ')[1].split('\n')[0]
              and 'event7' in r.log().split('joy: pad 1 = ')[1].split('\n')[0]
              and 'remote' in r.log().split('joy: pad 1 = ')[1].split('\n')[0], r.log()[-400:])
        check('pads count = 2', joy(r, 0, 2) == [2, 0, 0, 0], str(joy(r, 0, 2)))
        check('remote at rest: 0 0 0 0', joy(r, 1) == [0, 0, 0, 0], str(joy(r, 1)))
        KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER = 103, 108, 105, 106, 28
        os.write(p_rem, ev(EV_KEY, KEY_RIGHT, 1) + ev(EV_KEY, KEY_DOWN, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('remote d-pad down+right: stick 127 127, dpad 10', joy(r, 1) == [127, 127, 0, 2 | 8], str(joy(r, 1)))
        os.write(p_rem, ev(EV_KEY, KEY_ENTER, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('remote Select/Enter is fire (button A, bit 0)', joy(r, 1)[2] == 1, str(joy(r, 1)))
        w = joy(r, 1, 3)
        check('remote JOY 1,3: full-step 8 8, press A latched', w == [8, 8, 1, 1], str(w))
        os.write(p_rem, ev(EV_KEY, KEY_ENTER, 0) + ev(EV_KEY, KEY_RIGHT, 0) + ev(EV_KEY, KEY_DOWN, 0)
                 + ev(EV_KEY, KEY_UP, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('remote up: stick 0 -127, dpad 1', joy(r, 1) == [0, -127, 0, 1], str(joy(r, 1)))
        w = joy(r, 1, 3)
        check('remote JOY 1,3 speed 8 up: 0 -8, held 0 (A released)', w[:2] == [0, -8] and w[3] == 0, str(w))
        check('USB pad 0 is still a stick pad at rest', joy(r, 0) == [0, 0, 0, 0], str(joy(r, 0)))
        # REMOTE / frame 2F: the same event7 presses were also queued (RIGHT, DOWN, ENTER, UP)
        x = ask(r, 0x1E); c3 = x[3] << 8 | x[4] if len(x) >= 6 else -1
        check('CAPS3 has 0040 (REMOTE), 0080 (PRINTER) and the earlier bits', c3 >= 0 and (c3 & 0x00FF) == 0x00FF, f'0x{c3:04X}')
        KEY_BACK, KEY_HOMEPAGE, KEY_VOLUMEUP, KEY_SEARCH = 158, 172, 115, 217
        w = remote(r); check('REMOTE first press is RIGHT (106), 3 waiting, 1 remote connected', w == [106, 3, 0, 1], str(w))
        w = remote(r); check('then DOWN (108), 2 waiting', w == [108, 2, 0, 1], str(w))
        w = remote(r); check('then ENTER/SELECT (28), 1 waiting', w == [28, 1, 0, 1], str(w))
        w = remote(r); check('then UP (103), 0 waiting', w == [103, 0, 0, 1], str(w))
        w = remote(r); check('REMOTE empty: 0 0 0 1 (still connected)', w == [0, 0, 0, 1], str(w))
        os.write(p_rem, ev(EV_KEY, KEY_BACK, 1) + ev(EV_KEY, KEY_HOMEPAGE, 1)
                 + ev(EV_KEY, KEY_VOLUMEUP, 1) + ev(EV_KEY, KEY_VOLUMEUP, 0)
                 + ev(EV_KEY, KEY_VOLUMEUP, 2)  # auto-repeat must not enqueue
                 + ev(EV_KEY, KEY_SEARCH, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = remote(r); check('BACK queued (release + typematic ignored)', w == [158, 3, 0, 1], str(w))
        w = remote(r); check('then HOME', w == [172, 2, 0, 1], str(w))
        w = remote(r); check('then VOL UP (no typematic, no release)', w == [115, 1, 0, 1], str(w))
        w = remote(r); check('then MIC/SEARCH, 0 waiting', w == [217, 0, 0, 1], str(w))
        os.write(p_usb, ev(EV_KEY, 0x130, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = remote(r); check('USB gamepad buttons do not enter the REMOTE queue', w == [0, 0, 0, 1], str(w))
        check('USB pad 0 still shows A held', joy(r, 0)[2] == 1, str(joy(r, 0)))
        os.write(p_rem, ev(EV_KEY, KEY_BACK, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        # BASIC: REMOTE answers after the line, FF + frame 2F
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        r.w(b'REMOTE\r'); rep = r.read(1.0)
        check('BASIC REMOTE: FF + frame 2F BACK, 0 waiting, 1 connected',
              rep == b'\xff' + frame(0x2F, *struct.pack('>hhhh', 158, 0, 0, 1)), rep.hex())
        # KEY_POWER goes through the simulated event FIFO only.
        os.write(p_rem, ev(EV_KEY, 116, 1) + ev(EV_KEY, 116, 2)
                 + ev(EV_KEY, 116, 0) + ev(EV_SYN, 0, 0))
        time.sleep(0.15)
        r.w(b'REMOTE\r'); rep = r.read(1.0)
        check('BASIC REMOTE: single POWER 116, 0 waiting, 1 connected',
              rep == b'\xff' + frame(0x2F, *struct.pack('>hhhh', 116, 0, 0, 1)), rep.hex())
        r.w(b'RM\r'); rep = r.read(1.0)
        check('BASIC RM (empty): FF + frame 2F 0 0 0 1',
              rep == b'\xff' + frame(0x2F, *struct.pack('>hhhh', 0, 0, 0, 1)), rep.hex())
    finally:
        r.stop()
        for fd in (p_usb, p_rem):
            try: os.close(fd)
            except OSError: pass
    # A Bluetooth QWERTY keyboard (event8: arrows + Enter + A-Z, BUS_BLUETOOTH) is not a remote / pad.
    jd4 = os.path.join(td, 'input4'); os.makedirs(jd4)
    os.mkfifo(os.path.join(jd4, 'event3'))   # USB stick pad 0
    os.mkfifo(os.path.join(jd4, 'event8'))   # BT keyboard, must not become pad 1
    p_usb2 = os.open(os.path.join(jd4, 'event3'), os.O_RDWR)
    p_kbd = os.open(os.path.join(jd4, 'event8'), os.O_RDWR)
    r = Run(a.bin, ['-W', '100', '-I', '3'], {'AVB_JOY_DIR': jd4, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'})
    try:
        check('USB pad is pad 0', r.wait_log('joy: pad 0 = ') and 'event3' in r.log().split('joy: pad 0 = ')[1].splitlines()[0], r.log()[-300:])
        time.sleep(1.2)
        kbd_as_pad = [line for line in r.log().splitlines() if 'joy: pad' in line and 'event8' in line]
        check('BT QWERTY keyboard is not a JOY pad', 'joy: pad 1' not in r.log() and not kbd_as_pad, r.log()[-400:])
        check('still only one pad', joy(r, 0, 2) == [1, 0, 0, 0], str(joy(r, 0, 2)))
    finally:
        r.stop()
        for fd in (p_usb2, p_kbd):
            try: os.close(fd)
            except OSError: pass
    # REV-12: a numbered-button pad (Logitech Dual Action 046d:c216: buttons 1-12 = BTN_TRIGGER..) is mapped to the gamepad layout
    jd2 = os.path.join(td, 'input2'); os.makedirs(jd2); os.mkfifo(os.path.join(jd2, 'event5'))
    d0 = os.open(os.path.join(jd2, 'event5'), os.O_RDWR)
    r = Run(a.bin, ['-W', '100', '-I', '3'], {'AVB_JOY_DIR': jd2, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'})
    try:
        check('Dual Action found, log says the buttons are mapped', r.wait_log('joy: pad 0 = ') and 'mapped to the gamepad layout' in r.log(), r.log()[-300:])
        # SDL: a=b1 b=b2 x=b0 y=b3 back=b8 start=b9 lshoulder=b4: bits bottom 0, right 1, top 3, left 4, TL 6, SELECT 10, START 11
        for btn, bit, nm in ((1, 0, 'A'), (2, 1, 'B'), (0, 4, 'X (left)'), (3, 3, 'Y (top)'), (4, 6, 'TL'), (8, 10, 'SELECT/back'), (9, 11, 'START'), (10, 13, 'THUMBL')):
            os.write(d0, ev(EV_KEY, 0x120 + btn, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.12)
            got = joy(r, 0)[2]
            os.write(d0, ev(EV_KEY, 0x120 + btn, 0) + ev(EV_SYN, 0, 0)); time.sleep(0.05)
            check(f'Dual Action button {btn + 1} (raw bit {btn}) -> {nm} (bit {bit})', got == 1 << bit, f'0x{got & 0xFFFF:04X}')
    finally:
        r.stop(); os.close(d0)
    # AVB_JOY_MAP=raw: the numbered order is kept
    r = Run(a.bin, ['-W', '100', '-I', '3'], {'AVB_JOY_DIR': jd2, 'LD_PRELOAD': shim, 'AVB_TTS': 'off', 'AVB_JOY_MAP': 'raw'})
    d0 = os.open(os.path.join(jd2, 'event5'), os.O_RDWR)
    try:
        check('AVB_JOY_MAP=raw: not mapped, button 1 = bit 0', r.wait_log('joy: pad 0 = ') and 'mapped' not in r.log())
        os.write(d0, ev(EV_KEY, 0x120, 1) + ev(EV_KEY, 0x129, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('raw order: buttons 1 + 10 = bits 0 and 9', joy(r, 0)[2] == 0x201, str(joy(r, 0)))
    finally:
        r.stop(); os.close(d0)
    # EACCES on a new remote node must be retried: udev often chmods a HOG node
    # a moment after it appears. A permanent skip list would leave REMOTE empty.
    jd_perm = os.path.join(td, 'input-perm'); os.makedirs(jd_perm)
    os.mkfifo(os.path.join(jd_perm, 'event7'))
    p_rem = os.open(os.path.join(jd_perm, 'event7'), os.O_RDWR)
    os.chmod(os.path.join(jd_perm, 'event7'), 0)
    r = Run(a.bin, ['-W', '100', '-I', '3'], {'AVB_JOY_DIR': jd_perm, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'})
    try:
        check('perm-denied remote is logged, not claimed yet', r.wait_log('not readable yet') and 'joy: pad' not in r.log(), r.log()[-400:])
        time.sleep(0.3)
        check('still no pad while the node is unreadable', 'joy: pad' not in r.log(), r.log()[-300:])
        os.chmod(os.path.join(jd_perm, 'event7'), 0o666)
        check('remote is claimed after chmod (EACCES was not skipped forever)', r.wait_log('joy: pad 0 = ', 3) and 'event7' in r.log(), r.log()[-400:])
        os.write(p_rem, ev(EV_KEY, 103, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)  # KEY_UP
        w = remote(r)
        check('REMOTE after delayed open: UP (103), 1 remote connected', w == [103, 0, 0, 1], str(w))
    finally:
        r.stop(); os.close(p_rem)

    # AVB_JOY=off: no thread, frame still answers 8000
    r = Run(a.bin, ['-W', '100'], {'AVB_JOY': 'off', 'AVB_TTS': 'off'})
    try:
        check('AVB_JOY=off: logged, JOY 0 = 8000', r.wait_log('joy: off') and joy(r, 0) == [-32768, 0, 0, 0])
        check('AVB_JOY=off: REMOTE is 0 0 0 0 (no remote)', remote(r) == [0, 0, 0, 0], str(remote(r)))
    finally:
        r.stop()
    print('ALL PASS' if not FAILS else f'FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()
