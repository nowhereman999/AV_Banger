"""Exercise configuration changes without touching the real host or any Pi."""
from pathlib import Path
import runpy
import tempfile
import unittest
import subprocess
from unittest.mock import patch

FILES = Path(__file__).resolve().parents[2]/'deploy/image/files'
sharing = runpy.run_path(str(FILES/'avb-sharing'))
keys = runpy.run_path(str(FILES/'avb-console-keys'))


class Sharing(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.ad = self.root/'ad'
        self.conf = self.root/'conf'
        self.calls = []
        self.failure = None
        def run(*args):
            self.calls.append(args)
            if args[0] == self.failure or self.failure in args:
                raise subprocess.CalledProcessError(1, args)
        mock = patch.dict(sharing['config'].__globals__, FILES=FILES,
                          CONF=self.conf, AD=self.ad, run=run)
        mock.start()
        self.addCleanup(mock.stop)

    def test_guest_protected_disabled(self):
        change = sharing['change']
        change('guest','owner')
        self.assertIn('guest only = yes', self.conf.read_text())
        self.assertTrue(self.ad.exists())
        change('protected','owner')
        text = self.conf.read_text()
        for value in ('guest ok = no','valid users = owner','server signing = mandatory',
                      'map to guest = Never','hosts deny = ALL','server min protocol = SMB2_02'):
            self.assertIn(value,text)
        self.assertNotIn('guest only = yes', text)
        self.assertIn(('systemctl','enable','--now','smbd.service'),self.calls)
        change('disabled','owner')
        self.assertFalse(self.ad.exists())
        self.assertNotIn('[AVBanger]',self.conf.read_text())
        self.assertEqual(self.calls[-1],('systemctl','disable','--now','smbd.service'))

    def test_failure_stops_share(self):
        for failure in ('testparm','enable','is-active'):
            self.failure = failure
            with self.assertRaises(subprocess.CalledProcessError):
                sharing['change']('protected','user')
            self.assertFalse(self.ad.exists())
            self.assertNotIn('[AVBanger]', self.conf.read_text())

    def test_reject_unknown_modes_and_names(self):
        for mode, name in [('unknown','owner'),('protected',''),('protected','a\nb')]:
            with self.assertRaises(ValueError):
                sharing['change'](mode,name)
        self.assertFalse(self.calls)

    def test_shortcut_and_login(self):
        for ctrl,alt in ((29,56),(97,100)):
            chord=keys['Chord']()
            self.assertFalse(chord.event(1,61,1))
            chord.event(1,ctrl,1)
            chord.event(1,alt,1)
            self.assertTrue(chord.event(1,61,1))
            self.assertFalse(chord.event(1,61,2))
        unit=(FILES/'avb-local-setup.service').read_text()
        cmd=next(line for line in unit.splitlines() if line.startswith('ExecStart='))
        self.assertIn(r"/sbin/agetty -o '-- \\u'",cmd)
        self.assertNotIn('--autologin',cmd)
        self.assertNotIn('--timeout',cmd)
        self.assertIn('/etc/avb-local-setup.issue',cmd)
        self.assertIn('avb-local-setup.issue',(FILES.parent/'install-sharing-console.sh').read_text())
        self.assertIn('ExecStopPost=-/usr/bin/chvt 1',unit)
        self.assertIn('ExecStopPost=/usr/bin/systemctl --no-block start avbvideo.service',unit)
        self.assertNotIn('restart avbvideo',unit)
        self.assertIn('exec sudo /usr/local/sbin/avb-config',(FILES/'avb-login.sh').read_text())
        self.assertIn('systemctl disable smbd.service',(FILES.parent/'install-sharing-console.sh').read_text())

    def test_private_login_policy(self):
        unit=self.root/'etc/systemd/system/avb-local-setup.service'
        unit.parent.mkdir(parents=True)
        policy=self.root/'etc/login.defs'
        original=b'# defaults\nLOGIN_TIMEOUT\t60\nLOGIN_RETRIES 3\n'
        policy.write_bytes(original)
        runtime=self.root/'run/avb-display'
        runtime.mkdir(parents=True)
        unit.write_bytes((FILES/unit.name).read_bytes())
        calls=[]
        def run(cmd,**kw): calls.append(cmd)
        keys['prepare_login'](self.root,run)
        self.assertFalse(calls)
        self.assertIn(keys['LOGIN_BIND'],unit.read_bytes().splitlines())
        unit.write_bytes(b'[Service]\n')
        for _ in range(2):keys['prepare_login'](self.root,run)
        self.assertEqual(calls,[['systemctl','daemon-reload']])
        self.assertEqual(policy.read_bytes(),original)
        self.assertEqual((runtime/'login.defs').read_bytes().splitlines()[-2:], [b'',b'LOGIN_TIMEOUT 0'])
        self.assertIn(b'LOGIN_RETRIES 3',(runtime/'login.defs').read_bytes())
        self.assertNotIn(b'60',(runtime/'login.defs').read_bytes())
        self.assertEqual((runtime/'setup.issue').read_bytes(),(FILES/'avb-local-setup.issue').read_bytes())
        self.assertNotIn(b'60',(runtime/'setup.issue').read_bytes())

    def test_authenticated_login_handoff(self):
        hook=(FILES/'avb-login.sh').read_text().replace('/run/avb-local-setup','./active')
        for tty,active,expected in [('tty3',True,'/usr/local/sbin/avb-config'),
                                    ('tty3',False,'shell'),('tty1',True,'shell'),
                                    ('pts/1',True,'shell')]:
            marker=self.root/'active'
            if active: marker.mkdir(exist_ok=True)
            elif marker.exists(): marker.rmdir()
            script='tty() { echo /dev/'+tty+'; }\n'+hook.replace('exec sudo ','exec echo ')+'\necho shell'
            self.assertEqual(subprocess.check_output(['bash','-c',script],cwd=self.root,text=True).strip(),expected)

    def exercise(self, action, answers):
        script=(FILES/'avb-setup').read_text().replace('/usr/local/libexec/avb-sharing','fake_helper')
        (self.root/'answers').write_text('\n'.join([action]+answers+['5'])+'\n')
        (self.root/'setup').write_text(script)
        mock=r'''
source ./setup
action_log=./log
getent() { echo 'owner:x:1000'; }
hostname() { echo testpi; }
fake_helper() {
 if [[ $1 == status ]]; then echo protected; return 0; fi
 echo "$*" >> calls
 if [[ $1 == protected || $1 == password ]]; then
    read -r a; read -r b; [[ $a == "$b" && $a == sample ]]
 fi
}
message() { echo "$1"; }
whiptail() {
 read -r answer <answers || return 1
 tail -n +2 answers >remaining; mv remaining answers
 if [[ " $* " == *" --yesno "* ]]; then [[ $answer == yes ]]; return; fi
 echo "$answer" >&2
}
sharing_menu
'''
        out=subprocess.run(['bash','-c',mock],cwd=self.root,check=True,
                           capture_output=True,text=True,timeout=4)
        calls=self.root/'calls'
        result=calls.read_text().strip() if calls.exists() else ''
        calls.unlink(missing_ok=True)
        self.assertNotIn('sample',result+out.stdout+out.stderr)
        return result,out.stdout

    def test_dialogs(self):
        self.assertEqual(self.exercise('2',['no'])[0],'')
        self.assertEqual(self.exercise('2',['yes'])[0],'guest')
        self.assertEqual(self.exercise('1',['sample','different'])[0],'')
        self.assertEqual(self.exercise('1',[''])[0],'')
        self.assertEqual(self.exercise('4',['sample','sample'])[0],'password')
        action,out=self.exercise('1',['sample','sample'])
        self.assertEqual(action,'protected')
        self.assertIn('smb://testpi.local/AVBanger',out)
        self.assertIn(r'\\testpi.local\AVBanger',out)
        self.assertEqual(self.exercise('3',[])[0],'disabled')


if __name__=='__main__':
    unittest.main()
