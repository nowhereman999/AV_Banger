#!/usr/bin/env python3
"""GPL-2.0-or-later. Build a verified drop-in avbanger-update.avb package.

Example:
  python3 tools/image/make_update.py \
      --version final --sequence 1 --signing-key ~/.avbanger-signing/release.pem \
      --avbangerd /path/to/arm64/avbangerd \
      --avbvideo /path/to/arm64/avbvideo \
      --disks /path/to/disks \
      --out /path/to/avbanger-update.avb
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import subprocess
import tarfile
import tempfile
import zipfile
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from release_label import release_label

ROOT = Path(__file__).resolve().parents[2]

OFFICIAL_DISKS = (
    'AVBMIR3.DSK',
    'M2R64.DSK', 'M2R16.DSK',
    'M1R64.DSK', 'M1R32.DSK', 'M1R16.DSK',
)

LIBEXEC_HELPERS = (
    'avb-bootlog',
    'avb-imager-firstboot',
    'avb-identity',
    'avb-launch',
    'avb-usb-watch',
    'avb-edid-recovery',
    'avb-sbdata-seed',
    'avb-boot-banner',
    'avb-console-keys', 'avb-sharing', 'avb-setup',
)

SBIN_HELPERS = (
    'avb-power',
    'avb-display', 'avb-config',
    'avb-ro-root',
    'avb-update',
)

BIN_HELPERS = (
    'avb-status',
)

PUBLIC_DOCS = (
    ('docs/RELEASE_NOTES.md', '/usr/share/avbanger/RELEASE_NOTES.md'),
    ('docs/SECURITY_MAINTENANCE.md', '/usr/share/avbanger/SECURITY_MAINTENANCE.md'),
    ('docs/SIGNED_UPDATES.md', '/usr/share/avbanger/SIGNED_UPDATES.md'),
    ('docs/BOOT_LOGS.md', '/usr/share/avbanger/BOOT_LOGS.md'),
    ('docs/BASIC.md', '/usr/share/avbanger/BASIC.md'),
    ('docs/SERIAL.md', '/usr/share/avbanger/SERIAL.md'),
    ('docs/VIDEO.md', '/usr/share/avbanger/VIDEO.md'),
    ('docs/OUTPUTS.md', '/usr/share/avbanger/OUTPUTS.md'),
    ('docs/LICENSES.md', '/usr/share/avbanger/LICENSES.md'),
    ('docs/image/USER_SETUP.md', '/usr/share/avbanger/USER_SETUP.md'),
)


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def git_rev() -> str:
    try:
        return subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', '--short=12', 'HEAD'], text=True).strip()
    except Exception:
        return 'unknown'


def add_bytes(tf: tarfile.TarFile, arcname: str, data: bytes, mode: int = 0o644) -> None:
    ti = tarfile.TarInfo(name=arcname)
    ti.size = len(data)
    ti.mode = mode
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = 'root'
    ti.mtime = 0
    tf.addfile(ti, io.BytesIO(data))


# Legacy updaters run ldd before installation, outside the live tree.
# Require the installed fallback at link time. Never repackage RC9's daemon.
def cumulative_daemon(data: bytes) -> bytes:
    target = b'$ORIGIN/deps/fluidsynth/lib:/opt/avbanger/deps/fluidsynth/lib'
    if sha256_bytes(data) == 'cb613da5937f9b87603c57d6118a44eb76bf1a65350d3373beabb76c685c5fe2':
        raise ValueError('RC9 daemon lacks first-line power handling')
    if data[:6] != b'\x7fELF\x02\x01' or data[18:20] != b'\xb7\0' or not (
            target + b'\0' in data or target + b':' in data):
        raise ValueError('Expected ARM64 daemon with installed FluidSynth fallback')
    return data


def sign_payload(payload: Path, out: Path, key: Path, sequence: int,
                 public: Path = ROOT/'deploy/image/files/update-signing.pub') -> None:
    if not 0 < sequence < 2**64 or out.suffix != '.avb':
        raise ValueError('Use a positive release sequence and .avb output')
    header = b'AVB-SIGNED-1\n' + sequence.to_bytes(8, 'big')
    data = payload.read_bytes()
    if len(data) + len(header) + 64 > 256 * 1024 * 1024:
        raise ValueError('Package too large')
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        message = Path(tmp)/'message'
        signature = Path(tmp)/'signature'
        message.write_bytes(header + hashlib.sha256(data).digest())
        subprocess.run(['openssl','pkeyutl','-sign','-rawin','-inkey',str(key),
                        '-in',str(message),'-out',str(signature)], check=True)
        subprocess.run(['openssl','pkeyutl','-verify','-rawin','-pubin','-inkey',str(public),
                        '-in',str(message),'-sigfile',str(signature)], check=True)
        sig = signature.read_bytes()
        if len(sig) != 64:
            raise ValueError('Expected an Ed25519 signature')
        result = Path(tmp)/'signed'
        result.write_bytes(header + sig + data)
        result.replace(out)


def build_update(
    *,
    out: Path,
    version: str,
    signing_key: Path | None = None,
    sequence: int = 0,
    public: Path = ROOT/'deploy/image/files/update-signing.pub',
    arch: str = 'aarch64',
    revision: str | None = None,
    avbangerd: Path | None = None,
    avbvideo: Path | None = None,
    avbctl: Path | None = None,
    disks_dir: Path | None = None,
    meteor_assets: Path | None = None,
    cumulative: bool = False,
    include_helpers: bool = True,
    include_docs: bool = True,
) -> Path:
    rev = revision or git_rev()
    entries: list[tuple[str, str, int, bytes]] = []  # (src_arc, dest, mode, data)

    def queue(dest: str, data: bytes, mode: int) -> None:
        src_arc = 'files/' + dest.lstrip('/')
        entries.append((src_arc, dest, mode, data))

    if cumulative and not (avbangerd and avbvideo and disks_dir and meteor_assets
                           and include_helpers and include_docs and arch == 'aarch64'):
        raise ValueError('Cumulative update requires both binaries, disks, Meteor assets, helpers and docs')
    if avbangerd is not None:
        daemon = avbangerd.read_bytes()
        # Catch stale pre-migration builds. This is not a substitute for a link map.
        if b'[AVB-ymfm-1]' not in daemon or any(token in daemon for token in
                (b'SndEmu_Start', b'vgmplayer.cpp', b'libvgm-', b'Resmpl_Execute')):
            raise ValueError('Rebuild the daemon with the current ymfm engine before packaging')
        if not include_docs or (ROOT/'src/vendor/ymfm/LICENSE').read_bytes().strip() not in (ROOT/'docs/LICENSES.md').read_bytes():
            raise ValueError('Daemon updates require the full ymfm notice')
        queue('/opt/avbanger/avbangerd', cumulative_daemon(daemon) if cumulative else daemon, 0o755)
    if avbvideo is not None:
        queue('/opt/avbanger/avbvideo', avbvideo.read_bytes(), 0o755)
    if avbctl is not None:
        queue('/opt/avbanger/avbctl', avbctl.read_bytes(), 0o755)

    if include_helpers:
        files_dir = ROOT / 'deploy/image/files'
        # Older updaters accept helpers, but cannot install systemd files directly.
        queue('/usr/local/libexec/avb-usb-watch-unit',
              (files_dir / 'avb-usb-watch.service').read_bytes(), 0o644)
        for name in LIBEXEC_HELPERS:
            p = files_dir / name
            if p.is_file():
                queue(f'/usr/local/libexec/{name}', p.read_bytes(), 0o755)
        for name in SBIN_HELPERS:
            p = files_dir / name
            if p.is_file():
                queue(f'/usr/local/sbin/{name}', p.read_bytes(), 0o755)
        for name in BIN_HELPERS:
            p = files_dir / name
            if p.is_file():
                queue(f'/usr/local/bin/{name}', p.read_bytes(), 0o755)

    if include_docs:
        for rel, dest in PUBLIC_DOCS:
            p = ROOT / rel
            if p.is_file():
                queue(dest, p.read_bytes(), 0o644)

    # Markdown is supported by the original updater allowlist, even for --no-docs.
    queue('/usr/share/avbanger/RELEASE_VERSION.md', (release_label(version)+'\n').encode(), 0o644)
    queue('/usr/share/avbanger/IMAGE_RECIPE_REVISION', f'{rev}\n'.encode(), 0o644)

    if disks_dir is not None:
        sums_lines = []
        for name in OFFICIAL_DISKS:
            cand = disks_dir / name
            if not cand.is_file():
                cand = disks_dir / 'AVBMIR3' / name
            if not cand.is_file():
                continue
            data = cand.read_bytes()
            sums_lines.append(f'{sha256_bytes(data)}  {name}\n')
            queue(f'/usr/share/avbanger/disks/{name}', data, 0o644)
            queue(f'/sbdata/disks/{name}', data, 0o644)
        if sums_lines:
            sums_bytes = ''.join(sums_lines).encode()
            queue('/usr/share/avbanger/disks/SHA256SUMS.txt', sums_bytes, 0o644)
            queue('/sbdata/disks/SHA256SUMS.txt', sums_bytes, 0o644)

    if meteor_assets is not None:
        media = (
            'video/042/bank.txt', 'video/042/arena.png', 'video/042/digits.png',
            'video/042/over.png', 'video/042/sprites.png', 'video/042/title.png',
            'games/METEOR/sfx/BLAST.wav', 'games/METEOR/sfx/DAMAGE.wav',
            'games/METEOR/sfx/GAMEOVER.wav', 'games/METEOR/sfx/LASER.wav',
            'music/202-meteor-defender.wav',
        )
        if cumulative:
            # RC3 predates the individual Meteor destinations. Ship a
            # read-only seed consumed by the updated post-install helper.
            buf = io.BytesIO()
            with zipfile.ZipFile(buf, 'w') as z:
                for rel in media:
                    z.writestr(zipfile.ZipInfo(rel), (meteor_assets / rel).read_bytes())
            queue('/usr/local/libexec/avb-meteor-seed', buf.getvalue(), 0o644)
        else:
            for rel in media:
                p = meteor_assets / rel
                if p.is_file():
                    queue(f'/sbdata/{rel}', p.read_bytes(), 0o644)

    if cumulative:
        required = ({'/usr/local/libexec/' + n for n in LIBEXEC_HELPERS + ('avb-usb-watch-unit',)}
                    | {'/usr/local/sbin/' + n for n in SBIN_HELPERS}
                    | {'/usr/local/bin/' + n for n in BIN_HELPERS}
                    | {dest for _, dest in PUBLIC_DOCS}
                    | {'/sbdata/disks/' + n for n in OFFICIAL_DISKS})
        missing = required - {entry[1] for entry in entries}
        if missing:
            raise ValueError(f'Missing cumulative files: {sorted(missing)}')

    manifest = {
        'format': 1,
        'version': version,
        'revision': rev,
        'arch': arch,
        'files': [
            {
                'src': src_arc,
                'dest': dest,
                'mode': f'0{mode:03o}',
                'sha256': sha256_bytes(data),
            }
            for src_arc, dest, mode, data in entries
        ],
    }

    out.parent.mkdir(parents=True, exist_ok=True)
    if signing_key is None:
        raise ValueError('A signing key is required')
    with tempfile.TemporaryDirectory() as td:
        payload = Path(td)/'inner.gz'
        with tarfile.open(payload, 'w:gz') as tf:
            add_bytes(tf, 'manifest.json', (json.dumps(manifest, indent=2) + '\n').encode(), 0o644)
            for src_arc, _dest, mode, data in entries:
                add_bytes(tf, src_arc, data, mode)
        sign_payload(payload, out, signing_key, sequence, public)
    pkg_sha = sha256_bytes(out.read_bytes())
    sha_file = out.with_suffix(out.suffix + '.sha256')
    sha_file.write_text(f'{pkg_sha}  {out.name}\n')
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description='Build a verified AV_Banger drop-in update package.')
    ap.add_argument('--version', required=True, help='Release/update version label (e.g. 20261210-rc3)')
    ap.add_argument('--arch', default='aarch64', help='Target architecture (default: aarch64)')
    ap.add_argument('--avbangerd', type=Path, help='Path to ARM64 avbangerd binary')
    ap.add_argument('--avbvideo', type=Path, help='Path to ARM64 avbvideo binary')
    ap.add_argument('--avbctl', type=Path, help='Path to ARM64 avbctl binary')
    ap.add_argument('--disks', type=Path, help='Directory containing CoCo mirror .DSK files (skips M2R32.DSK)')
    ap.add_argument('--meteor-assets', type=Path, help='Directory from games/meteor/make_assets.py')
    ap.add_argument('--cumulative', action='store_true', help='Complete appliance update for RC3 and later')
    ap.add_argument('--no-helpers', action='store_true', help='Do not include avb-* helper scripts')
    ap.add_argument('--no-docs', action='store_true', help='Do not include public docs')
    ap.add_argument('--out', type=Path, required=True, help='Signed .avb path')
    ap.add_argument('--signing-key', type=Path, required=True)
    ap.add_argument('--sequence', type=int, required=True)
    args = ap.parse_args()

    if args.sequence != int((ROOT/'deploy/image/files/update-sequence').read_text()):
        ap.error('Sequence must match the image release counter')
    if release_label(args.version) == 'V'+(ROOT/'VERSION').read_text().strip() and not args.cumulative:
        ap.error('Release archives require --cumulative')
    out = build_update(
        out=args.out, signing_key=args.signing_key, sequence=args.sequence,
        version=args.version,
        arch=args.arch,
        avbangerd=args.avbangerd,
        avbvideo=args.avbvideo,
        avbctl=args.avbctl,
        disks_dir=args.disks,
        meteor_assets=args.meteor_assets,
        cumulative=args.cumulative,
        include_helpers=not args.no_helpers,
        include_docs=not args.no_docs,
    )
    print(f'Built {out} ({out.stat().st_size} bytes)')
    print((out.with_suffix(out.suffix + '.sha256')).read_text().strip())
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
