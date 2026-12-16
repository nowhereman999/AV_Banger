"""Exercise first boot and upgrades without touching host device state."""
import hashlib
from pathlib import Path
import runpy
import tempfile
import unittest
from unittest.mock import patch

api = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'deploy/image/files/avb-update'))
radio = api['onboard_radios']
alsa = api['alsa_restore']


class Hardware(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / 'etc/avb-update').mkdir(parents=True)
        self.state = self.root / 'var/lib/systemd/rfkill' / 'platform-soc-amba-fe201000.serial:bluetooth'
        self.pi3 = self.state.with_name('platform-soc-amba-3f201000.serial:bluetooth')
        self.state.parent.mkdir(parents=True)

    def device(self, index, kind, hard='0', uart='fe201000.serial'):
        d = self.root / 'sys/devices/platform/soc' / uart / str(index)
        d.mkdir(parents=True)
        rf = self.root / 'sys/class/rfkill'
        rf.mkdir(parents=True, exist_ok=True)
        (rf / f'rfkill{index}').symlink_to(d)
        for key, value in [('type', kind), ('hard', hard), ('soft', '1')]:
            (d / key).write_text(value)
        return d / 'soft'

    def test_seed(self):
        radio(self.root, building=True)
        self.assertEqual(self.pi3.read_bytes(), b'0\n')
        self.assertEqual(self.state.read_bytes(), b'0\n')

    def test_clean_build_does_not_touch_host_radios(self):
        self.pi3.write_text('1')
        bt = self.device(3, 'bluetooth', uart='3f201000.serial')
        radio(self.root, building=True)
        self.assertEqual(self.pi3.read_bytes(), b'0\n')
        self.assertEqual(bt.read_text(), '1')

    def test_pi3_upgrade_with_existing_pi4_marker(self):
        (self.root / 'etc/avb-update/pi4-radio-initialized').write_text('1')
        self.pi3.write_text('1')
        pi4 = self.device(0, 'bluetooth')
        wifi = self.device(1, 'wlan', uart='3f201000.serial')
        other = self.device(2, 'bluetooth', uart='3f201000.serial-extra')
        marker = self.root / 'etc/avb-update/pi3-radio-initialized'
        radio(self.root)
        self.assertFalse(marker.exists())
        bt = self.device(3, 'bluetooth', hard='1', uart='3f201000.serial')
        radio(self.root)
        self.assertFalse(marker.exists())
        bt.with_name('hard').write_text('0')
        radio(self.root)
        self.assertEqual(bt.read_text().strip(), '0')
        self.assertTrue(marker.exists())
        for device in (pi4, wifi, other):
            self.assertEqual(device.read_text(), '1')
        bt.write_text('1')
        radio(self.root)
        self.assertEqual(bt.read_text(), '1')

    def test_pi3_fresh_respects_later_block(self):
        radio(self.root, building=True)
        self.pi3.write_text('1')
        bt = self.device(0, 'bluetooth', uart='3f201000.serial')
        radio(self.root)
        self.assertEqual(bt.read_text(), '1')
        self.assertEqual(self.pi3.read_text(), '1')

    def test_migrate_once(self):
        self.state.write_text('1')
        wifi = self.device(0, 'wlan')
        radio(self.root)
        bt = self.device(1, 'bluetooth', '1')
        radio(self.root)
        self.assertEqual(bt.read_text(), '1')
        bt.with_name('hard').write_text('0')
        radio(self.root)
        self.assertEqual(bt.read_text().strip(), '0')
        self.assertEqual(wifi.read_text(), '1')
        bt.write_text('1')
        radio(self.root)
        self.assertEqual(bt.read_text(), '1')

    def test_remote_install(self):
        directory = self.root / 'etc/udev/rules.d'
        directory.mkdir(parents=True)
        before, after = sorted(api['REMOTE_RULES'])
        self.assertLess(before, '70-power-switch.rules')
        self.assertGreater(after, '70-power-switch.rules')
        api['remote_power'](self.root)
        first = (directory / before).read_text()
        for guard in ('ENV{ID_BUS}=="bluetooth"', 'ENV{ID_INPUT_KEYBOARD}!="1"',
                      'ATTRS{name}==i"*remote*"', 'ENV{ID_INPUT_KEY}=""'):
            self.assertIn(guard, first)
        self.assertIn('ENV{ID_INPUT_KEY}="1"', (directory / after).read_text())
        inode = (directory / after).stat().st_ino
        api['remote_power'](self.root)
        self.assertEqual(inode, (directory / after).stat().st_ino)

    def test_remote_preserves_local_override(self):
        directory = self.root / 'etc/udev/rules.d'
        directory.mkdir(parents=True)
        before, after = sorted(api['REMOTE_RULES'])
        (directory / after).symlink_to('/dev/null')
        api['remote_power'](self.root)
        self.assertFalse((directory / before).exists())
        self.assertTrue((directory / after).is_symlink())

    def test_alsa(self):
        vendor = self.root / 'usr/lib/udev/rules.d' / api['ALSA_RULE']
        local = self.root / 'etc/udev/rules.d' / api['ALSA_RULE']
        for path in (vendor, local):
            path.parent.mkdir(parents=True)
        bad = b'LABEL="alsa_restore_go"\nTEST'
        fixed = bad.replace(b'_go', b'_std')
        vendor.write_bytes(bad)
        with patch.dict(alsa.__globals__, ALSA_BAD=hashlib.sha256(bad).hexdigest(),
                        ALSA_FIXED=hashlib.sha256(fixed).hexdigest()):
            alsa(self.root)
            self.assertEqual(local.read_bytes(), fixed)
            self.assertEqual(vendor.read_bytes(), bad)
            vendor.write_bytes(fixed)
            alsa(self.root)
            self.assertFalse(local.exists())
            local.write_bytes(b'custom')
            vendor.write_bytes(bad)
            alsa(self.root)
            self.assertEqual(local.read_bytes(), b'custom')


if __name__ == '__main__':
    unittest.main()
