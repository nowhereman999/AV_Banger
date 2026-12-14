#!/usr/bin/env python3
"""Read back modes, ownership and content of an updater payload in an ext4 image.
Never writes the image. debugfs exit status alone is not evidence of success.
"""
import argparse, hashlib, json, re, shutil, subprocess, tarfile
from pathlib import Path

def debugfs_path():
    return shutil.which('debugfs') or '/opt/homebrew/opt/e2fsprogs/sbin/debugfs'

def verify_file(image, path, mode, digest=None, debugfs=None):
    debugfs = debugfs or debugfs_path()
    if not re.fullmatch(r'/[A-Za-z0-9_./-]+', path):
        raise ValueError('Unsafe image path: '+path)
    result = subprocess.run([debugfs, '-R', 'stat '+path, str(image)],
                            check=True, capture_output=True, text=True)
    text = result.stdout
    found = re.search(r'Type:\s+regular\s+Mode:\s+([0-7]+)', text)
    owner = re.search(r'User:\s+(\d+)\s+Group:\s+(\d+)', text)
    if not found or int(found.group(1), 8) != mode:
        raise AssertionError(f'{path}: expected mode {mode:04o}; stat={text!r}')
    if not owner or owner.groups() != ('0', '0'):
        raise AssertionError(f'{path}: expected root ownership')
    if digest:
        result = subprocess.run([debugfs, '-R', 'cat '+path, str(image)],
                                check=True, capture_output=True)
        if hashlib.sha256(result.stdout).hexdigest() != digest:
            raise AssertionError(path+': content hash differs')
    return {'path': path, 'mode': f'{mode:04o}', 'uid': 0, 'gid': 0,
            'content_verified': bool(digest)}

def verify(image, package, debugfs=None):
    with tarfile.open(package) as archive:
        manifest = json.load(archive.extractfile('manifest.json'))
    rows = [verify_file(image, e['dest'], int(e['mode'], 8), e['sha256'], debugfs)
            for e in manifest['files'] if not e['dest'].startswith('/sbdata/')]
    paths = {e['path'] for e in rows}
    for path in ('/usr/local/libexec/avb-imager-firstboot',
                 '/usr/local/libexec/avb-setup', '/opt/avbanger/avbvideo'):
        if path not in paths:
            rows.append(verify_file(image, path, 0o755, debugfs=debugfs))
    return rows

if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--root-image', required=True, type=Path)
    p.add_argument('--package', required=True, type=Path)
    p.add_argument('--report', required=True, type=Path)
    p.add_argument('--debugfs', default=debugfs_path())
    a = p.parse_args()
    rows = verify(a.root_image, a.package, a.debugfs)
    a.report.write_text(json.dumps(rows, indent=2)+'\n')
    print(f'PASS {len(rows)} image files: modes, root ownership and payload hashes')
