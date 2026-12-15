#!/usr/bin/env python3
"""GPL-2.0-or-later. Sign or verify one release inventory with a trusted Ed25519 key."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def entries(folder):
    files = sorted(p for p in folder.iterdir() if p.name not in ('SHA256SUMS.txt','SHA256SUMS.txt.sig','.DS_Store'))
    if not any(p.name.endswith('.img.xz') for p in files):
        raise ValueError('Missing installation image')
    if not any(p.name.endswith('.rpi-imager-manifest') for p in files):
        raise ValueError('Missing Imager manifest')
    for p in files:
        if p.is_symlink() or not p.is_file() or not re.fullmatch(r'[a-zA-Z0-9_.-]+', p.name):
            raise ValueError('Unexpected release entry: '+p.name)
    return ''.join(digest(p)+'  '+p.name+'\n' for p in files).encode()


def release(folder, public, private=None):
    sums=folder/'SHA256SUMS.txt'
    sig=folder/'SHA256SUMS.txt.sig'
    with tempfile.TemporaryDirectory(dir=folder.parent) as tmp:
        msg=Path(tmp)/'inventory'
        proof=Path(tmp)/'proof'
        if private:
            msg.write_bytes(entries(folder))
            subprocess.run(['openssl','pkeyutl','-sign','-rawin','-inkey',private,
                            '-in',msg,'-out',proof],check=True)
        else:
            msg.write_bytes(sums.read_bytes())
            proof.write_bytes(sig.read_bytes())
        subprocess.run(['openssl','pkeyutl','-verify','-rawin','-pubin','-inkey',public,
                        '-in',msg,'-sigfile',proof],check=True)
        if len(proof.read_bytes())!=64 or msg.read_bytes()!=entries(folder):
            raise ValueError('File list or digest mismatch')
        if private:
            msg.replace(sums)
            proof.replace(sig)
    print('Verified signed release inventory and every file in',folder)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder',type=Path)
    parser.add_argument('--public',type=Path,required=True)
    parser.add_argument('--sign',type=Path,help='Encrypted private key on the signing machine only')
    args=parser.parse_args()
    release(args.folder.resolve(),args.public,args.sign)
