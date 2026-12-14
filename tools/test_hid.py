#!/usr/bin/env python3
"""test_hid.py - BASIC KEY / MOUSE (frame 2E, CAPS3 0020) through the real avbangerd (silent).
GPL-2.0-or-later. FIFOs + tools/joyshim.c (LD_PRELOAD), same as test_joy.py. No sound.

  python3 tools/test_hid.py [--bin ./avbangerd]
"""
import argparse, os, struct, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, frame, check, FAILS
from test_hiscore import caps3
EV_SYN, EV_KEY, EV_REL = 0, 1, 2
KEY_A, KEY_C, KEY_L = 30, 46, 38
KEY_ENTER, KEY_ESC, KEY_BACKSPACE = 28, 1, 14
KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN = 105, 106, 103, 108
KEY_LEFTSHIFT, KEY_LEFTCTRL, KEY_CAPSLOCK = 42, 29, 58
KEY_1, KEY_SPACE, KEY_DELETE = 2, 57, 111
BTN_LEFT, BTN_RIGHT, BTN_MIDDLE = 0x110, 0x111, 0x112
REL_X, REL_Y = 0, 1

def ev(t, c, v): return struct.pack('llHHi', 0, 0, t, c, v)

def ask(r, cmd, *d):
    r.c.sendall(frame(cmd, *d)); t0 = time.time(); x = b''
    while time.time() - t0 < 1.0:
        try: x += r.c.recv(512)
        except Exception: pass
        if len(x) >= 2 and len(x) >= x[1] + 4: break
    return x

def words(x, cmd=0x2E):
    return list(struct.unpack('>hhhh', x[3:11])) if len(x) == 12 and x[2] == cmd else None

FLAGS = {'last': None}

def raw_key(r): return words(ask(r, 0x2E, 0))
def raw_mouse(r, arg=None): return words(ask(r, 0x2E, 1 if arg is None else arg + 2))

def _strip(w):
    """REV-21: word 3 of every KEY/MOUSE answer is the connected flags (bit 0 keyboard, bit 1 mouse).
    The value checks below compare words 0-2 (word 3 shown as 0); the flags have their own checks."""
    if w is None: return None
    FLAGS['last'] = w[3]
    return w[:3] + [0]

def key(r):
    return _strip(words(ask(r, 0x2E, 0)))

