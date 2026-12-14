#!/usr/bin/env python3
"""Unit tests for avb-update and make_update.py; GPL-2.0-or-later."""
from __future__ import annotations

import io
import runpy
from unittest.mock import patch
import json
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/image'))
import make_update  # noqa: E402

AVB_UPDATE = ROOT / 'deploy/image/files/avb-update'


def run_updater(args: list[str], root: Path, sbdata: Path, mounts: Path | None = None) -> subprocess.CompletedProcess:
    cmd = [
        sys.executable, str(AVB_UPDATE),
        '--root', str(root),
        '--sbdata', str(sbdata),
        '--allow-arch', '--skip-ldd',
    ]
    if mounts is not None:
        cmd += ['--mounts', str(mounts)]
    cmd += args
    return subprocess.run(cmd, capture_output=True, text=True)


class UpdaterTests(unittest.TestCase):
    def make_fake_inputs(self, td: Path) -> tuple[Path, Path, Path]:
        avbangerd = td / 'new-avbangerd'
        avbvideo = td / 'new-avbvideo'
        avbangerd.write_bytes(b'NEW-AVBANGERD-V2 [AVB-ymfm-1]')
        avbvideo.write_bytes(b'NEW-AVBVIDEO-V2')
        disks = td / 'disks-in'
        disks.mkdir()
        for name in ('AVBMIR3.DSK', 'M2R64.DSK', 'M2R32.DSK', 'M2R16.DSK', 'M1R64.DSK', 'M1R32.DSK', 'M1R16.DSK'):
            (disks / name).write_bytes(f'DISK-{name}'.encode())
        return avbangerd, avbvideo, disks

    def test_exclude_legacy_audio(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp)/'daemon'
            for data in [b'legacy', b'[AVB-ymfm-1] SndEmu_Start']:
                src.write_bytes(data)
                with self.assertRaisesRegex(ValueError, 'ymfm'):
                    make_update.build_update(out=Path(tmp)/'pkg.tar.gz', version='test', avbangerd=src)

    def test_staged_daemon_uses_installed_private_library_only(self):
        check = runpy.run_path(str(AVB_UPDATE))['check_binary_deps']
        manifest = {'files': [dict(dest='/opt/avbanger/' + name, src=name)
                              for name in ('avbangerd', 'avbvideo')]}
        with patch('shutil.which', return_value='/usr/bin/ldd'), patch('subprocess.run') as run:
            run.return_value = subprocess.CompletedProcess([], 0, 'ok', '')
            check(Path('/stage'), manifest, False, Path('/system'))
            self.assertEqual(run.call_args_list[0].kwargs['env']['LD_LIBRARY_PATH'],
                             '/system/opt/avbanger/deps/fluidsynth/lib')
            self.assertNotIn('LD_LIBRARY_PATH', run.call_args_list[1].kwargs['env'])
            run.return_value = subprocess.CompletedProcess([], 0, 'libfluidsynth.so.3 => not found', '')
            with self.assertRaisesRegex(ValueError, 'Missing shared library'):
                check(Path('/stage'), manifest, False, Path('/system'))

    def test_cumulative_requires_complete_inputs(self):
        with tempfile.TemporaryDirectory() as td:
            with self.assertRaisesRegex(ValueError, 'requires both binaries'):
                make_update.build_update(out=Path(td)/'out.gz', version='rc9', cumulative=True)
        with self.assertRaisesRegex(ValueError, 'FluidSynth fallback'):
            make_update.cumulative_daemon(b'not an ARM64 release daemon')

    def test_post_install_seeds_once_and_never_reapplies(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data = root / 'sbdata'
            data.mkdir()
            archive = data / 'avbanger-update.tar.gz'
            archive.write_bytes(b'still being processed by previous updater')
            seed = root / 'usr/local/libexec/avb-meteor-seed'
            seed.parent.mkdir(parents=True)
            with zipfile.ZipFile(seed, 'w') as z:
                z.writestr('video/042/title.png', b'original')
            dest = data / 'video/042/title.png'
            for expected in (b'original', b'custom'):
                result = run_updater(['--post-install'], root, data)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(dest.read_bytes(), expected)
                dest.write_bytes(b'custom')
                self.assertTrue(archive.exists())
            with zipfile.ZipFile(seed, 'w') as z:
                z.writestr('../bad', b'bad')
            with self.assertRaises(ValueError):
                runpy.run_path(str(AVB_UPDATE))['seed_meteor'](root, data)
            self.assertFalse((root / 'bad').exists())

    def test_release_label(self):
        self.assertEqual(make_update.release_label("20261214-v1.0", "1.0"), "V1.0")
        for version,suffix in [('20261212-rc12',' RC12'),('20261212-rc11',' RC11'),('20261211-rc10',' RC10'),('20261211-rc8',' RC8'),('release-20261211-rc9-r2',' RC9-R2'),('stable','')]:
            self.assertEqual(make_update.release_label(version,'0.9'),'V0.9'+suffix)
        self.assertEqual(make_update.release_label('final','1.0'),'V1.0')
        self.assertEqual(make_update.release_label('20261211-rc8','0.9'),'V0.9 RC8')
        with self.assertRaises(ValueError):
            make_update.release_label('rc8\nBAD')

    def test_noop_boot_when_no_package(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            root, sbdata = p / 'root', p / 'sbdata'
            root.mkdir()
            sbdata.mkdir()
            r = run_updater(['--boot'], root, sbdata)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertFalse((sbdata / 'UPDATE_RESULT.txt').exists())

    def test_build_apply_and_rollback(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            root, sbdata = p / 'root', p / 'sbdata'
            (root / 'opt/avbanger').mkdir(parents=True)
            (root / 'opt/avbanger/avbangerd').write_bytes(b'OLD-AVBANGERD-V1')
            (root / 'opt/avbanger/avbvideo').write_bytes(b'OLD-AVBVIDEO-V1')
            sbdata.mkdir()

            avbangerd, avbvideo, disks = self.make_fake_inputs(p)
            pkg = sbdata / 'avbanger-update.tar.gz'
            make_update.build_update(
                out=pkg, version='20261210-test',
                avbangerd=avbangerd, avbvideo=avbvideo, disks_dir=disks,
            )
            self.assertTrue((sbdata / 'avbanger-update.tar.gz.sha256').is_file())

            r = run_updater(['--boot'], root, sbdata)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual((root / 'opt/avbanger/avbangerd').read_bytes(), b'NEW-AVBANGERD-V2 [AVB-ymfm-1]')
            self.assertEqual((root / 'opt/avbanger/avbvideo').read_bytes(), b'NEW-AVBVIDEO-V2')
            label = root / 'usr/share/avbanger/RELEASE_VERSION.md'
            self.assertEqual(label.read_text(), 'V'+(ROOT/'VERSION').read_text().strip()+' TEST\n')
            helper = root / 'usr/local/libexec/avb-usb-watch'
            self.assertTrue(helper.stat().st_mode & 0o111)
            self.assertEqual(helper.with_name('avb-usb-watch-unit').read_bytes(),
                             (ROOT / 'deploy/image/files/avb-usb-watch.service').read_bytes())
            # 6 official disks updated, M2R32.DSK skipped
            for name in ('AVBMIR3.DSK', 'M2R64.DSK', 'M2R16.DSK', 'M1R64.DSK', 'M1R32.DSK', 'M1R16.DSK'):
                self.assertTrue((sbdata / 'disks' / name).is_file(), name)
                self.assertTrue((root / 'usr/share/avbanger/disks' / name).is_file(), name)
            self.assertFalse((sbdata / 'disks/M2R32.DSK').exists())
            self.assertFalse(pkg.exists())
            self.assertTrue((sbdata / 'updates/applied/avbanger-update-20261210-test.tar.gz').is_file())
            res = (sbdata / 'UPDATE_RESULT.txt').read_text()
            self.assertIn('SUCCESS', res)
            self.assertIn('20261210-test', res)

            # Rollback restores v1 binaries cleanly
            r2 = run_updater(['--rollback'], root, sbdata)
            self.assertEqual(r2.returncode, 0, r2.stderr)
            self.assertFalse(label.exists())
            self.assertEqual((root / 'opt/avbanger/avbangerd').read_bytes(), b'OLD-AVBANGERD-V1')
            self.assertEqual((root / 'opt/avbanger/avbvideo').read_bytes(), b'OLD-AVBVIDEO-V1')

    def test_corrupt_checksum_rejected_and_archived_failed(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            root, sbdata = p / 'root', p / 'sbdata'
            (root / 'opt/avbanger').mkdir(parents=True)
            (root / 'opt/avbanger/avbangerd').write_bytes(b'OLD-GOOD')
            sbdata.mkdir()

            pkg = sbdata / 'avbanger-update.tar.gz'
            manifest = {
                'format': 1, 'version': 'bad-sha', 'revision': '0000', 'arch': 'aarch64',
                'files': [{
                    'src': 'files/opt/avbanger/avbangerd',
                    'dest': '/opt/avbanger/avbangerd',
                    'mode': '0755',
                    'sha256': '0' * 64,
                }],
            }
            with tarfile.open(pkg, 'w:gz') as tf:
                make_update.add_bytes(tf, 'manifest.json', json.dumps(manifest).encode())
                make_update.add_bytes(tf, 'files/opt/avbanger/avbangerd', b'CORRUPT')

            r = run_updater(['--boot'], root, sbdata)
            self.assertNotEqual(r.returncode, 0)
            self.assertEqual((root / 'opt/avbanger/avbangerd').read_bytes(), b'OLD-GOOD')
            self.assertIn('FAILED', (sbdata / 'UPDATE_RESULT.txt').read_text())
            self.assertTrue((sbdata / 'updates/failed/avbanger-update-failed.tar.gz').is_file())

    def test_disallowed_dest_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            root, sbdata = p / 'root', p / 'sbdata'
            root.mkdir()
            sbdata.mkdir()

            pkg = p / 'evil.tar.gz'
            data = b'root:x:0:0::/root:/bin/sh\n'
            manifest = {
                'format': 1, 'version': 'evil', 'revision': '0000', 'arch': 'aarch64',
                'files': [{
                    'src': 'files/etc/passwd',
                    'dest': '/etc/passwd',
                    'mode': '0644',
                    'sha256': make_update.sha256_bytes(data),
                }],
            }
            with tarfile.open(pkg, 'w:gz') as tf:
                make_update.add_bytes(tf, 'manifest.json', json.dumps(manifest).encode())
                make_update.add_bytes(tf, 'files/etc/passwd', data)

            r = run_updater([str(pkg)], root, sbdata)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn('Disallowed destination', r.stderr)
            self.assertFalse((root / 'etc/passwd').exists())

    def test_overlayroot_refused(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            root, sbdata = p / 'root', p / 'sbdata'
            root.mkdir()
            sbdata.mkdir()
            mounts = p / 'mounts'
            mounts.write_text('overlayroot / overlay rw,relatime 0 0\n')
            pkg = sbdata / 'avbanger-update.tar.gz'
            pkg.write_bytes(b'dummy')
            r = run_updater(['--boot'], root, sbdata, mounts=mounts)
            self.assertEqual(r.returncode, 2)
            self.assertIn('avb-ro-root disable', (sbdata / 'UPDATE_RESULT.txt').read_text())


if __name__ == '__main__':
    unittest.main(verbosity=2)
