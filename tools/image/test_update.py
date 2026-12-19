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
    def trust(self, root):
        trust = root/'etc/avb-update'
        trust.mkdir(parents=True, exist_ok=True)
        self.key = root.parent/'test.pem'
        self.pub = trust/'update-signing.pub'
        subprocess.run(['openssl','genpkey','-algorithm','ED25519','-out',str(self.key)], check=True)
        subprocess.run(['openssl','pkey','-in',str(self.key),'-pubout','-out',str(self.pub)], check=True)
        (trust/'sequence').write_text('1')

    def test_authentication(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            root, data = p/'root', p/'data'
            data.mkdir()
            self.trust(root)
            pkg = data/'avbanger-update.avb'
            inner = p/'inner'
            inner.write_bytes(b'never open as tar')
            make_update.sign_payload(inner, pkg, self.key, 2, self.pub)
            raw = pkg.read_bytes()
            for changed in (inner.read_bytes(), raw[:36], raw[:-1], raw+b'x',
                            raw[:20]+bytes([raw[20]^1])+raw[21:],
                            raw[:22]+bytes([raw[22]^1])+raw[23:]):
                pkg.write_bytes(changed)
                r = run_updater([str(pkg)], root, data)
                self.assertEqual(r.returncode, 1)
                self.assertRegex(r.stderr, 'Signed AV_Banger|Invalid update signature')
            pkg.write_bytes(raw)
            self.trust(root)
            self.assertIn('Invalid update signature', run_updater(['--boot'],root,data).stderr)
            self.pub.unlink()
            pkg.write_bytes(raw)
            self.assertIn('Missing trusted', run_updater(['--boot'],root,data).stderr)
            self.assertFalse((root/'var/backups').exists())
            self.assertEqual((self.pub.parent/'sequence').read_text(),'1')

    def test_url_requires_signature_even_with_matching_digest(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)/'root'
            self.trust(root)
            raw = b'unsigned'
            update = runpy.run_path(str(AVB_UPDATE))
            with patch('urllib.request.urlopen', return_value=io.BytesIO(raw)):
                rc = update['main'](['--root',str(root),'--url','https://example.invalid/update',
                                     '--sha256',make_update.sha256_bytes(raw)])
            self.assertEqual(rc,1)
            self.assertIn('Signed AV_Banger update required',(root/'sbdata/UPDATE_RESULT.txt').read_text())

    def test_verified_snapshot_and_downgrade(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            root = p/'root'
            self.trust(root)
            original = p/'original'
            original.write_bytes(b'approved')
            pkg = p/'update.avb'
            update = runpy.run_path(str(AVB_UPDATE))
            make_update.sign_payload(original,pkg,self.key,3,self.pub)
            snapshot, sequence = update['authenticate'](pkg,root,p)
            pkg.write_bytes(b'changed')
            self.assertEqual(sequence,3)
            self.assertEqual(snapshot.read_bytes(),b'approved')
            (self.pub.parent/'sequence').write_text('4')
            make_update.sign_payload(original,pkg,self.key,3,self.pub)
            self.assertIn('Old or repeated',run_updater([str(pkg)],root,root/'sbdata').stderr)

    def test_legacy_package_ignored(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data = root/'sbdata'
            data.mkdir()
            (data/'avbanger-update.tar.gz').write_bytes(b'legacy')
            self.assertEqual(run_updater(['--boot'],root,data).returncode,0)
            self.assertFalse((data/'UPDATE_RESULT.txt').exists())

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
            archive = data / 'avbanger-update.avb'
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
            root, sbdata = p / 'root', p / 'root/sbdata'
            (root / 'opt/avbanger').mkdir(parents=True)
            (root / 'opt/avbanger/avbangerd').write_bytes(b'OLD-AVBANGERD-V1')
            (root / 'opt/avbanger/avbvideo').write_bytes(b'OLD-AVBVIDEO-V1')
            sbdata.mkdir()

            avbangerd, avbvideo, disks = self.make_fake_inputs(p)
            pkg = sbdata / 'avbanger-update.avb'
            self.trust(root)
            make_update.build_update(
                signing_key=self.key, public=self.pub, sequence=2, out=pkg, version='20261210-test',
                avbangerd=avbangerd, avbvideo=avbvideo, disks_dir=disks,
            )
            self.assertTrue((sbdata / 'avbanger-update.avb.sha256').is_file())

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
            self.assertTrue((sbdata / 'updates/applied/avbanger-update-20261210-test.avb').is_file())
            res = (sbdata / 'UPDATE_RESULT.txt').read_text()
            self.assertIn('PENDING', res)
            recover = runpy.run_path(str(AVB_UPDATE.with_name('avb-recover')))
            recover['confirm'](root,lambda: True,lambda _: self.fail('unexpected restart'))
            self.assertIn('SUCCESS', (sbdata/'UPDATE_RESULT.txt').read_text())
            self.assertFalse((root/'var/backups/avb-prev/pending').exists())
            self.assertIn('20261210-test', res)

            archived = sbdata/'updates/applied/avbanger-update-20261210-test.avb'
            self.assertIn('Old or repeated',run_updater([str(archived)],root,sbdata).stderr)
            self.assertEqual((self.pub.parent/'sequence').read_text().strip(),'2')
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

            pkg = sbdata / 'avbanger-update.avb'
            manifest = {
                'format': 1, 'version': 'bad-sha', 'revision': '0000', 'arch': 'aarch64',
                'files': [{
                    'src': 'files/opt/avbanger/avbangerd',
                    'dest': '/opt/avbanger/avbangerd',
                    'mode': '0755',
                    'sha256': '0' * 64,
                }],
            }
            self.trust(root)
            with tarfile.open(p/'inner', 'w:gz') as tf:
                make_update.add_bytes(tf, 'manifest.json', json.dumps(manifest).encode())
                make_update.add_bytes(tf, 'files/opt/avbanger/avbangerd', b'CORRUPT')

            make_update.sign_payload(p/'inner',pkg,self.key,2,self.pub)
            r = run_updater(['--boot'], root, sbdata)
            self.assertIn('Checksum mismatch',r.stderr)
            self.assertNotEqual(r.returncode, 0)
            self.assertEqual((root / 'opt/avbanger/avbangerd').read_bytes(), b'OLD-GOOD')
            self.assertIn('FAILED', (sbdata / 'UPDATE_RESULT.txt').read_text())
            self.assertTrue((sbdata / 'updates/failed/avbanger-update-failed.avb').is_file())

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
            self.trust(root)
            with tarfile.open(p/'inner', 'w:gz') as tf:
                make_update.add_bytes(tf, 'manifest.json', json.dumps(manifest).encode())
                make_update.add_bytes(tf, 'files/etc/passwd', data)

            make_update.sign_payload(p/'inner',p/'signed.avb',self.key,2,self.pub)
            r = run_updater([str(p/'signed.avb')], root, sbdata)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn('Disallowed destination', r.stderr)
            self.assertFalse((root / 'etc/passwd').exists())

    def sign_manifest(self, p: Path, manifest: dict, files: dict, sequence: int = 2) -> Path:
        inner = p / f'inner-{sequence}'
        with tarfile.open(inner, 'w:gz') as tf:
            make_update.add_bytes(tf, 'manifest.json', json.dumps(manifest).encode())
            for src, data in files.items():
                make_update.add_bytes(tf, src, data)
        pkg = p / f'update-{sequence}.avb'
        make_update.sign_payload(inner, pkg, self.key, sequence, self.pub)
        return pkg

    def test_avb_dropin_destinations_allowlisted(self):
        allowed = runpy.run_path(str(AVB_UPDATE))['is_allowed_dest']
        for dest in ('/etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf',
                     '/etc/udev/rules.d/99-avb-audio.rules',
                     '/etc/modprobe.d/avb-wifi.conf'):
            with self.subTest(dest=dest):
                self.assertTrue(allowed(dest))
        for dest in ('/etc/NetworkManager/conf.d/custom.conf',
                     '/etc/NetworkManager/conf.d/99-wifi-powersave-off.conf',
                     '/etc/NetworkManager/conf.d/99-avb-.conf',
                     '/etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf.bak',
                     '/etc/udev/rules.d/99-local.rules',
                     '/etc/udev/rules.d/99-avb-audio.conf',
                     '/etc/modprobe.d/blacklist.conf',
                     '/etc/modprobe.d/avb-wifi.rules',
                     '/etc/sudoers', '/etc/passwd',
                     '/etc/NetworkManager/conf.d/sub/99-avb-wifi.conf',
                     '/etc/udev/rules.d/sub/99-avb-audio.rules',
                     '/etc/modprobe.d/sub/avb-wifi.conf',
                     '/etc/NetworkManager/conf.d/../conf.d/99-avb-wifi.conf',
                     '/etc/NetworkManager/../NetworkManager/conf.d/99-avb-wifi.conf',
                     '/etc/modprobe.d/../../etc/modprobe.d/avb-wifi.conf',
                     'etc/NetworkManager/conf.d/99-avb-wifi.conf'):
            with self.subTest(dest=dest):
                self.assertFalse(allowed(dest))

    def test_avb_dropin_apply_and_rollback(self):
        dest = '/etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf'
        data = (ROOT / 'deploy/image/files/avb-wifi-powersave.conf').read_bytes()
        manifest = {
            'format': 1, 'version': 'dropin-test', 'revision': '0000', 'arch': 'aarch64',
            'files': [{'src': 'files' + dest, 'dest': dest, 'mode': '0644',
                       'sha256': make_update.sha256_bytes(data)}],
        }
        # Fresh directory, then an existing drop-in that rollback must restore.
        for existing in (None, b'[connection]\nwifi.powersave = 0\n'):
            with self.subTest(existing=existing), tempfile.TemporaryDirectory() as td:
                p = Path(td)
                root, sbdata = p / 'root', p / 'sbdata'
                root.mkdir()
                sbdata.mkdir()
                self.trust(root)
                target = root / dest.lstrip('/')
                if existing is not None:
                    target.parent.mkdir(parents=True)
                    target.write_bytes(existing)
                else:
                    self.assertFalse((root / 'etc/NetworkManager').exists())
                pkg = self.sign_manifest(p, manifest, {'files' + dest: data})
                r = run_updater([str(pkg)], root, sbdata)
                self.assertEqual(r.returncode, 0, r.stderr)
                self.assertEqual(target.read_bytes(), data)
                self.assertEqual(target.stat().st_mode & 0o777, 0o644)
                r2 = run_updater(['--rollback'], root, sbdata)
                self.assertEqual(r2.returncode, 0, r2.stderr)
                if existing is None:
                    self.assertFalse(target.exists())
                else:
                    self.assertEqual(target.read_bytes(), existing)

    def test_overlayroot_refused(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            root, sbdata = p / 'root', p / 'sbdata'
            root.mkdir()
            sbdata.mkdir()
            mounts = p / 'mounts'
            mounts.write_text('overlayroot / overlay rw,relatime 0 0\n')
            pkg = sbdata / 'avbanger-update.avb'
            pkg.write_bytes(b'dummy')
            r = run_updater(['--boot'], root, sbdata, mounts=mounts)
            self.assertEqual(r.returncode, 2)
            self.assertIn('avb-ro-root disable', (sbdata / 'UPDATE_RESULT.txt').read_text())


if __name__ == '__main__':
    unittest.main(verbosity=2)
