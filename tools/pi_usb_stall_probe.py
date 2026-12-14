#!/usr/bin/python3
"""Pi bench only. Run as root with the CoCo off. Never packaged on user images."""
import argparse
import ctypes
import errno
import fcntl
import runpy
import struct
import subprocess

w = runpy.run_path('/usr/local/libexec/avb-usb-watch')


def control(fd, ep, read):
    word = ctypes.c_ushort()
    fields = (0x82, 0, 0, ep, 2, 500, ctypes.addressof(word)) if read else (2, 3, 0, ep, 0, 500, 0)
    msg = struct.pack('@BBHHHIP', *fields)
    fcntl.ioctl(fd, 0xc0005500 | (len(msg) << 16), msg)
    return word.value & 1


def probe(t):
    def inject(fd, ep):
        try:
            before = control(fd, ep, True)
            control(fd, ep, False)  # SET_FEATURE(ENDPOINT_HALT)
            halted = control(fd, ep, True)
            data = ctypes.create_string_buffer(64)
            msg = struct.pack('@IIIP', ep, 64, 250, ctypes.addressof(data))
            error = 0
            try:
                fcntl.ioctl(fd, 0xc0005502 | (len(msg) << 16), msg)
            except OSError as exc:
                error = exc.errno
            observed = w['events'](mon, ring, t)
            print('initial', before, 'halted', halted, 'bulk errno', error, 'usbmon EPIPE', observed)
        finally:
            w['clear'](fd, ep)
            after = control(fd, ep, True)
            print('after CLEAR_HALT', after)
        if (before, halted, error, observed, after) != (0, 1, errno.EPIPE, True, 0):
            raise RuntimeError('Incomplete endpoint stall evidence')

    # Linux needs exclusive ownership to induce a halt. Exercise the production
    # handler with injection inside the claim, before its normal clear operation.
    with w['monitor'](t.bus) as (mon, ring):
        w['recover'].__globals__['clear'] = inject
        w['handle'](t, w['Guard']())
    new = w['target']()
    if not new or new._replace(tty=t.tty) != t:
        raise RuntimeError('Same daemon did not reopen adapter')
    print('PASS', new)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--coco-off', action='store_true', required=True)
    parser.add_argument('driver', choices=('mos7720', 'pl2303'))
    args = parser.parse_args()
    unit = 'avb-usb-watch.service'
    subprocess.run(['systemctl', 'is-active', '--quiet', unit], check=True)
    with w['defer_stop']():
        try:
            subprocess.run(['systemctl', 'stop', unit], check=True)
            active = w['target']()
            if not active or active.driver != args.driver:
                raise RuntimeError('Expected adapter is not active')
            print(active)
            probe(active)
        finally:
            subprocess.run(['systemctl', 'start', unit], check=True)
