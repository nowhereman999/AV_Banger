#!/usr/bin/env python3
"""test_pair.py - BASIC PAIR / frame 2A (CAPS3 0008): status with no adapter, list/forget
the 60 s window through a fake backend, found-device confirm (status 10 + YES/NO),
type filters, and discovery on/off. GPL-2.0-or-later. Silent (ALSA null).

  python3 tools/test_pair.py [--bin ./avbangerd]
"""
import argparse, os, struct, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, frame, check, FAILS
from test_hiscore import caps3

def unpack(x, cmd=0x2A):
    if not x or len(x) < 4: return None
    n = x[1]
    if len(x) < n + 4 or x[2] != cmd: return None
    body = x[3:3 + n]
    if n == 8: return struct.unpack('>hhhh', body)
    if n == 32: return struct.unpack('>16h', body)
    return body

def ask(r, *d):
    from test_save_say import ask as _ask
    return unpack(_ask(r, 0x2A, *d))

def name_of(w):
    if not w or w[0] != 0 or w[1] <= 0: return ''
    L = w[1]; chars = []
    for k in range(L):
        word = w[2 + k // 2] & 0xFFFF
        chars.append(chr((word >> 8) if k % 2 == 0 else (word & 0xFF)))
    return ''.join(chars)

def found_name_of(w):
    if not w or w[0] != 10 or len(w) < 11: return ''
    L = w[2]; chars = []
    for k in range(L):
        word = w[3 + k // 2] & 0xFFFF
        chars.append(chr((word >> 8) if k % 2 == 0 else (word & 0xFF)))
    return ''.join(chars)

def write_devs(d, rows):
    with open(os.path.join(d, 'devices'), 'w') as f:
        for addr, name, conn in rows:
            f.write(f'{addr}\t{name}\t{conn}\n')

def discovery(d):
    path = os.path.join(d, 'discovery')
    if not os.path.isfile(path):
        return ''
    return open(path).read().strip()

def ready_probes(d):
    path = os.path.join(d, 'ready_probes')
    if not os.path.isfile(path):
        return 0
    try:
        return int(open(path).read().strip() or 0)
    except ValueError:
        return 0

def wait_disc(d, want='on', sec=3):
    t0 = time.time()
    while time.time() - t0 < sec:
        if discovery(d) == want:
            return True
        time.sleep(0.05)
    return discovery(d) == want

def write_event(d, line):
    with open(os.path.join(d, 'event'), 'w') as f:
        f.write(line if line.endswith('\n') else line + '\n')

def wait_st(r, want, sec=3):
    t0 = time.time(); got = None
    while time.time() - t0 < sec:
        time.sleep(0.15)
        s = ask(r, 0)
        if s and s[0] == want:
            return s
        got = s
    return got

def tests(bin_):
    # No adapter, no fake: BT not ready (the current Pi: no hci0)
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_TTS': 'off'})
    try:
        check('log: no Bluetooth adapter', r.wait_log('pair: no Bluetooth adapter'))
        c3 = caps3(r)
        check('CAPS3 has 0008 (PAIR) plus 0001/0002/0004/0010/0020/0040/0080', c3 >= 0 and (c3 & 0x00FF) == 0x00FF, f'0x{c3:04X}')
        s = ask(r, 0)
        check('PAIR with no hci0: status 4 (BT not ready)', s == (4, 0, 0, 0), str(s))
        s = ask(r, 1, 0)
        check('PAIR 0 with no hci0: status 4', s and s[0] == 4, str(s))
        s = ask(r, 2, 1)
        check('PAIR FORGET 1 with no hci0: status 4', s == (4, 0, 0, 0), str(s))
    finally:
        r.stop()

    fd = tempfile.mkdtemp(prefix='avbpair-')
    open(os.path.join(fd, 'ready'), 'w').write('0\n')
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd, 'AVB_PAIR_WINDOW': '2'})
    try:
        check('fake backend log', r.wait_log('pair: fake backend'))
        s = ask(r, 0)
        check('fake ready=0: BT not ready', s == (4, 0, 0, 0), str(s))
    finally:
        r.stop()

    open(os.path.join(fd, 'ready'), 'w').write('1\n')
    write_devs(fd, [
        ('CC:CC:CC:CC:CC:CC', 'ZEBRA', 0),
        ('AA:BB:CC:DD:EE:FF', 'SHIELD Remote', 1),
        ('11:22:33:44:55:66', 'ALPHA PAD', 0),
    ])
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd, 'AVB_PAIR_WINDOW': '2'})
    try:
        check('fake ready starts', r.wait_log('pair: fake backend'))
        s = ask(r, 1, 0)
        check('PAIR 0 summary: 3 devices', s == (0, 3, 0, 0), str(s))
        e = ask(r, 1, 1)
        check('PAIR 1 is ALPHA PAD (alphabetical), not connected',
              e and e[0] == 0 and name_of(e) == 'ALPHA PAD' and e[10] == 1 and e[11] == 3 and e[15] == 0, f'{e} {name_of(e)!r}')
        e = ask(r, 1, 2)
        check('PAIR 2 is SHIELD Remote, connected, MAC AA:BB:CC:DD:EE:FF',
              e and name_of(e) == 'SHIELD Remote' and e[15] == 1
              and (e[12] & 0xFFFF) == 0xAABB and (e[13] & 0xFFFF) == 0xCCDD and (e[14] & 0xFFFF) == 0xEEFF,
              f'{e} {name_of(e)!r}')
        e = ask(r, 1, 3)
        check('PAIR 3 is ZEBRA', e and name_of(e) == 'ZEBRA', name_of(e))
        e = ask(r, 1, 4)
        check('PAIR 4: no entry (status 5)', e and e[0] == 5 and e[11] == 3, str(e))
        s = ask(r, 2, 2)  # forget SHIELD Remote (index 2)
        check('PAIR FORGET 2: ok, 2 left', s == (0, 0, 2, 0), str(s))
        check('PAIR FORGET logs the forgotten name',
              'pair: forget' in r.log() and 'SHIELD' in r.log(), r.log()[-300:])
        s = ask(r, 1, 0)
        check('after forget: 2 devices', s == (0, 2, 0, 0), str(s))
        e = ask(r, 1, 1)
        check('index 1 is still ALPHA PAD', e and name_of(e) == 'ALPHA PAD', name_of(e))
        e = ask(r, 1, 2)
        check('index 2 is now ZEBRA', e and name_of(e) == 'ZEBRA', name_of(e))
        s = ask(r, 2, 9)
        check('FORGET 9: no entry', s and s[0] == 5, str(s))

        # window: first PAIR starts listening
        s = ask(r, 0)
        check('PAIR opens a 2 s window: listening, 2 s left', s and s[0] == 1 and s[1] in (1, 2), str(s))
        check('discovery stays on for the open window', wait_disc(fd) and r.wait_log('pair: discovery on'), discovery(fd))
        s = ask(r, 0)
        check('PAIR while listening only reports (does not restart)', s and s[0] == 1 and 0 < s[1] <= 2, str(s))
        # simulate a successful pair
        with open(os.path.join(fd, 'event'), 'w') as f:
            f.write('paired\t99:88:77:66:55:44\tNEW REMOTE\n')
        t0 = time.time()
        got = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            s = ask(r, 0)
            if s and s[0] == 2:
                got = s; break
            if s and s[0] == 1:
                continue
            got = s; break
        check('window closes as paired (status 2) after the fake event', got == (2, 0, 0, 0), str(got))
        s = ask(r, 0)
        check('bare PAIR still reports sticky status 2 (hold, not a new window)', s == (2, 0, 0, 0), str(s))
        e = ask(r, 1, 0)
        check('new device is in the list', e and e[1] == 3, str(e))
        # PAIR 0 clears the sticky hold: next bare PAIR opens a new window
        s = ask(r, 0)
        check('PAIR after PAIR 0 opens a new window', s and s[0] == 1, str(s))
        # let it time out (2 s)
        t0 = time.time(); got = None
        while time.time() - t0 < 4:
            time.sleep(0.2)
            s = ask(r, 0)
            if s and s[0] == 3:
                got = s; break
        check('window times out: status 3', got == (3, 0, 0, 0), str(got))
        check('timeout is logged and discovery stops', 'pair: timeout' in r.log() and discovery(fd) == 'off', discovery(fd) + r.log()[-400:])
        s = ask(r, 0)
        check('PAIR after timeout opens a new window again', s and s[0] == 1, str(s))
        check('discovery on again for the new window', wait_disc(fd), discovery(fd))

        # passkey (status 6): 6-digit code, window stays open, high word has 0x80
        with open(os.path.join(fd, 'event'), 'w') as f:
            f.write('passkey\t123456\n')
        t0 = time.time(); got = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            s = ask(r, 0)
            if s and s[0] == 6:
                got = s; break
        check('passkey event: status 6, 12|0x80 and 3456', got and got[0] == 6 and got[2] == (12 | 0x80) and got[3] == 3456, str(got))
        check('discovery stays on while status 6 (window extended)', discovery(fd) == 'on' and 'pair: discovery off' not in r.log().split('passkey pending')[-1], discovery(fd))
        s = ask(r, 0)
        check('PAIR while status 6 only reports (does not consume)', s and s[0] == 6 and s[3] == 3456, str(s))
        with open(os.path.join(fd, 'event'), 'w') as f:
            f.write('passkey\t1234\n')
        t0 = time.time(); got = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            s = ask(r, 0)
            if s and s[0] == 6 and s[3] == 1234 and s[2] == 0:
                got = s; break
        check('4-digit passkey: status 6, hi 0, lo 1234', got and got[0] == 6 and got[2] == 0 and got[3] == 1234, str(got))

        # confirm (status 7): PAIR YES stays listening; PAIR NO fails
        with open(os.path.join(fd, 'event'), 'w') as f:
            f.write('confirm\t654321\n')
        t0 = time.time(); got = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            s = ask(r, 0)
            if s and s[0] == 7:
                got = s; break
        check('confirm event: status 7, 65|0x80 and 4321', got and got[0] == 7 and got[2] == (65 | 0x80) and got[3] == 4321, str(got))
        check('discovery stays on while status 7', discovery(fd) == 'on', discovery(fd))
        s = ask(r, 3)
        check('PAIR YES from status 7 returns to listening', s and s[0] == 1, str(s))
        check('discovery still on after YES (window still open)', discovery(fd) == 'on', discovery(fd))
        with open(os.path.join(fd, 'event'), 'w') as f:
            f.write('confirm\t111111\n')
        t0 = time.time(); got = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            s = ask(r, 0)
            if s and s[0] == 7:
                got = s; break
        s = ask(r, 4)
        check('PAIR NO from status 7 is failed (status 9)', s == (9, 0, 0, 0), str(s))
        s = ask(r, 0)
        check('next PAIR consumes the failed result', s == (9, 0, 0, 0), str(s))
        s = ask(r, 0)
        check('PAIR after a consumed failed result opens a new window', s and s[0] == 1, str(s))

        # host PIN (status 8) then PAIR PIN n (32-bit 1234 = 00 00 04 D2)
        with open(os.path.join(fd, 'event'), 'w') as f:
            f.write('needpin\n')
        t0 = time.time(); got = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            s = ask(r, 0)
            if s and s[0] == 8:
                got = s; break
        check('needpin event: status 8', got and got[0] == 8, str(got))
        s = ask(r, 5, 0, 0, 4, 0xD2)
        check('PAIR PIN 1234 from status 8 returns to listening', s and s[0] == 1, str(s))

        # failed event
        with open(os.path.join(fd, 'event'), 'w') as f:
            f.write('failed\n')
        t0 = time.time(); got = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            s = ask(r, 0)
            if s and s[0] == 9:
                got = s; break
        check('failed event: status 9', got == (9, 0, 0, 0), str(got))

        # Host-initiated find: never auto-bond. Status 10 offers the name; YES/NO decide.
        # Status 9 is still consume-once (the hold applies to status 2 only).
        s = ask(r, 0)
        check('new window for found-confirm tests', s and s[0] == 1, str(s))
        check('discovery on for found-confirm window', wait_disc(fd), discovery(fd))
        n0 = ask(r, 1, 0)
        count0 = n0[1] if n0 else -1
        write_event(fd, 'found\t12:34:56:78:9A:BC\tiPhone\tphone')
        time.sleep(0.4)
        s = ask(r, 0)
        n1 = ask(r, 1, 0)
        check('phone is ignored: still listening, not added',
              s and s[0] == 1 and n1 and n1[1] == count0 and 'pair: ignored iPhone (12:34:56:78:9A:BC)' in r.log(),
              f'{s} {n1}')
        write_event(fd, 'found\tAA:AA:AA:00:00:02\tLiving Speaker\taudio')
        time.sleep(0.4)
        s = ask(r, 0)
        n1 = ask(r, 1, 0)
        check('speaker is ignored: still listening, not added',
              s and s[0] == 1 and n1 and n1[1] == count0 and 'pair: ignored Living Speaker' in r.log(),
              f'{s} {n1}')

        # Generic HID / SHIELD remote (Appearance 0x0180 + HOGP UUID) is a PAD, never a keyboard.
        write_event(fd, 'found\t02:00:00:00:00:01\tNVIDIA SHIELD Remote\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        got = wait_st(r, 10, 3)
        check('SHIELD remote is offered as status 10 (not auto-paired)',
              got and got[0] == 10 and found_name_of(got) == 'NVIDIA SHIELD Re' and got[11] == 4,
              f'{got} {found_name_of(got)!r}')
        check('discovery stays on while status 10 (window extended)', discovery(fd) == 'on', discovery(fd))
        s = ask(r, 0)
        check('PAIR while status 10 only reports (does not consume)',
              s and s[0] == 10 and found_name_of(s) == 'NVIDIA SHIELD Re', found_name_of(s))
        n1 = ask(r, 1, 0)
        check('offered SHIELD is not in the paired list yet', n1 and n1[1] == count0, str(n1))
        s = ask(r, 4)  # PAIR NO
        check('PAIR NO on status 10 returns to listening (does not fail the window)',
              s and s[0] == 1, str(s))
        check('declined log and discovery still on',
              'pair: declined NVIDIA SHIELD Remote (02:00:00:00:00:01)' in r.log() and discovery(fd) == 'on',
              discovery(fd))

        write_event(fd, 'found\tDE:AD:BE:EF:00:01\tApple Keyboard\thid')
        got = wait_st(r, 10, 3)
        check('keyboard is offered as status 10 with its name',
              got and got[0] == 10 and found_name_of(got) == 'Apple Keyboard' and got[11] == 1,
              f'{got} {found_name_of(got)!r}')
        s = ask(r, 3)  # PAIR YES
        check('PAIR YES on the keyboard returns to listening (bonding starts)', s and s[0] == 1, str(s))
        check('pairing log after YES',
              'pair: pairing Apple Keyboard (DE:AD:BE:EF:00:01)' in r.log(), r.log()[-400:])
        check('discovery is stopped before Pair (Pi 3 BCM LE connect)',
              discovery(fd) == 'off' and 'pair: discovery off (pairing)' in r.log(),
              discovery(fd) + ' ' + r.log()[-400:])
        write_event(fd, 'found\t00:00:00:00:00:99\tOther Pad\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        time.sleep(0.4)
        s = ask(r, 0)
        check('no new offer and discovery stays off after YES (discovery_wanted cleared)',
              s and s[0] == 1 and discovery(fd) == 'off', f'{s} {discovery(fd)}')

        # Passkey flow still works after YES (status 6), then the device bonds.
        write_event(fd, 'passkey\t123456')
        got = wait_st(r, 6, 3)
        check('passkey after YES: status 6', got and got[0] == 6 and got[2] == (12 | 0x80) and got[3] == 3456, str(got))
        write_event(fd, 'paired\tDE:AD:BE:EF:00:01\tApple Keyboard')
        got = wait_st(r, 2, 3)
        check('keyboard bonds after YES + paired event: status 2', got == (2, 0, 0, 0), str(got))
        check('paired log for the keyboard',
              'pair: paired Apple Keyboard (DE:AD:BE:EF:00:01)' in r.log(), r.log()[-400:])
        e = ask(r, 1, 0)
        check('keyboard is in the paired list', e and e[1] == count0 + 1, str(e))
        names = [name_of(ask(r, 1, i)) for i in range(1, (e[1] if e else 0) + 1)]
        check('list contains Apple Keyboard', 'Apple Keyboard' in names, str(names))
        check('discovery off after a successful pair', discovery(fd) == 'off' and 'pair: discovery off' in r.log(), discovery(fd))

        # Already-bonded device: connect / report status 2, never offer status 10, keep the bond.
        s = ask(r, 0)
        check('new window after the keyboard is already bonded', s and s[0] == 1, str(s))
        check('discovery on after already-bonded window', wait_disc(fd), discovery(fd))
        write_event(fd, 'found\tDE:AD:BE:EF:00:01\tApple Keyboard\thid')
        got = wait_st(r, 2, 3)
        check('already-bonded keyboard is not offered as status 10; reports already paired',
              got == (2, 0, 0, 0) and 'pair: already paired Apple Keyboard (DE:AD:BE:EF:00:01), connecting' in r.log(),
              f'{got} log={r.log()[-500:]}')
        e = ask(r, 1, 0)
        names = [name_of(ask(r, 1, i)) for i in range(1, (e[1] if e else 0) + 1)]
        check('existing bond is still in the list after already-paired connect (not forgotten)',
              e and e[1] == count0 + 1 and 'Apple Keyboard' in names, f'{e} {names}')
        check('discovery off after already-paired report', discovery(fd) == 'off', discovery(fd))

        # Type filters: PAIR KEYS (keyboard|mouse) skips a pad; PAIR MOUSE accepts a mouse.
        # PAIR KEYS is an explicit window command: it clears sticky 2 and opens immediately.
        s = ask(r, 0, 3)  # open with KEYS filter
        check('PAIR KEYS opens a window', s and s[0] == 1, str(s))
        check('discovery on after PAIR KEYS', wait_disc(fd), discovery(fd))
        write_event(fd, 'found\t02:00:00:00:00:01\tNVIDIA SHIELD Remote\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        time.sleep(0.4)
        s = ask(r, 0)
        check('PAIR KEYS skips a generic HID pad/remote',
              s and s[0] == 1 and 'pair: skipped NVIDIA SHIELD Remote' in r.log(), str(s))
        write_event(fd, 'found\t00:11:22:33:44:55\tSome Phone\tclass=0x00000200,appearance=0x0040')
        time.sleep(0.4)
        s = ask(r, 0)
        check('phone by class/appearance is ignored',
              s and s[0] == 1 and 'pair: ignored Some Phone (00:11:22:33:44:55)' in r.log(), str(s))
        write_event(fd, 'found\t66:55:44:33:22:11\tMagic Mouse\tappearance=0x03C2,uuid=00001124-0000-1000-8000-00805f9b34fb')
        got = wait_st(r, 10, 3)
        check('mouse by appearance is offered under PAIR KEYS',
              got and got[0] == 10 and found_name_of(got) == 'Magic Mouse' and got[11] == 2,
              f'{got} {found_name_of(got)!r}')
        s = ask(r, 3)
        check('YES on the mouse returns to listening', s and s[0] == 1, str(s))
        write_event(fd, 'paired\t66:55:44:33:22:11\tMagic Mouse')
        got = wait_st(r, 2, 3)
        check('mouse bonds after YES', got == (2, 0, 0, 0), str(got))
    finally:
        r.stop()

    # Stop discovery before Pair; retry once on a transient ConnectionAttemptFailed.
    fd4 = tempfile.mkdtemp(prefix='avbpair-retry-')
    open(os.path.join(fd4, 'ready'), 'w').write('1\n')
    write_devs(fd4, [])
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd4, 'AVB_PAIR_WINDOW': '30'})
    try:
        s = ask(r, 0)
        check('retry window opens', s and s[0] == 1, str(s))
        check('retry window discovery on', wait_disc(fd4), discovery(fd4))
        nprobe = ready_probes(fd4)
        for _ in range(4):
            s = ask(r, 0)
        check('PAIR status polls while the window is open do not re-probe ready',
              s and s[0] == 1 and ready_probes(fd4) == nprobe,
              f's={s} probes {nprobe} -> {ready_probes(fd4)}')
        write_event(fd4, 'found\t02:00:00:00:00:01\tNVIDIA SHIELD Remote\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        got = wait_st(r, 10, 3)
        check('retry test: SHIELD offered as status 10',
              got and got[0] == 10 and found_name_of(got) == 'NVIDIA SHIELD Re', f'{got}')
        open(os.path.join(fd4, 'pair_error'), 'w').write('once:org.bluez.Error.ConnectionAttemptFailed\n')
        s = ask(r, 3)  # PAIR YES
        check('YES after a one-shot ConnectionAttemptFailed stays listening (retried)',
              s and s[0] == 1, str(s))
        check('retry log after transient pair error',
              'pair: pair failed (org.bluez.Error.ConnectionAttemptFailed)' in r.log()
              and 'pair: retry after org.bluez.Error.ConnectionAttemptFailed' in r.log()
              and 'pair: discovery off (pairing)' in r.log(),
              r.log()[-800:])
        check('discovery stays off after the retried Pair', discovery(fd4) == 'off', discovery(fd4))
        write_event(fd4, 'paired\t02:00:00:00:00:01\tNVIDIA SHIELD Remote')
        got = wait_st(r, 2, 3)
        check('SHIELD bonds after one transient retry + paired event',
              got == (2, 0, 0, 0), str(got))
    finally:
        r.stop()

    fd5 = tempfile.mkdtemp(prefix='avbpair-fail-')
    open(os.path.join(fd5, 'ready'), 'w').write('1\n')
    write_devs(fd5, [])
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd5, 'AVB_PAIR_WINDOW': '30'})
    try:
        s = ask(r, 0)
        check('hard-fail window opens', s and s[0] == 1, str(s))
        check('hard-fail discovery on', wait_disc(fd5), discovery(fd5))
        write_event(fd5, 'found\t02:00:00:00:00:01\tNVIDIA SHIELD Remote\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        got = wait_st(r, 10, 3)
        check('hard-fail test: SHIELD offered', got and got[0] == 10, str(got))
        # Permanent error: the file stays, so the retry fails too.
        open(os.path.join(fd5, 'pair_error'), 'w').write('org.bluez.Error.ConnectionAttemptFailed\n')
        s = ask(r, 3)
        check('YES with a lasting ConnectionAttemptFailed returns status 9 after one retry',
              s and s[0] == 9, str(s))
        log = r.log()
        check('hard-fail logs the retry then leaves status 9',
              log.count('pair: pair failed (org.bluez.Error.ConnectionAttemptFailed)') >= 2
              and 'pair: retry after org.bluez.Error.ConnectionAttemptFailed' in log
              and 'pair: discovery off (pairing)' in log,
              log[-800:])
        s = ask(r, 0)
        check('next PAIR consumes the sticky failed result', s == (9, 0, 0, 0), str(s))
        s = ask(r, 0)
        check('PAIR after a consumed failed result opens a new window', s and s[0] == 1, str(s))
    finally:
        r.stop()


    # Early status 2, sticky hold, and pair_cmd must not block on start/close work.
    fd6 = tempfile.mkdtemp(prefix='avbpair-early-')
    open(os.path.join(fd6, 'ready'), 'w').write('1\n')
    write_devs(fd6, [])
    r = Run(bin_, ['-W', '100', '-I', '3'],
            {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd6, 'AVB_PAIR_WINDOW': '30', 'AVB_PAIR_STICKY_HOLD': '8'})
    try:
        open(os.path.join(fd6, 'start_delay_ms'), 'w').write('1500\n')
        t0 = time.time()
        s = ask(r, 0)
        dt = time.time() - t0
        check('pair_cmd returns LISTENING immediately while start is delayed',
              s and s[0] == 1 and dt < 0.5, f's={s} dt={dt:.3f}')
        check('discovery is not on until the delayed start finishes',
              discovery(fd6) != 'on', discovery(fd6))
        check('discovery comes on after the start delay', wait_disc(fd6, 'on', 4), discovery(fd6))

        open(os.path.join(fd6, 'post_pair_delay_ms'), 'w').write('1500\n')
        write_event(fd6, 'paired\t02:00:00:00:00:01\tNVIDIA SHIELD Remote')
        t0 = time.time()
        seen = []
        got2 = None
        while time.time() - t0 < 1.2:
            s = ask(r, 0)
            seen.append(s[0] if s else None)
            if s and s[0] == 2:
                got2 = s
                break
            time.sleep(0.05)
        check('PAIR polls see status 2 during post-pair delay (before close finishes)',
              got2 == (2, 0, 0, 0) and (time.time() - t0) < 1.2,
              f'seen={seen} elapsed={time.time()-t0:.3f}')
        for i in range(3):
            s = ask(r, 0)
            check(f'sticky status 2 held on bare PAIR poll {i+1}', s == (2, 0, 0, 0), str(s))
        e = ask(r, 1, 0)
        check('PAIR 0 lists the new device and clears sticky 2', e and e[0] == 0 and e[1] == 1, str(e))
        s = ask(r, 0)
        check('bare PAIR after PAIR 0 opens a new window', s and s[0] == 1, str(s))
        check('discovery on for the window after PAIR 0', wait_disc(fd6), discovery(fd6))
        write_event(fd6, 'paired\t11:22:33:44:55:66\tOTHER')
        got = wait_st(r, 2, 3)
        check('second pair reports status 2', got == (2, 0, 0, 0), str(got))
        s = ask(r, 0, 3)  # PAIR KEYS
        check('PAIR KEYS during sticky 2 hold opens a new window', s and s[0] == 1, str(s))
        check('discovery on after explicit PAIR KEYS', wait_disc(fd6), discovery(fd6))
    finally:
        r.stop()

    # Device1.Pair success (fake pair_done) publishes status 2 without a "paired" event.
    fd7 = tempfile.mkdtemp(prefix='avbpair-done-')
    open(os.path.join(fd7, 'ready'), 'w').write('1\n')
    write_devs(fd7, [])
    r = Run(bin_, ['-W', '100', '-I', '3'],
            {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd7, 'AVB_PAIR_WINDOW': '30', 'AVB_PAIR_STICKY_HOLD': '8'})
    try:
        s = ask(r, 0)
        check('pair_done window opens', s and s[0] == 1, str(s))
        check('pair_done discovery on', wait_disc(fd7), discovery(fd7))
        write_event(fd7, 'found\t02:00:00:00:00:01\tNVIDIA SHIELD Remote\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        got = wait_st(r, 10, 3)
        check('pair_done test: SHIELD offered', got and got[0] == 10, str(got))
        s = ask(r, 3)  # YES
        check('pair_done test: YES returns listening', s and s[0] == 1, str(s))
        write_event(fd7, 'pair_done')
        got = wait_st(r, 2, 3)
        check('pair_done success publishes status 2', got == (2, 0, 0, 0), str(got))
        log = r.log()
        check('pair_done success is logged',
              'pair: Device1.Pair success' in log and 'via Device1.Pair' in log,
              log[-800:])
    finally:
        r.stop()

    fd7b = tempfile.mkdtemp(prefix='avbpair-exists-')
    open(os.path.join(fd7b, 'ready'), 'w').write('1\n')
    write_devs(fd7b, [])
    r = Run(bin_, ['-W', '100', '-I', '3'],
            {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd7b, 'AVB_PAIR_WINDOW': '30'})
    try:
        s = ask(r, 0)
        check('AlreadyExists window opens', s and s[0] == 1, str(s))
        check('AlreadyExists discovery on', wait_disc(fd7b), discovery(fd7b))
        write_event(fd7b, 'found\t02:00:00:00:00:01\tNVIDIA SHIELD Remote\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        got = wait_st(r, 10, 3)
        check('AlreadyExists test: SHIELD offered', got and got[0] == 10, str(got))
        s = ask(r, 3)
        check('AlreadyExists test: YES returns listening', s and s[0] == 1, str(s))
        write_event(fd7b, 'pair_done\tAlreadyExists')
        got = wait_st(r, 2, 3)
        check('Device1.Pair AlreadyExists publishes status 2', got == (2, 0, 0, 0), str(got))
        log = r.log()
        check('AlreadyExists is logged',
              'pair: Device1.Pair AlreadyExists' in log and 'via AlreadyExists' in log,
              log[-800:])
    finally:
        r.stop()

    # Joy/HID claim of the offered address publishes status 2 without pair_done or paired.
    fd8 = tempfile.mkdtemp(prefix='avbpair-hid-')
    open(os.path.join(fd8, 'ready'), 'w').write('1\n')
    write_devs(fd8, [])
    r = Run(bin_, ['-W', '100', '-I', '3'],
            {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd8, 'AVB_PAIR_WINDOW': '30', 'AVB_PAIR_STICKY_HOLD': '8'})
    try:
        s = ask(r, 0)
        check('hid-claim window opens', s and s[0] == 1, str(s))
        check('hid-claim discovery on', wait_disc(fd8), discovery(fd8))
        write_event(fd8, 'found\t02:00:00:00:00:01\tNVIDIA SHIELD Remote\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        got = wait_st(r, 10, 3)
        check('hid-claim test: SHIELD offered', got and got[0] == 10, str(got))
        s = ask(r, 3)
        check('hid-claim test: YES returns listening', s and s[0] == 1, str(s))
        write_event(fd8, 'hid\t02-00-00-00-00-01')  # hyphenated UNIQ-style
        got = wait_st(r, 2, 3)
        check('joy/HID claim of the offered address publishes status 2', got == (2, 0, 0, 0), str(got))
        log = r.log()
        check('hid claim match is logged',
              'pair: hid claim matches offered' in log and 'via hid claim' in log,
              log[-800:])
    finally:
        r.stop()

    # BASIC lines: PAIR answers FF + frame 2A
    fd2 = tempfile.mkdtemp(prefix='avbpairb-')
    open(os.path.join(fd2, 'ready'), 'w').write('1\n')
    write_devs(fd2, [('AA:AA:AA:AA:AA:AA', 'PAD', 0)])
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd2, 'AVB_PAIR_WINDOW': '60'})
    try:
        check('basic setup log', r.wait_log('pair: fake backend'))
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        r.w(b'PAIR 0\r'); rep = r.read(1.0)
        check('BASIC PAIR 0: FF + frame 2A 0 1 0 0',
              rep == b'\xff' + frame(0x2A, *struct.pack('>hhhh', 0, 1, 0, 0)), rep.hex())
        r.w(b'PAIR\r'); rep = r.read(1.0)
        check('BASIC PAIR: FF + listening (status 1, 60 s)',
              rep == b'\xff' + frame(0x2A, *struct.pack('>hhhh', 1, 60, 0, 0)), rep.hex())
        with open(os.path.join(fd2, 'event'), 'w') as f:
            f.write('needpin\n')
        t0 = time.time(); got = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            r.w(b'PAIR\r'); rep = r.read(1.0)
            if len(rep) >= 12 and rep[0] == 0xff and rep[3] == 0x2A:
                st = struct.unpack('>hhhh', rep[4:12])
                if st[0] == 8:
                    got = st; break
        check('BASIC PAIR shows status 8 for a host PIN', got and got[0] == 8, str(got))
        r.w(b'PAIR PIN 0000\r'); rep = r.read(1.0)
        st = struct.unpack('>hhhh', rep[4:12]) if len(rep) >= 12 else None
        check('BASIC PAIR PIN 0000: back to listening', st and st[0] == 1, str(st) + ' ' + rep.hex())
        # Consume this window by failing it so PAIR KEYS can open a fresh one? Still listening.
        # Status 8 answered; still in the window. Let a found event surface as status 10.
        write_event(fd2, 'found\tDE:AD:BE:EF:00:01\tApple Keyboard\thid')
        t0 = time.time(); got = None; raw = None
        while time.time() - t0 < 3:
            time.sleep(0.15)
            r.w(b'PAIR\r'); rep = r.read(1.0)
            if len(rep) >= 4 and rep[0] == 0xff and len(rep) >= 8 and rep[3] == 0x2A:
                n = rep[2] if False else rep[5] if False else rep[1]
                # frame is FF + 7E LEN 2A ... ; rep[0]=FF, rep[1]=7E, rep[2]=len, rep[3]=cmd
                if len(rep) >= 8 and rep[1] == 0x7E and rep[3] == 0x2A:
                    body = struct.unpack('>' + 'h' * (rep[2] // 2), rep[4:4+rep[2]]) if len(rep) >= 4 + rep[2] else None
                    if body and body[0] == 10:
                        got = body; raw = rep; break
        check('BASIC PAIR shows status 10 and the found name',
              got and got[0] == 10 and found_name_of(got) == 'Apple Keyboard',
              f'{got} {found_name_of(got) if got else ""} {raw.hex() if raw else ""}')
        r.w(b'PAIR NO\r'); rep = r.read(1.0)
        st = struct.unpack('>hhhh', rep[4:12]) if len(rep) >= 12 else None
        check('BASIC PAIR NO on status 10: back to listening', st and st[0] == 1, str(st) + ' ' + rep.hex())
        r.w(b'PAIR KEYS\r'); rep = r.read(1.0)
        # window already open: only reports (still listening, or 10 if something else appeared)
        st = struct.unpack('>hhhh', rep[4:12]) if len(rep) >= 12 else None
        check('BASIC PAIR KEYS while the window is open only reports',
              st and st[0] in (1, 10), str(st) + ' ' + rep.hex())
        r.w(b'RESET\r')
        check('RESET -> AUTO', r.wait_log('link: AUTO (RESET)'))
        check('RESET closes the PAIR window (no unpair)',
              r.wait_log('pair: RESET, closing window'))
        check('discovery off after RESET', wait_disc(fd2, 'off'), discovery(fd2))
        check('paired list is still there after RESET',
              open(os.path.join(fd2, 'devices')).read().find('PAD') >= 0)
    finally:
        r.stop()

    # FOUND name: wait for a real Name instead of offering the MAC / hyphenated address.
    fd3 = tempfile.mkdtemp(prefix='avbpair-name-')
    open(os.path.join(fd3, 'ready'), 'w').write('1\n')
    write_devs(fd3, [])
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd3, 'AVB_PAIR_WINDOW': '8'})
    try:
        s = ask(r, 0)
        check('name-wait window opens', s and s[0] == 1, str(s))
        check('name-wait discovery on', wait_disc(fd3), discovery(fd3))
        write_event(fd3, 'found\t02:00:00:00:00:01\t02-00-00-00-00-01\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        time.sleep(0.5)
        s = ask(r, 0)
        check('hyphenated MAC is not offered immediately (still listening)',
              s and s[0] == 1, str(s) + ' ' + found_name_of(s))
        write_event(fd3, 'found\t02:00:00:00:00:01\tNVIDIA SHIELD Remote\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        got = wait_st(r, 10, 3)
        check('later Name is offered as status 10, not the address',
              got and got[0] == 10 and found_name_of(got) == 'NVIDIA SHIELD Re',
              f'{got} {found_name_of(got)!r}')
        s = ask(r, 4)  # PAIR NO, consume this offer
        check('name-wait: PAIR NO returns to listening', s and s[0] == 1, str(s))
        write_event(fd3, 'found\t11:22:33:44:55:66\t\tappearance=0x0180,uuid=00001812-0000-1000-8000-00805f9b34fb')
        time.sleep(0.4)
        s = ask(r, 0)
        check('empty name is not offered immediately', s and s[0] == 1, str(s))
        got = wait_st(r, 10, 3)
        check('after 1 s Name wait, offer falls back to the address',
              got and got[0] == 10 and found_name_of(got) == '11:22:33:44:55:6',
              f'{got} {found_name_of(got)!r}')
    finally:
        r.stop()

    print('ALL PASS' if not FAILS else f'FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
    tests(ap.parse_args().bin)
