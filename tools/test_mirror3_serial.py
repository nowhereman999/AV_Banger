#!/usr/bin/env python3
"""Exercise CoCo 3 mirror startup on an isolated Linux PTY with silent audio."""
# GPL-2.0-or-later
import argparse
import tempfile
import termios
import time
from test_basic_daemon import Run, frame


def check(binary):
    with tempfile.TemporaryDirectory() as tmp:
        env = dict(AVB_LINK115200='1', AVB_SERIAL_BREAKS='lossy', AVB_PAIR_FAKE=tmp,
                   AVB_HID='off', AVB_JOY='off', AVB_TTS='off', COCOMIXER_TEST_MCS7715='1')
        r = Run(binary, ['-U','off','-H','off','-a','off','-v','off'], env)

        def ask(cmd, *data):
            r.wp(frame(cmd, *data))
            return r.read(.4)

        def fast(mirror=False):
            if mirror:
                assert ask(0x33,0) == frame(0x33,0,0,1,96)
                for _ in range(32):
                    assert ask(0x33,3) == frame(0x2c,0,1,0xc2,0,0x51)
            else:
                assert ask(13)[:3] == bytes.fromhex('7e020d')
            assert ask(0x2c,1,0xc2,0,2,0x17,0x51) == frame(0x2c,0,1,0xc2,0,0x51)
            assert r.wait_speed(termios.B115200)
            assert ask(0x2d,0x51,0xae) == frame(0x2d,0,1,0xc2,0)

        try:
            fast(mirror=True)
            # No renderer attached, still require protection after a valid enable.
            assert ask(0x34,0,1) == frame(0x34,3)
            assert r.wait_log('CoCo3 mirror session requires framed commands')
            assert ask(0x34,0,0)[:3] == bytes.fromhex('7e0134')
            r.wp(bytes.fromhex('00 e0 fc 00 1c fc 81 01 01'))
            time.sleep(.1)
            assert r.voices() == 0
            assert ask(11,42) == frame(11,42)
            r.wp(frame(0x81,1))
            time.sleep(.1)
            assert r.voices() > 0
            r.wp(frame(0x8a))
            time.sleep(.1)
            assert r.voices() == 0
            assert ask(0x33,4) == frame(0x33,0)
            assert r.wait_speed(termios.B38400)
            fast()
            r.wp(bytes([0x81]))
            time.sleep(.1)
            assert r.voices() > 0
            print('PASS CoCo 3 mirror noise, framed audio, exit and compact game audio')
        except Exception:
            print(r.log()[-1200:])
            raise
        finally:
            r.stop()


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--bin', default='./avbangerd')
    check(parser.parse_args().bin)
