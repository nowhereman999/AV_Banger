#!/usr/bin/env python3
"""Reproduce debugfs's zero-exit rejected chmod and exercise the release check."""
from pathlib import Path
import hashlib, subprocess, tempfile
from verify_ext4_payload import debugfs_path, verify_file
D=Path(debugfs_path())
with tempfile.TemporaryDirectory() as td:
    p=Path(td); image=p/'test.img'; source=p/'hello'
    source.write_text('#!/bin/sh\nexit 0\n')
    with image.open('wb') as f: f.truncate(16*1024*1024)
    subprocess.run([str(D.with_name('mke2fs')), '-q', '-t', 'ext4', '-F', str(image)],
                   check=True, capture_output=True)
    def command(c):
        return subprocess.run([str(D), '-w', '-R', c, str(image)],
                              check=True, capture_output=True)
    command(f'write {source} /hello')
    command('set_inode_field /hello uid 0')
    command('set_inode_field /hello gid 0')
    digest=hashlib.sha256(source.read_bytes()).hexdigest()
    result=command('set_inode_field /hello mode 0o100755')
    assert b"Couldn't parse" in result.stderr
    try: verify_file(image, '/hello', 0o755, digest)
    except AssertionError: print('PASS reject non-executable file despite debugfs exit0')
    else: raise AssertionError('Broken package was accepted')
    command('set_inode_field /hello mode 0100755')
    verify_file(image, '/hello', 0o755, digest)
    print('PASS corrected permissions, ownership and contents')
