"""No hardware required. Exercise the USB monitor and recovery boundaries."""
import errno
from pathlib import Path
import runpy
import struct
import tempfile
import unittest
from unittest.mock import Mock, patch

FILES = Path(__file__).resolve().parents[2] / 'deploy/image/files'
w = runpy.run_path(str(FILES / 'avb-usb-watch'))
start = runpy.run_path(str(FILES / 'avb-update'))['start_usb_watch']
t = w['Target']('1981', 'ttyUSB1', '1-1.3.3:1.0', 'mos7720', 1, 8, 0x83)


class Tests(unittest.TestCase):
    def test_only_active_bulk_in_epipe(self):
        # Independent Linux usbmon layout, including timestamp & setup flags.
        raw = bytearray(64)
        raw[8:14] = bytes([ord('C'), 3, 0x83, 8, 1, 0])
        struct.pack_into('=i', raw, 28, -errno.EPIPE)
        self.assertTrue(w['stalled'](raw, 0, t))
        for offset, value in [(8, ord('S')), (9, 1), (10, 0x81), (10, 0x03),
                              (11, 9), (12, 2), (28, 0), (28, -errno.ENOENT),
                              (28, -errno.ESHUTDOWN), (28, -errno.ECONNRESET)]:
            changed = raw.copy()
            struct.pack_into('=i' if offset == 28 else '=B', changed, offset, value)
            self.assertFalse(w['stalled'](changed, 0, t), (offset, value))

    def test_monitor_dispatch(self):
        import ctypes
        # Idle, an unrelated completion, then the active adapter's EPIPE.
        for driver in ('pl2303', 'mos7720'):
            active = t._replace(driver=driver)
            ring = bytearray(64)
            raw = w['HEADER']
            calls = []
            def ioctl(fd, op, arg):
                if op == w['MFETCH']:
                    ptr, _, _ = w['FETCH'].unpack(arg)
                    ctypes.c_uint32.from_address(ptr).value = 0
                    raw.pack_into(ring, 0, b'C', 3, active.ep, active.dev, active.bus,
                                  [0, -errno.ENOENT, -errno.EPIPE][len(calls)])
                    calls.append(op)
                    return w['FETCH'].pack(ptr, 1, 0)
                self.assertEqual((op, arg), (0x9208, 1))
            class Finished(Exception):
                pass
            from contextlib import nullcontext
            handle = Mock(side_effect=Finished)
            with patch('fcntl.ioctl', ioctl), patch('time.sleep'), patch.dict(
                    w['main'].__globals__, target=lambda: active,
                    monitor=lambda bus: nullcontext((12, ring)), handle=handle):
                with self.assertRaises(Finished):
                    w['main']()
            self.assertEqual(len(calls), 3)
            handle.assert_called_once()
            self.assertEqual(handle.call_args.args[0], active)

    def test_cooldown_and_rolling_limit(self):
        guard = w['Guard']()
        for n in range(5):
            self.assertTrue(guard.allow(n * 2))
            self.assertFalse(guard.allow(n * 2 + 1))
        self.assertFalse(guard.allow(59.9))
        self.assertTrue(guard.allow(60))

    def test_unplug_reports_epipe_before_disconnect(self):
        guard = w['Guard']()
        recover = Mock()
        with patch('time.sleep') as delay, patch.dict(
                w['handle'].__globals__, target=lambda: None, recover=recover):
            w['handle'](t, guard)
            delay.assert_called_once_with(.35)
            recover.assert_not_called()
            self.assertFalse(guard.times)

    def test_revalidate_before_claim(self):
        with patch('builtins.open'), patch('fcntl.ioctl') as ctrl, patch.dict(
                w['recover'].__globals__, target=lambda: t._replace(dev=11)):
            self.assertFalse(w['recover'](t))
            ctrl.assert_not_called()

    def test_rebind_even_when_clear_fails(self):
        with patch('builtins.open'), patch('fcntl.ioctl') as ctrl, patch.dict(
                w['recover'].__globals__, {'target': lambda: t, 'clear': Mock(side_effect=OSError)}):
            with self.assertRaises(OSError):
                w['recover'](t)
            self.assertEqual([c.args[1] & 255 for c in ctrl.call_args_list], [27, 16, 18])

    def test_upgrade(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            runner = Mock()
            unit = 'avb-usb-watch.service'
            src = root / 'usr/local/libexec/avb-usb-watch-unit'
            src.parent.mkdir(parents=True)
            src.write_bytes((FILES / unit).read_bytes())
            dst = root / 'run/systemd/system' / unit
            dst.parent.mkdir(parents=True)
            start(root, runner)
            self.assertEqual(dst.read_bytes(), src.read_bytes())
            self.assertIn('--no-block', runner.call_args.args[0])
            dst.unlink()
            native = root / 'etc/systemd/system' / unit
            native.parent.mkdir(parents=True)
            native.touch()
            start(root, runner)
            self.assertFalse(dst.exists())


if __name__ == '__main__':
    unittest.main()
