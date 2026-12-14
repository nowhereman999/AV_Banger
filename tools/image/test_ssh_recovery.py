"""RC6-r3 provisioning, upgrade and redacted diagnostic regressions."""
import runpy
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock

FILES = Path(__file__).resolve().parents[2] / 'deploy/image/files'
prepare = runpy.run_path(str(FILES / 'avb-imager-firstboot'))['prepare_ssh']
recover = runpy.run_path(str(FILES / 'avb-update'))['recover_missing_ssh_keys']
collect = runpy.run_path(str(FILES / 'avb-bootlog'))['collect']


class SSHTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.keys = self.root / 'etc/ssh'
        self.keys.mkdir(parents=True)
        self.link = self.root / 'etc/systemd/system/multi-user.target.wants/ssh.service'
        self.link.parent.mkdir(parents=True)

    def test_imager_enabled(self):
        self.link.symlink_to('/usr/lib/systemd/system/ssh.service')
        runner = Mock()
        prepare(self.root, runner)
        self.assertEqual([c.args[0] for c in runner.call_args_list],
                         [['/usr/bin/ssh-keygen','-A'], ['/usr/sbin/sshd','-t']])
        self.assertTrue((self.root / 'run/sshd').is_dir())

    def test_imager_disabled(self):
        runner = Mock()
        prepare(self.root, runner)
        runner.assert_not_called()

    def test_imager_key_failure(self):
        self.link.symlink_to('/usr/lib/systemd/system/ssh.service')
        with self.assertRaises(subprocess.CalledProcessError):
            prepare(self.root, Mock(side_effect=subprocess.CalledProcessError(1,'ssh-keygen')))

    def test_upgrade(self):
        for codes in ([1], [0,0], [0,1,1], [0,1,0,0]):
            runner = Mock(side_effect=[subprocess.CompletedProcess([],c) for c in codes])
            recover(self.root, runner)
            calls = [c.args[0] for c in runner.call_args_list]
            self.assertEqual(len(calls),len(codes))
            self.assertEqual(['systemctl','start','--no-block','ssh.service'] in calls,len(codes)==4)
            self.assertEqual(['/usr/bin/ssh-keygen','-A'] in calls,len(codes)>=3)

    def test_existing_identity(self):
        (self.keys / 'ssh_host_ed25519_key').write_text('private-test-value')
        runner = Mock()
        recover(self.root, runner)
        runner.assert_not_called()
        report = collect(self.root, lambda args:'')
        self.assertTrue(report['ssh']['host_keys_present'])
        self.assertNotIn('private-test-value',str(report))

    def test_failed_enabled_ssh(self):
        def run(cmd):
            if cmd[:2]==['systemctl','is-enabled']:return 'enabled\n'
            if cmd[0]=='journalctl':return '{"MESSAGE":"sshd: no hostkeys available -- exiting."}'
            return 'ActiveState=failed\nExecMainStatus=1'
        report = collect(self.root, run)
        self.assertFalse(report['ssh']['host_keys_present'])
        self.assertIn('warning',report['ssh'])
        self.assertEqual(report['service_error_categories']['ssh_no_host_keys'],1)


if __name__=='__main__':
    unittest.main()