def mouse(r, arg=None):
    """BASIC MOUSE (arg None = bare, 0-255), MOUSE 0 (0-63), MOUSE 1 (recenter, 0-255), MOUSE 2 (deltas).
    Frame 2E kinds (1 Dec 2026 layout): 01 bare, 02 = MOUSE 0, 03 = MOUSE 1, 04 = MOUSE 2."""
    kind = 1 if arg is None else arg + 2
    return _strip(words(ask(r, 0x2E, kind)))

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    td = tempfile.mkdtemp(prefix='avbhid-'); shim = os.path.join(td, 'joyshim.so')
    subprocess.run(['gcc', '-shared', '-fPIC', '-O1', '-o', shim, os.path.join(HERE, 'joyshim.c'), '-ldl'], check=True)
    jd = os.path.join(td, 'input'); os.makedirs(jd)
    os.mkfifo(os.path.join(jd, 'event8'))   # BT QWERTY keyboard
    os.mkfifo(os.path.join(jd, 'event6'))   # mouse
    kbd = os.open(os.path.join(jd, 'event8'), os.O_RDWR)
    mse = os.open(os.path.join(jd, 'event6'), os.O_RDWR)
    r = Run(a.bin, ['-W', '100', '-I', '3'], {
        'AVB_HID_DIR': jd, 'AVB_JOY_DIR': jd, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'
    })
    try:
        check('log: hid watching', r.wait_log('hid: watching'))
        # joyshim EVIOCGBIT returns a byte count, like the kernel: classify() must not require ioctl == 0.
        check('keyboard found', r.wait_log('keyboard') and 'event8' in r.log(), r.log()[-400:])
        check('mouse found', 'event6' in r.log() and 'mouse' in r.log(), r.log()[-400:])
        check('BT QWERTY is not a JOY pad', 'joy: pad' not in r.log() or 'event8' not in ''.join(
            line for line in r.log().splitlines() if 'joy: pad' in line), r.log()[-400:])
        c3 = caps3(r)
        check('CAPS3 has 0020 (KEY/MOUSE), 0040 (REMOTE), 0080 (PRINTER) and the earlier bits', c3 >= 0 and (c3 & 0x00FF) == 0x00FF, f'0x{c3:04X}')
        check('KEY empty: 0 0 mods 0', key(r) == [0, 0, 0, 0], str(key(r)))
        k, m = raw_key(r), raw_mouse(r)
        check('REV-21 word 3: KEY and MOUSE report keyboard+mouse connected (3)', k and m and k[3] == 3 and m[3] == 3, str((k, m)))
        check('REV-21 word 3 is the same on MOUSE 0 / MOUSE 2', raw_mouse(r, 0)[3] == 3 and raw_mouse(r, 2)[3] == 3, '')
        check('MOUSE at rest: 128 128 0 0 (0-255), MOUSE 0 is 32 32 0 0', mouse(r) == [128, 128, 0, 0] and mouse(r, 0) == [32, 32, 0, 0], str((mouse(r), mouse(r, 0))))

        os.write(kbd, ev(EV_KEY, KEY_A, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('KEY a (unshifted): 97, 0 remaining', key(r) == [97, 0, 0, 0], str(key(r)))
        check('KEY again is empty', key(r) == [0, 0, 0, 0], str(key(r)))

        os.write(kbd, ev(EV_KEY, KEY_LEFTSHIFT, 1) + ev(EV_KEY, KEY_A, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = key(r)
        check('KEY Shift+A is 65, Shift bit set', w and w[0] == 65 and (w[2] & 1), str(w))
        os.write(kbd, ev(EV_KEY, KEY_A, 0) + ev(EV_KEY, KEY_LEFTSHIFT, 0) + ev(EV_SYN, 0, 0)); time.sleep(0.05)

        os.write(kbd, ev(EV_KEY, KEY_CAPSLOCK, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        os.write(kbd, ev(EV_KEY, KEY_CAPSLOCK, 0) + ev(EV_KEY, KEY_A, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = key(r)
        check('Caps Lock + a is 65, Caps bit set', w and w[0] == 65 and (w[2] & 8), str(w))
        os.write(kbd, ev(EV_KEY, KEY_A, 0) + ev(EV_KEY, KEY_LEFTSHIFT, 1) + ev(EV_KEY, KEY_A, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = key(r)
        check('Caps + Shift + A is 97 (xor)', w and w[0] == 97, str(w))
        os.write(kbd, ev(EV_KEY, KEY_A, 0) + ev(EV_KEY, KEY_LEFTSHIFT, 0) + ev(EV_KEY, KEY_CAPSLOCK, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        os.write(kbd, ev(EV_KEY, KEY_CAPSLOCK, 0) + ev(EV_SYN, 0, 0)); time.sleep(0.05)

        os.write(kbd, ev(EV_KEY, KEY_LEFTCTRL, 1) + ev(EV_KEY, KEY_C, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = key(r)
        check('Ctrl+C is BREAK (3)', w and w[0] == 3 and (w[2] & 2), str(w))
        os.write(kbd, ev(EV_KEY, KEY_C, 0) + ev(EV_KEY, KEY_L, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = key(r)
        check('Ctrl+L is CLEAR (12)', w and w[0] == 12, str(w))
        os.write(kbd, ev(EV_KEY, KEY_L, 0) + ev(EV_KEY, KEY_LEFTCTRL, 0) + ev(EV_SYN, 0, 0)); time.sleep(0.05)

        for code, want, name in ((KEY_ENTER, 13, 'Enter'), (KEY_ESC, 3, 'Esc/BREAK'),
                                 (KEY_BACKSPACE, 8, 'Backspace'), (KEY_LEFT, 8, 'left'),
                                 (KEY_RIGHT, 9, 'right'), (KEY_DOWN, 10, 'down'),
                                 (KEY_UP, 94, 'up'), (KEY_DELETE, 12, 'Delete/CLEAR'),
                                 (KEY_SPACE, 32, 'space'), (KEY_1, 49, '1')):
            os.write(kbd, ev(EV_KEY, code, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.08)
            w = key(r)
            check(f'KEY {name} is {want}', w and w[0] == want, str(w))
            os.write(kbd, ev(EV_KEY, code, 0) + ev(EV_SYN, 0, 0))

        # typematic (value 2) is ignored; a second press (value 1) queues
        os.write(kbd, ev(EV_KEY, KEY_A, 1) + ev(EV_KEY, KEY_A, 2) + ev(EV_KEY, KEY_A, 2) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        w = key(r)
        check('typematic is ignored: one a, queue empty after', w == [97, 0, 0, 0] and key(r) == [0, 0, 0, 0], str(w))

        # queue of 32, drop oldest
        for _ in range(33):
            os.write(kbd, ev(EV_KEY, KEY_1, 1) + ev(EV_KEY, KEY_1, 0) + ev(EV_SYN, 0, 0))
        time.sleep(0.2)
        w = key(r)
        check('overflow drops the oldest: first read is 49 with 31 remaining', w == [49, 31, 0, 0], str(w))
        n = 1
        while True:
            w = key(r)
            if not w or w[0] == 0: break
            n += 1
            if n > 40: break
        check('queue drained to 32 keys total', n == 32, str(n))

        # mouse (1 Dec 2026 layout): one position 0-510 REL units; 0-255 = half, 0-63 = an eighth, same travel
        os.write(mse, ev(EV_REL, REL_X, 16) + ev(EV_REL, REL_Y, -8) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('MOUSE +16x -8y -> 136 124 (0-255)', mouse(r) == [136, 124, 0, 0], str(mouse(r)))
        check('MOUSE 0 +16x -8y -> 34 31 (0-63, same movement)', mouse(r, 0) == [34, 31, 0, 0], str(mouse(r, 0)))
        os.write(mse, ev(EV_KEY, BTN_LEFT, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        check('MOUSE left button bit 0 (both views)', mouse(r)[2] == 1 and mouse(r, 0)[2] == 1, str(mouse(r)))
        w = mouse(r, 2)
        check('MOUSE 2 deltas are 16 -8, button held, then cleared', w == [16, -8, 1, 0] and mouse(r, 2) == [0, 0, 1, 0], str(w))
        os.write(mse, ev(EV_KEY, BTN_LEFT, 0) + ev(EV_KEY, BTN_RIGHT, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        check('MOUSE right button bit 1', mouse(r)[2] == 2, str(mouse(r)))
        os.write(mse, ev(EV_KEY, BTN_RIGHT, 0) + ev(EV_KEY, BTN_MIDDLE, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        check('MOUSE middle button bit 2', mouse(r)[2] == 4, str(mouse(r)))
        os.write(mse, ev(EV_KEY, BTN_MIDDLE, 0) + ev(EV_SYN, 0, 0)); time.sleep(0.05)
        os.write(mse, ev(EV_REL, REL_X, 10000) + ev(EV_REL, REL_Y, 10000) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        check('MOUSE clamps at 255 255 (no wrap), MOUSE 0 at 63 63', mouse(r) == [255, 255, 0, 0] and mouse(r, 0) == [63, 63, 0, 0], str((mouse(r), mouse(r, 0))))
        os.write(mse, ev(EV_REL, REL_X, -30000) + ev(EV_REL, REL_Y, -30000) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        check('MOUSE clamps at 0 0 (no wrap), MOUSE 0 at 0 0', mouse(r) == [0, 0, 0, 0] and mouse(r, 0) == [0, 0, 0, 0], str((mouse(r), mouse(r, 0))))
        os.write(mse, ev(EV_REL, REL_X, 255) + ev(EV_REL, REL_Y, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        check('0-255 is half the REL position: +255 -> 127, +1 -> 0 ; 0-63 is an eighth: 31, 0', mouse(r) == [127, 0, 0, 0] and mouse(r, 0) == [31, 0, 0, 0], str((mouse(r), mouse(r, 0))))
        os.write(mse, ev(EV_REL, REL_X, 255) + ev(EV_SYN, 0, 0)); time.sleep(0.1)
        check('full travel is 510 REL units for both (510 -> 255 / 63)', mouse(r) == [255, 0, 0, 0] and mouse(r, 0) == [63, 0, 0, 0], str((mouse(r), mouse(r, 0))))
        w = mouse(r, 1)  # recenter + read 0-255 (kind 3)
        check('MOUSE 1 recenters to 128 128 and replies 0-255; deltas cleared', w[:2] == [128, 128] and mouse(r, 2) == [0, 0, 0, 0] and mouse(r, 0)[:2] == [32, 32], str(w))
        check('frame kinds: 05 and 255 get no reply (renumbered kinds 01-04 only)', ask(r, 0x2E, 5) == b'' and ask(r, 0x2E, 255) == b'')

        # BASIC
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        os.write(kbd, ev(EV_KEY, KEY_A, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        r.w(b'KEY\r'); rep = r.read(1.0)
        check('BASIC KEY: FF + frame 2E 97 0 0 3 (word 3: keyboard+mouse connected)',
              rep == b'\xff' + frame(0x2E, *struct.pack('>hhhh', 97, 0, 0, 3)), rep.hex())
        r.w(b'KY\r'); rep = r.read(1.0)
        check('BASIC KY (empty): FF + frame 2E 0 0 0 3',
              rep == b'\xff' + frame(0x2E, *struct.pack('>hhhh', 0, 0, 0, 3)), rep.hex())
        def mrep(w): return b'\xff' + frame(0x2E, *struct.pack('>hhhh', *w))
        r.w(b'MOUSE 1\r'); rep = r.read(1.0)
        check('BASIC MOUSE 1 recenters: FF + frame 2E 128 128 0 3', rep == mrep((128, 128, 0, 3)), rep.hex())
        os.write(mse, ev(EV_REL, REL_X, 16) + ev(EV_REL, REL_Y, -8) + ev(EV_KEY, BTN_RIGHT, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        r.w(b'MOUSE\r'); rep = r.read(1.0)
        check('BASIC MOUSE (bare, 0-255): FF + frame 2E 136 124 2 3', rep == mrep((136, 124, 2, 3)), rep.hex())
        r.w(b'MS\r'); rep = r.read(1.0)
        check('BASIC MS (bare, 0-255): same', rep == mrep((136, 124, 2, 3)), rep.hex())
        r.w(b'MS 0\r'); rep = r.read(1.0)
        check('BASIC MS 0 (0-63): 34 31 2 3', rep == mrep((34, 31, 2, 3)), rep.hex())
        r.w(b'MOUSE 2\r'); rep = r.read(1.0)
        check('BASIC MOUSE 2 (deltas): 16 -8 2 3', rep == mrep((16, -8, 2, 3)), rep.hex())
        r.w(b'MS 2\r'); rep = r.read(1.0)
        check('BASIC MS 2 again: 0 0 2 3 (cleared)', rep == mrep((0, 0, 2, 3)), rep.hex())
        r.w(b'MOUSE 3\r'); rep = r.read(0.6)
        check('BASIC MOUSE 3 is rejected (no reply)', rep == b'', rep.hex())
    finally:
        r.stop()
        for fd in (kbd, mse):
            try: os.close(fd)
            except OSError: pass

    # EACCES on a keyboard node is retried after udev/chmod, not skipped forever.
    jd_perm = os.path.join(td, 'input-perm'); os.makedirs(jd_perm)
    os.mkfifo(os.path.join(jd_perm, 'event8'))
    kbd2 = os.open(os.path.join(jd_perm, 'event8'), os.O_RDWR)
    os.chmod(os.path.join(jd_perm, 'event8'), 0)
    r = Run(a.bin, ['-W', '100', '-I', '3'], {
        'AVB_HID_DIR': jd_perm, 'AVB_JOY_DIR': jd_perm, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'
    })
    try:
        check('perm-denied keyboard is logged, not claimed yet', r.wait_log('not readable yet') and 'keyboard found' not in r.log() and 'event8' not in ''.join(line for line in r.log().splitlines() if 'hid: ' in line and '=' in line), r.log()[-400:])
        check('REV-21 word 3: nothing claimed yet -> flags 0', raw_key(r)[3] == 0 and raw_mouse(r)[3] == 0, str(raw_key(r)))
        os.chmod(os.path.join(jd_perm, 'event8'), 0o666)
        check('keyboard is claimed after chmod', r.wait_log('AVB test keyboard', 3), r.log()[-400:])
        os.write(kbd2, ev(EV_KEY, KEY_A, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('KEY a after delayed open', key(r) == [97, 0, 0, 0], str(key(r)))
        check('REV-21 word 3: keyboard only -> flags 1 (bit 1 mouse clear)', raw_key(r)[3] == 1 and raw_mouse(r)[3] == 1, str(raw_mouse(r)))
    finally:
        r.stop()
        try: os.close(kbd2)
        except OSError: pass

    def write_kind(path, kind):
        with open(path + '.kind', 'w') as f:
            f.write(kind + '\n')

    def hid_claims(log):
        return [line for line in log.splitlines() if 'hid: ' in line and '=' in line]

    # event3 was a BLE remote, then a real keyboard appears at a new inode.
    jd_new = os.path.join(td, 'input-newino'); os.makedirs(jd_new)
    ev_new = os.path.join(jd_new, 'event3')
    os.mkfifo(ev_new)
    write_kind(ev_new, 'remote')
    rem_fd = os.open(ev_new, os.O_RDWR)
    ino_rem = os.stat(ev_new).st_ino
    kbd_new = -1
    r = Run(a.bin, ['-W', '100', '-I', '3'], {
        'AVB_HID_DIR': jd_new, 'AVB_JOY_DIR': jd_new, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'
    })
    try:
        check('remote on event3 is ignored once',
              r.wait_log('not a keyboard or mouse', 3) and 'event3' in r.log()
              and not any('event3' in line for line in hid_claims(r.log())), r.log()[-400:])
        time.sleep(2.2)
        check('ignore of the remote is not repeated every scan',
              r.log().count('not a keyboard or mouse') == 1, r.log()[-400:])
        os.close(rem_fd); rem_fd = -1
        os.unlink(ev_new)
        os.mkfifo(ev_new)
        write_kind(ev_new, 'keyboard')
        kbd_new = os.open(ev_new, os.O_RDWR)
        ino_kbd = os.stat(ev_new).st_ino
        check('replacement keyboard has a new inode', ino_kbd != ino_rem, f'{ino_rem} -> {ino_kbd}')
        check('keyboard claimed on event3 after new inode',
              r.wait_log('AVB test keyboard', 3) and any('event3' in line and 'keyboard' in line for line in hid_claims(r.log())),
              r.log()[-500:])
        os.write(kbd_new, ev(EV_KEY, KEY_A, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('KEY a from replacement keyboard (new inode)', key(r) == [97, 0, 0, 0], str(key(r)))
    finally:
        r.stop()
        for fd in (rem_fd, kbd_new):
            if fd >= 0:
                try: os.close(fd)
                except OSError: pass

    # event3 hid-generic stub, then the same inode becomes a real keyboard.
    jd_re = os.path.join(td, 'input-reuse'); os.makedirs(jd_re)
    ev_re = os.path.join(jd_re, 'event3')
    os.mkfifo(ev_re)
    write_kind(ev_re, 'stub')
    stub_fd = os.open(ev_re, os.O_RDWR)
    ino_stub = os.stat(ev_re).st_ino
    r = Run(a.bin, ['-W', '100', '-I', '3'], {
        'AVB_HID_DIR': jd_re, 'AVB_JOY_DIR': jd_re, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'
    })
    try:
        check('hid-generic stub on event3 is ignored once',
              r.wait_log('not a keyboard or mouse', 3) and 'event3' in r.log()
              and not any('event3' in line for line in hid_claims(r.log())), r.log()[-400:])
        write_kind(ev_re, 'keyboard')
        check('event3 inode unchanged after kind switch', os.stat(ev_re).st_ino == ino_stub, str(os.stat(ev_re).st_ino))
        check('keyboard claimed on event3 after reused inode',
              r.wait_log('AVB test keyboard', 3) and any('event3' in line and 'keyboard' in line for line in hid_claims(r.log())),
              r.log()[-500:])
        os.write(stub_fd, ev(EV_KEY, KEY_A, 1) + ev(EV_SYN, 0, 0)); time.sleep(0.15)
        check('KEY a from replacement keyboard (reused inode)', key(r) == [97, 0, 0, 0], str(key(r)))
    finally:
        r.stop()
        try: os.close(stub_fd)
        except OSError: pass

    # REV-21 word 3 rules (bus + capabilities, no names): the Pi's vc4-hdmi CEC "mouse" never counts, an
    # MX-Master-like keyboard+mouse node without LEDs counts as a mouse only, a combo keyboard with a Caps
    # Lock LED counts as both, and unplugging clears the bit.
    jd_f = os.path.join(td, 'input-flags'); os.makedirs(jd_f)
    fl = {}
    def add_kind(n, kind):
        p = os.path.join(jd_f, f'event{n}')
        os.mkfifo(p); write_kind(p, kind); fl[n] = os.open(p, os.O_RDWR); return p
    add_kind(1, 'cec')
    r = Run(a.bin, ['-W', '100', '-I', '3'], {'AVB_HID_DIR': jd_f, 'AVB_JOY_DIR': jd_f, 'LD_PRELOAD': shim, 'AVB_TTS': 'off'})
    try:
        check('cec node claimed as a mouse but not counted', r.wait_log('not counted as connected', 3), r.log()[-400:])
        check('word 3 with only the CEC node: 0', raw_mouse(r)[3] == 0 and raw_key(r)[3] == 0, str(raw_mouse(r)))
        p_km = add_kind(4, 'kbdmouse')
        check('kbdmouse node claimed, counted as a mouse', r.wait_log('counted as a mouse', 3), r.log()[-400:])
        check('word 3 with an MX-like keyboard+mouse node: 2 (mouse only)', raw_mouse(r)[3] == 2 and raw_key(r)[3] == 2, str(raw_key(r)))
        add_kind(5, 'combo')
        check('combo keyboard claimed', r.wait_log('event5', 3), r.log()[-400:])
        time.sleep(0.2)
        check('word 3 with a combo keyboard (Caps Lock LED) too: 3', raw_key(r)[3] == 3, str(raw_key(r)))
        os.close(fl[4]); os.unlink(p_km)
        r.wait_log('event4 gone', 3); time.sleep(0.2)
        check('word 3 still 3 after the MX-like node goes (combo is both)', raw_key(r)[3] == 3, str(raw_key(r)))
    finally:
        r.stop()
        for k, f in fl.items():
            try: os.close(f)
            except OSError: pass

    # AVB_HID=off: KEY still answers 0
    r = Run(a.bin, ['-W', '100'], {'AVB_HID': 'off', 'AVB_TTS': 'off'})
    try:
        check('AVB_HID=off logged, KEY is 0 0 0 0', r.wait_log('hid: off') and words(ask(r, 0x2E, 0)) == [0, 0, 0, 0])
        check('MOUSE with hid off still 128 128 (0-255) and 32 32 (MOUSE 0)', words(ask(r, 0x2E, 1)) == [128, 128, 0, 0] and words(ask(r, 0x2E, 2)) == [32, 32, 0, 0])
    finally:
        r.stop()
    print('ALL PASS' if not FAILS else f'FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()
