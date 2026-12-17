#!/usr/bin/env python3
"""Replay MCS7715 startup traces on a private PTY. GPL-2.0-or-later."""
import argparse
import tempfile
import termios
import time
from test_basic_daemon import Run, frame

BURST = bytes.fromhex("e0 fc 00 1c fc")


def check(binary, mos, breaks):
    with tempfile.TemporaryDirectory() as tmp:
        env = dict(AVB_LINK115200='1', AVB_SERIAL_BREAKS=breaks, AVB_PAIR_FAKE=tmp,
                   AVB_HID='off', AVB_JOY='off', AVB_TTS='off')
        if mos:
            env['COCOMIXER_TEST_MCS7715'] = '1'
        r = Run(binary, ['-U','off','-H','off','-a','off','-v','off'], env)

        def ask(cmd, *data):
            r.wp(frame(cmd, *data))
            return r.read(.4)

        def fast():
            assert r.speed() == termios.B38400
            assert ask(13)[:3] == bytes.fromhex('7e 02 0d')
            assert ask(0x2c,1,0xc2,0,2,0x17,0x53) == frame(0x2c,0,1,0xc2,0,0x53)
            assert r.wait_speed(termios.B115200)
            assert ask(0x2d,0x53,0xac) == frame(0x2d,0,1,0xc2,0)

        def wake(delay=.160):
            time.sleep(.06)
            r.w(b'\0')
            time.sleep(delay)

        def ping():
            assert r.speed() == termios.B115200
            assert ask(11, 42) == frame(11, 42)

        try:
            version = ask(1)
            assert version[:3] == b'\x7e\x04\x01'
            fast()
            if not mos or breaks == 'exact':
                wake()
                r.w(BURST)
                assert not r.read(.08) and r.speed() == termios.B115200
                return
            for parts in ([BURST], [BURST[:1], BURST[1:4], BURST[4:]], [bytes([x]) for x in BURST]):
                wake()
                for part in parts:
                    r.w(part)
                    time.sleep(.0005)
                reply = r.read(.2)
                assert reply == version, reply.hex()
                fast()
            time.sleep(5.5)
            ping()
            packet = frame(11, 0, *BURST, 255, 0, 0)
            r.wp(packet[:3])
            wake()
            r.wp(packet[4:])
            assert r.read(.3) == packet
            r.w(b'\x2a')
            wake()
            r.w(BURST)
            time.sleep(.03)
            r.w(b'\xf5')
            ping()
            wake()
            r.w(BURST[:2])
            time.sleep(.03)
            ping()
            wake()
            r.w(BURST[:2])
            r.w(b'\x81')
            ping()
            for delay, tail in ((.02,b''), (.16,b'\x00\x00'), (.27,b'')):
                wake(delay)
                r.w(BURST + tail)
                time.sleep(.03)
                assert r.speed() == termios.B115200
                time.sleep(.21)
                ping()
            r.w(b'\xff\0\0')
            assert r.wait_speed(termios.B38400)
            assert ask(1) == version
            fast()
            # A game can stop all audio without exiting. Only a valid
            # LINK exit releases the port for the next Disk BASIC program.
            stop = bytes.fromhex('05 00 0a')
            r.w(stop + b'\0')
            time.sleep(.25)
            ping()
            r.w(stop + bytes.fromhex('7e 01 33 04 c8'))
            assert r.read(.3) == frame(0x33,0)
            assert r.wait_speed(termios.B38400)
            r.w(b'\0')  # trailing unmarked BREAK from legacy wake routine
            time.sleep(.35)
            for _ in range(3):
                r.w(b'\xff\0\0')
                time.sleep(.004)
            assert r.wait_log('link: BASIC 600')
            r.w(b'ASIC MODE\r')
            assert r.wait_log('link: BASIC MODE at 600')
            assert r.log().count("MCS7715 recovered") == 3
        except Exception:
            print(r.log()[-1400:])
            raise
        finally:
            r.stop()


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--bin', default='./avbangerd')
    args = parser.parse_args()
    for device, policy in [(True,'lossy'), (True,'exact'), (False,'lossy')]:
        check(args.bin, device, policy)
        print('PASS MCS7715', device, policy)
