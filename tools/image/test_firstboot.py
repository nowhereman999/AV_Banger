#!/usr/bin/env python3
"""Exercise 3-partition initramfs exFAT /sbdata expansion and seeding."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class Expansion(unittest.TestCase):
    def run_case(self, failure='', enabled=True):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            (p / 'boot').mkdir()
            (p / 'boot/cmdline.txt').write_text('root=PARTUUID=test avb.expand=1 loglevel=4\n')
            (p / 'root/etc').mkdir(parents=True)
            (p / 'root/etc/passwd').write_text('root:x:0:0:root:/root:/bin/bash\navb:x:999:995::/var/lib/avbanger:/usr/sbin/nologin\n')
            (p / 'root/etc/fstab').write_text('PARTUUID=root-uuid / ext4 defaults,noatime 0 1\n')
            (p / 'cmdline').write_text('avb.expand=1' if enabled else '')
            (p / 'mounts').write_text('')
            (p / 'state').write_text('2')
            bindir = p / 'bin'
            bindir.mkdir()
            for tool, label in [('mkfs.exfat', 'mkfs-exfat'), ('fsck.exfat', 'fsck-exfat')]:
                f = bindir / tool
                f.write_text(f'#!/bin/sh\necho {label} >> "$LOG"\n[ "$FAIL" != "{label}" ]\n')
                f.chmod(0o755)
            stub = '''
local_device_setup() { DEV=/dev/test2; }
run_observed() { shift; "$@"; }
capture() {
 blocks=786432
 if [ "$FAIL" = geometry ] && [ "$1" = resized ]; then blocks=500000; fi
 printf 'Block count: %s\\n' "$blocks" > "$trace/$1.primary.txt"
}
panic() { exit 99; }
e2fsck() { echo fsck >> "$LOG"; if [ "$FAIL" = fsck ]; then return 4; fi; return 0; }
blkid() {
 case "$*" in
  *TYPE*) echo ext4;;
  *PARTUUID*) echo "deadbeef-03";;
 esac
}
lsblk() {
 case "$*" in
  *PKNAME*) echo test;;
  *)
   if [ "$(cat "$STATE")" = "3" ]; then
    printf '/dev/test1 part\\n/dev/test2 part\\n/dev/test3 part\\n'
   else
    printf '/dev/test1 part\\n/dev/test2 part\\n'
   fi
   ;;
 esac
}
blockdev() {
 case "$*" in
  *getsize64*/dev/test3) echo 120000000000;;
  *getsize64*/dev/test2) echo 3221225472;;
  *getsize64*/dev/test) echo 128000000000;;
  *) return 0;;
 esac
}
parted() {
 case "$*" in
  *print*)
   printf 'BYT;\\n/dev/test:122070MiB:file:512:512:msdos:test:;\\n1:4MiB:516MiB:512MiB:fat32::lba;\\n2:516MiB:2300MiB:1784MiB:ext4::;\\n'
   return 0
   ;;
  *resizepart*)
   echo parted-resize >> "$LOG"
   [ "$FAIL" != parted ]
   ;;
  *mkpart*)
   echo parted-mkpart >> "$LOG"
   [ "$FAIL" != mkpart ] || return 1
   echo 3 > "$STATE"
   return 0
   ;;
 esac
}
udevadm() { :; }
resize2fs() { echo resize >> "$LOG"; [ "$FAIL" != resize ]; }
dumpe2fs() { printf 'Block count: 786432\\nBlock size: 4096\\n'; }
mount() { :; }
umount() { :; }
sync() { :; }
'''
            script = (
                (ROOT / 'deploy/image/files/avb-expand').read_text()
                .replace('. /scripts/functions', stub)
                .replace('. /scripts/local', 'ROOT=/dev/test2')
                .replace('. /scripts/avb-expand-diagnostics', 'trace=' + str(p))
                .replace('exec >/dev/console 2>&1', ':')
                .replace('[ -b "$DEV" ]', '[ -n "$DEV" ]')
                .replace('[ -b "$datadev" ]', '[ -n "$datadev" ]')
                .replace('/proc/cmdline', str(p / 'cmdline'))
                .replace('/proc/mounts', str(p / 'mounts'))
                .replace('/run/avb-boot', str(p / 'boot'))
                .replace('/run/avb-root', str(p / 'root'))
            )
            env = dict(os.environ, PATH=str(bindir) + ':' + os.environ['PATH'], FAIL=failure, LOG=str(p / 'calls'), STATE=str(p / 'state'))
            result = subprocess.run(['sh'], input=script, text=True, capture_output=True, env=env)
            return (
                result,
                (p / 'boot/cmdline.txt').read_text(),
                (p / 'boot/avb-storage-ready.txt').read_text() if (p / 'boot/avb-storage-ready.txt').exists() else '',
                (p / 'calls').read_text() if (p / 'calls').exists() else '',
                (p / 'root/etc/fstab').read_text(),
            )

    def test_success(self):
        r, cmd, ready, calls, fstab = self.run_case()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('Data PARTUUID: deadbeef-03', ready)
        self.assertNotIn('avb.expand', cmd)
        self.assertEqual(
            calls.splitlines(),
            ['fsck', 'parted-resize', 'parted-mkpart', 'resize', 'fsck', 'mkfs-exfat', 'fsck-exfat'],
        )
        self.assertIn(
            'PARTUUID=deadbeef-03 /sbdata exfat defaults,nofail,noatime,uid=999,gid=995,umask=0002,iocharset=utf8 0 2',
            fstab,
        )
        for step in ['Step 1/5', 'Step 2/5', 'Step 3/5', 'Step 4/5', 'Step 5/5', 'Complete']:
            self.assertIn(step, r.stdout)
        self.assertIn('\033[6;r', r.stdout)
        self.assertIn('\033[1;37;44m', r.stdout)
        self.assertIn('\033[r', r.stdout)
        self.assertIn('STORAGE READY', r.stdout)

    def test_failures_never_report_success(self):
        for failure in ['fsck', 'parted', 'mkpart', 'resize', 'mkfs-exfat', 'fsck-exfat']:
            with self.subTest(failure=failure):
                r, cmd, ready, calls, fstab = self.run_case(failure)
                self.assertEqual(r.returncode, 99)
                self.assertEqual(ready, '')
                self.assertIn('avb.expand', cmd)
                self.assertIn('STOPPED', r.stdout)
                self.assertIn('\033[r', r.stdout)
                self.assertNotIn('STORAGE READY', r.stdout)
                self.assertNotIn('/sbdata', fstab)

    def test_stale_primary_stops_before_writable_postcheck(self):
        r, cmd, ready, calls, fstab = self.run_case('geometry')
        self.assertEqual(r.returncode, 99)
        self.assertEqual(ready, '')
        self.assertEqual(calls.splitlines(), ['fsck', 'parted-resize', 'parted-mkpart', 'resize'])

    def test_normal_boot_does_no_work(self):
        r, cmd, ready, calls, fstab = self.run_case(enabled=False)
        self.assertEqual(r.returncode, 0)
        self.assertEqual(calls, '')
        self.assertEqual(ready, '')


class SeedAndSamba(unittest.TestCase):
    def test_sbdata_seed_preserves_user_files(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            seed = p / 'seed'
            data = p / 'data'
            (seed / 'songs').mkdir(parents=True)
            (seed / 'songs/201-avb.mid').write_text('stock')
            data.mkdir()
            (data / 'songs').mkdir()
            (data / 'songs/201-avb.mid').write_text('custom-user')
            env = dict(os.environ, AVB_SBDATA=str(data), AVB_SBDATA_SEED=str(seed))
            subprocess.run(['bash', str(ROOT / 'deploy/image/files/avb-sbdata-seed')], env=env, check=True)
            self.assertEqual((data / 'songs/201-avb.mid').read_text(), 'custom-user')
            self.assertTrue((data / '.avb-seeded').is_file())
            self.assertTrue((data / 'games').is_dir())

    def test_samba_exfat_compatible(self):
        smb = (ROOT / 'deploy/image/files/avb-smb.conf').read_text()
        self.assertIn('store dos attributes = no', smb)
        self.assertNotIn('streams_xattr', smb)
        self.assertIn('._*', smb)

    def test_boot_banner_helper(self):
        with tempfile.TemporaryDirectory() as td:
            tty = Path(td) / 'tty1'
            tty.write_text('')
            env = dict(os.environ, AVB_BANNER_TTY=str(tty))
            subprocess.run(
                ['bash', str(ROOT / 'deploy/image/files/avb-boot-banner'), 'First-Time Setup', 'Applying settings...'],
                env=env, check=True,
            )
            out = tty.read_text()
            self.assertIn('\033[1;37;44m', out)
            self.assertIn('First-Time Setup', out)
            self.assertIn('Applying settings...', out)

    def test_ro_root_helper_guards(self):
        script = (ROOT / 'deploy/image/files/avb-ro-root').read_text()
        self.assertIn('exfat', script)
        self.assertIn('enable_overlayfs', script)
        self.assertIn('disable_overlayfs', script)
        # Non-root invocation of enable must be rejected cleanly
        r = subprocess.run(
            ['bash', str(ROOT / 'deploy/image/files/avb-ro-root'), 'enable'],
            capture_output=True, text=True,
        )
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('sudo', r.stderr.lower())
        # Unknown subcommand prints usage and exits non-zero
        r2 = subprocess.run(
            ['bash', str(ROOT / 'deploy/image/files/avb-ro-root'), 'bogus'],
            capture_output=True, text=True,
        )
        self.assertNotEqual(r2.returncode, 0)
        self.assertIn('Usage:', r2.stderr)


class Clock(unittest.TestCase):
    def run_clock(self, now):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            (p / 'epoch').write_text('1000')
            script = (ROOT / 'deploy/image/files/avb-expand-diagnostics').read_text()
            script = script.replace('date() { /usr/lib/avb/date "$@"; }', """date() {
 case "$*" in
  '+%s') echo "$TEST_NOW";;
  '-u -d 1400 +%s') echo 1400;;
  '-u -s @1400') echo set >> "$CLOCK_CALLS";;
  '-u') echo test-date;;
  *) return 1;;
 esac
}""").replace('/run/avb-expand-diagnostics', str(p / 'trace')).replace('/etc/avb-image-epoch', str(p / 'epoch'))
            prefix = "fail() { echo FAILED; exit 99; }; say() { :; }; DEV=unused; dumpe2fs() { echo 'Last mount time: 1400'; };\n"
            env = dict(os.environ, TEST_NOW=str(now), CLOCK_CALLS=str(p / 'calls'))
            r = subprocess.run(['sh'], input=prefix + script, capture_output=True, text=True, env=env)
            return r, (p / 'calls').exists()

    def test_1970_clock_advances_to_filesystem_floor(self):
        r, changed = self.run_clock(0)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertTrue(changed)

    def test_valid_clock_is_not_moved_backwards(self):
        r, changed = self.run_clock(2000)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertFalse(changed)


if __name__ == '__main__':
    unittest.main(verbosity=2)
