"""Disposable system roots only. Never run a real restart."""
from pathlib import Path
import runpy, tempfile, unittest, hashlib, json
from unittest.mock import Mock
from test_update import AVB_UPDATE, UpdaterTests as _Fixtures, run_updater, make_update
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

if __name__=='__main__': unittest.main()
