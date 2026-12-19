"""Disposable system roots only. Never run a real restart."""
from pathlib import Path
import runpy, tempfile, unittest, hashlib, json, shutil, tarfile
from unittest.mock import Mock
from test_update import AVB_UPDATE, ROOT, UpdaterTests as _Fixtures, run_updater, make_update
recovery=runpy.run_path(str(AVB_UPDATE.with_name('avb-recover')))
trust=_Fixtures.trust
del _Fixtures

class Tests(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root=Path(tmp.name)/'root'
        self.data=self.root/'sbdata'
        self.data.mkdir(parents=True)
        trust(self,self.root)
        self.old=self.root/'opt/avbanger/avbvideo'
        self.old.parent.mkdir(parents=True)
        self.old.write_bytes(b'known good')
        src=self.root.parent/'renderer'
        src.write_bytes(b'new')
        self.pkg=self.data/'avbanger-update.avb'
        make_update.build_update(out=self.pkg,version='final',signing_key=self.key,public=self.pub,
                                 sequence=2,avbvideo=src,include_helpers=False,include_docs=False)
        result=run_updater(['--boot'],self.root,self.data)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(self.old.read_bytes(),b'new')
        self.back=self.root/recovery['BACKUP']
        self.assertTrue((self.back/'pending').exists())

    def restored(self):
        self.assertEqual(self.old.read_bytes(),b'known good')
        self.assertFalse((self.back/'pending').exists())
        self.assertEqual((self.pub.parent/'sequence').read_text().strip(),'2')
        self.assertIn('ROLLED BACK',(self.data/'UPDATE_RESULT.txt').read_text())

    def test_interrupted(self):
        recovery['boot'](self.root,lambda:self.fail('no second installation'))
        self.restored()

    def test_failed_launch(self):
        calls=[]
        recovery['confirm'](self.root,lambda:False,calls.append)
        self.assertEqual(calls,['stop','reset-failed','start'])
        self.restored()

    def test_corrupt_backup_refused(self):
        (self.back/'files/opt/avbanger/avbvideo').write_bytes(b'damaged')
        with self.assertRaises(ValueError):
            recovery['boot'](self.root,lambda:0)
        self.assertTrue((self.back/'pending').exists())
        self.assertEqual(self.old.read_bytes(),b'new')

    def test_health(self):
        def test(probe):
            return recovery['healthy'](probe,lambda _:None,8)
        self.assertFalse(test(lambda:None))
        self.assertFalse(test(lambda:([1,2],(10,12))))
        self.assertTrue(test(lambda:([1,2],None)))
        ticks=iter(range(1,20))
        self.assertTrue(test(lambda:([1,2],(next(ticks),next(ticks)))))
        recovery['confirm'](self.root,lambda:True,self.fail)
        self.assertFalse((self.back/'pending').exists())
        self.assertIn('SUCCESS',(self.data/'UPDATE_RESULT.txt').read_text())

DROPIN='/etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf'

class DropinTests(unittest.TestCase):
    """Signed update installs an avb-* /etc drop-in, then recovery rolls it back."""
    def prepare(self, existing=None):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        p=Path(tmp.name)
        root, data = p/'root', p/'root/sbdata'
        data.mkdir(parents=True)
        trust(self, root)
        files=[(DROPIN, (ROOT/'deploy/image/files/avb-wifi-powersave.conf').read_bytes())]
        target=root/DROPIN.lstrip('/')
        if existing is not None:
            target.parent.mkdir(parents=True)
            target.write_bytes(existing)
        entries=[]
        payload={}
        for dest, content in files:
            src='files'+dest
            payload[src]=content
            entries.append({'src':src,'dest':dest,'mode':'0644','sha256':make_update.sha256_bytes(content)})
        manifest={'format':1,'version':'dropin-test','revision':'0000','arch':'aarch64','files':entries}
        pkg=data/'avbanger-update.avb'
        with tarfile.open(p/'inner','w:gz') as tf:
            make_update.add_bytes(tf,'manifest.json',json.dumps(manifest).encode())
            for src, content in payload.items():
                make_update.add_bytes(tf, src, content)
        make_update.sign_payload(p/'inner', pkg, self.key, 2, self.pub)
        result=run_updater(['--boot'], root, data)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(target.read_bytes(), files[0][1])
        back=root/recovery['BACKUP']
        self.assertTrue((back/'pending').exists())
        return root, data, target, back

    def test_recovery_restores_backed_up_dropin(self):
        old=b'[connection]\nwifi.powersave = 0\n'
        root, data, target, back=self.prepare(existing=old)
        recovery['boot'](root,lambda:self.fail('no second installation'))
        self.assertEqual(target.read_bytes(), old)
        self.assertFalse((back/'pending').exists())
        self.assertIn('ROLLED BACK',(data/'UPDATE_RESULT.txt').read_text())

    def test_recovery_restores_dropin_when_directory_was_removed(self):
        old=b'[connection]\nwifi.powersave = 0\n'
        root, data, target, back=self.prepare(existing=old)
        shutil.rmtree(root/'etc/NetworkManager')
        recovery['confirm'](root,lambda:False,[].append)
        self.assertEqual(target.read_bytes(), old)
        self.assertFalse((back/'pending').exists())

    def test_recovery_removes_newly_added_dropin(self):
        root, data, target, back=self.prepare()
        calls=[]
        recovery['confirm'](root,lambda:False,calls.append)
        self.assertEqual(calls,['stop','reset-failed','start'])
        self.assertFalse(target.exists())
        self.assertFalse((back/'pending').exists())
        self.assertIn('ROLLED BACK',(data/'UPDATE_RESULT.txt').read_text())

    def test_recovery_rejects_unsafe_destinations(self):
        allowed=recovery['allowed_destination']
        for dest in (DROPIN, '/etc/udev/rules.d/99-avb-audio.rules', '/etc/modprobe.d/avb-wifi.conf',
                     '/opt/avbanger/avbvideo', '/usr/local/libexec/avb-usb-watch'):
            with self.subTest(dest=dest):
                self.assertTrue(allowed(dest))
        for dest in ('/etc/NetworkManager/conf.d/custom.conf',
                     '/etc/NetworkManager/conf.d/99-wifi-powersave-off.conf',
                     '/etc/udev/rules.d/99-local.rules',
                     '/etc/modprobe.d/blacklist.conf',
                     '/etc/sudoers', '/etc/passwd',
                     '/etc/NetworkManager/conf.d/sub/99-avb-wifi.conf',
                     '/etc/NetworkManager/conf.d/../conf.d/99-avb-wifi-powersave-off.conf',
                     '/etc/../etc/modprobe.d/avb-wifi.conf',
                     '/etc/NetworkManager/conf.d/./99-avb-wifi-powersave-off.conf',
                     '/etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf/',
                     'etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf',
                     None):
            with self.subTest(dest=dest):
                self.assertFalse(allowed(dest))

    def test_recovery_refuses_rollback_record_with_unsafe_etc_path(self):
        for bad in ('/etc/sudoers', '/etc/NetworkManager/conf.d/custom.conf',
                    '/etc/NetworkManager/conf.d/../../sudoers'):
            with self.subTest(bad=bad):
                root, data, target, back=self.prepare()
                installed=target.read_bytes()
                meta=json.loads((back/'rollback.json').read_text())
                meta['files'].append({'dest':bad,'existed':False,'backup':'','sha256':''})
                (back/'rollback.json').write_text(json.dumps(meta))
                with self.assertRaises(ValueError):
                    recovery['boot'](root,lambda:0)
                self.assertEqual(target.read_bytes(), installed)
                self.assertTrue((back/'pending').exists())

    def test_recovery_refuses_symlinked_dropin(self):
        root, data, target, back=self.prepare()
        outside=root.parent/'outside.conf'
        outside.write_bytes(b'untouched')
        target.unlink()
        target.symlink_to(outside)
        with self.assertRaises(ValueError):
            recovery['boot'](root,lambda:0)
        self.assertEqual(outside.read_bytes(), b'untouched')
        self.assertTrue(target.is_symlink())
        self.assertTrue((back/'pending').exists())

if __name__=='__main__': unittest.main()
