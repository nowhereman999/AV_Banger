#!/usr/bin/env python3
"""Unit tests for CoCo BASIC POWEROFF NOW / REBOOT NOW; GPL-2.0-or-later."""
import ctypes as C
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import test_fastprint3 as fp3

AVBT_BAD = 4
AVBT_POWEROFF = 512
AVBT_REBOOT = 1024
F1_FASTPRINT = 0x33


def test_parser(lib):
    lib.avbtext_parse.argtypes = [
        C.c_char_p, C.POINTER(C.c_uint8), C.c_uint,
        C.POINTER(C.c_uint), C.POINTER(C.c_uint),
    ]

    def parse(s: str):
        out = (C.c_uint8 * 256)()
        n = C.c_uint()
        fl = C.c_uint()
        c = lib.avbtext_parse(s.encode(), out, 256, C.byref(n), C.byref(fl))
        return c, bytes(out[:n.value]), fl.value

    for line, want in [
        ('POWEROFF NOW', AVBT_POWEROFF),
        ('poweroff now', AVBT_POWEROFF),
        ('  POWEROFF   NOW  ', AVBT_POWEROFF),
        ('\tPowerOff\tNow\t', AVBT_POWEROFF),
        ('REBOOT NOW', AVBT_REBOOT),
        ('reboot now', AVBT_REBOOT),
        ('  REBOOT   NOW  ', AVBT_REBOOT),
        ('\tReboot\tNow\t', AVBT_REBOOT),
    ]:
        c, out, fl = parse(line)
        assert c == 1 and out == b'' and fl == want, (line, c, out, fl)

    for bad in [
        'POWEROFF',
        'REBOOT',
        'POWEROFFNOW',
        'REBOOTNOW',
        'POWEROFF NOW!',
        'POWEROFF NOW EXTRA',
        'REBOOT NOW 1',
        'STOP:POWEROFF NOW',
        'POWEROFF NOW:STOP',
        'MUSIC 1:REBOOT NOW',
        'POWEROFF LATER',
        'SHUTDOWN NOW',
        'OWEROFF NOW',
        'EBOOT NOW',
    ]:
        c, out, fl = parse(bad)
        assert not (fl & (AVBT_POWEROFF | AVBT_REBOOT)), (bad, fl)
        assert fl & AVBT_BAD, (bad, fl)


def test_fast_print_ack(lib):
    HOOK = C.CFUNCTYPE(C.c_int, C.c_int)
    lib.proto1_power_hook.argtypes = [HOOK]

    calls = []
    allow = [False]

    def on_power(reboot: int) -> int:
        if not allow[0]:
            return 0
        calls.append(reboot)
        return 1

    cb = HOOK(on_power)
    lib.proto1_power_hook(cb)
    lib.test_init()

    def send_line(seq: int, text: str) -> bytes:
        return fp3.feed(lib, fp3.frame(F1_FASTPRINT, bytes([1, seq]) + text.encode()))

    # Disabled: MIRROR fast PRINT returns status 3 (unsupported), hook does not trigger.
    allow[0] = False
    rep = send_line(1, 'POWEROFF NOW')
    assert len(rep) >= 6 and rep[2] == F1_FASTPRINT and rep[3] == 3 and rep[4] == 1, rep.hex()
    assert calls == []

    # Enabled: bare POWEROFF rejected with status 2 (bad syntax).
    allow[0] = True
    rep = send_line(2, 'POWEROFF')
    assert len(rep) >= 6 and rep[3] == 2 and rep[4] == 2, rep.hex()
    assert calls == []

    # Enabled: bare REBOOT rejected with status 2 (bad syntax).
    rep = send_line(3, 'REBOOT')
    assert len(rep) >= 6 and rep[3] == 2 and rep[4] == 3, rep.hex()
    assert calls == []

    # Enabled: POWEROFF NOW sends status 0 ACK and requests poweroff (0).
    rep = send_line(4, 'POWEROFF NOW')
    assert len(rep) >= 6 and rep[3] == 0 and rep[4] == 4, rep.hex()
    assert calls == [0]

    # Duplicate retry with same seq replays status 0 ACK without re-calling hook.
    rep = send_line(4, 'POWEROFF NOW')
    assert len(rep) >= 6 and rep[3] == 0 and rep[4] == 4, rep.hex()
    assert calls == [0]

    # Enabled: REBOOT NOW sends status 0 ACK and requests reboot (1).
    rep = send_line(5, 'REBOOT NOW')
    assert len(rep) >= 6 and rep[3] == 0 and rep[4] == 5, rep.hex()
    assert calls == [0, 1]


def test_image_helper_and_sudoers():
    helper = ROOT / 'deploy/image/files/avb-power'
    sudoers = ROOT / 'deploy/image/files/avb-power.sudoers'
    launch = ROOT / 'deploy/image/files/avb-launch'
    build_root = ROOT / 'deploy/image/build-root.sh'

    htext = helper.read_text()
    assert 'sync; exec /usr/bin/systemctl poweroff' in htext
    assert 'sync; exec /usr/bin/systemctl reboot' in htext
    assert '[[ $EUID == 0 ]]' in htext
    assert '[[ $# == 1 ]]' in htext
    # Non-root invocation must fail cleanly.
    r = subprocess.run(['bash', str(helper), 'poweroff'], capture_output=True, text=True)
    assert r.returncode == 1

    stext = sudoers.read_text()
    lines = [l.strip() for l in stext.splitlines() if l.strip() and not l.strip().startswith('#')]
    assert lines == [
        'avb ALL=(root) NOPASSWD: /usr/local/sbin/avb-power poweroff, /usr/local/sbin/avb-power reboot'
    ], lines

    assert 'AVB_ALLOW_POWER' in launch.read_text()
    btext = build_root.read_text()
    assert 'install -m755 "$runtime/avb-power" /usr/local/sbin/' in btext
    assert 'install -m440 "$runtime/avb-power.sudoers" /etc/sudoers.d/avb-power' in btext
    assert 'visudo -cf /etc/sudoers.d/avb-power' in btext


def main():
    with tempfile.TemporaryDirectory(prefix='avb-power-test-') as td:
        lib = fp3.build_lib(Path(td) / 'fp3')
        test_parser(lib)
        test_fast_print_ack(lib)
        test_image_helper_and_sudoers()
    print('PASS: all power control parser, fast-print, helper, and image recipe checks')


if __name__ == '__main__':
    main()
