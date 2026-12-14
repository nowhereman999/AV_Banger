#!/usr/bin/env python3
"""fetch_free_banks.py - download the three free General MIDI banks AV_Banger can switch to at run time
(SOUNDFONT n, CAPS3 0200), check their sha256, keep their licences beside them and write banks.txt.
GPL-2.0-or-later (this script; the banks keep their own licences, see docs/LICENSES.md).

  python3 tools/fetch_free_banks.py [--dir soundfonts] [--only GENUSER,FLUIDR3,MUSESCOR] [--copy]
  python3 tools/fetch_free_banks.py --calibrate [--dir DIR]   (measure the gains again: tools/calibrate_bank.py)

Python 3.8+ standard library only (urllib, hashlib, tarfile, lzma). Files are written as NAME.part and
renamed only after the sha256 matches. A bank already there with the right sha256 is not downloaded again.
FluidR3_GM: when /usr/share/sounds/sf2/FluidR3_GM.sf2 (Debian/Raspberry Pi OS package fluid-soundfont-gm)
has the pinned sha256, a symlink to it is made (no second 141 MB copy; --copy copies instead); otherwise the
Debian package is downloaded and the .sf2 taken out of it.

banks.txt (read by avbangerd, see src/sfbank.h): FILE GAIN NAME, one bank per line, numbered in order:
   1 APPLEGS  AppleGS-vlc-compat.dls  made from your own Mac, never downloaded (docs/APPLEGS_BANK.md)
   2 GENUSER  GeneralUser-GS.sf2      32 MB
   3 FLUIDR3  FluidR3_GM.sf2          142 MB
   4 MUSESCOR MuseScore_General.sf2   206 MB
GAIN is FluidSynth's synth.gain. AppleGS keeps the calibrated 0.81; the others come from
tools/calibrate_bank.py (1.5): level-matched to AppleGS over songs 01-03, with no more peak-guard
reduction than AppleGS needs on songs 02-03 (+1.5 dB at most), checked against a stress MIDI.
default.txt: when there is none, GENUSER becomes the start-up bank (1.5, the test choice; written
only if GeneralUser-GS.sf2 is there, never over an existing default.txt, --no-default skips it).
SOUNDFONT DEFAULT 1 (or deleting default.txt) makes AppleGS the start-up bank again. A default.txt
bank that is missing falls back to the -G bank (AppleGS), then to the first bank here that is present.
"""
import argparse, hashlib, io, lzma, os, re, shutil, subprocess, sys, tarfile, urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
APPLE = ('AppleGS-vlc-compat.dls', 0.81, 'APPLEGS')
BANKS = [
    dict(name='GENUSER', file='GeneralUser-GS.sf2', gain=0.82, size=32319396,
         sha256='9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe',
         version='GeneralUser GS v2.0.3 (2026-02-22), S. Christian Collins',
         licence='GeneralUser GS License v2.0 (permissive: free use, modification and repackaging)',
         # the GitHub repository is the author's "easier source for automated packaging"; pinned commit
         url='https://github.com/mrbumpy409/GeneralUser-GS/raw/684543d5e5efaef08d02be50dcda8d552478fa60/GeneralUser-GS.sf2',
         extras={'GeneralUser-GS-LICENSE.txt': 'https://github.com/mrbumpy409/GeneralUser-GS/raw/684543d5e5efaef08d02be50dcda8d552478fa60/documentation/LICENSE.txt'}),
    dict(name='FLUIDR3', file='FluidR3_GM.sf2', gain=0.55, size=148398306,
         sha256='74594e8f4250680adf590507a306655a299935343583256f3b722c48a1bc1cb0',
         version='Fluid (R3) General MIDI SoundFont, Frank Wen (Debian fluid-soundfont-gm 3.1-6)',
         licence='MIT', local='/usr/share/sounds/sf2/FluidR3_GM.sf2',
         deb='https://deb.debian.org/debian/pool/main/f/fluid-soundfont/fluid-soundfont-gm_3.1-6_all.deb',
         deb_sha256='9965fbcc6acee17d6f72b685d28c7f968ec64eba14645445b476d5c6cc2eee4c',
         deb_member='./usr/share/sounds/sf2/FluidR3_GM.sf2', deb_copyright='./usr/share/doc/fluid-soundfont-gm/copyright'),
    dict(name='MUSESCOR', file='MuseScore_General.sf2', gain=0.80, size=215614036,
         sha256='ee51d2c4b1525e70f19a45909c4fd7a2e26d91d115fa89dbf5a6bc413d8b9bf3',
         version='MuseScore_General.sf2 v0.2.0 (FluidR3Mono-based, S. Christian Collins / MuseScore)',
         licence='MIT', url='https://ftp.osuosl.org/pub/musescore/soundfont/MuseScore_General/MuseScore_General.sf2',
         extras={'MuseScore_General_License.md': 'https://ftp.osuosl.org/pub/musescore/soundfont/MuseScore_General/MuseScore_General_License.md'}),
]

def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()

def fetch(url, out):
    tmp = out + '.part'
    print(f'  downloading {url}', flush=True)
    req = urllib.request.Request(url, headers={'User-Agent': 'AV_Banger fetch_free_banks.py'})
    with urllib.request.urlopen(req, timeout=60) as r, open(tmp, 'wb') as f:
        shutil.copyfileobj(r, f, 1 << 20)
    return tmp

def ar_member(deb, want):
    with open(deb, 'rb') as f:
        if f.read(8) != b'!<arch>\n': raise SystemExit('not a .deb: ' + deb)
        while True:
            h = f.read(60)
            if len(h) < 60: break
            name = h[:16].decode().strip().rstrip('/'); size = int(h[48:58])
            data = f.read(size)
            if size % 2: f.read(1)
            if name.startswith(want): return name, data
    raise SystemExit(f'{want} not in {deb}')

def fluidr3_from_deb(b, d):
    deb = os.path.join(d, 'fluid-soundfont-gm.deb')
    if not (os.path.exists(deb) and sha(deb) == b['deb_sha256']):
        os.replace(fetch(b['deb'], deb), deb)
    if sha(deb) != b['deb_sha256']: os.remove(deb); raise SystemExit('FluidR3 .deb sha256 does not match')
    name, data = ar_member(deb, 'data.tar')
    mode = 'r:xz' if name.endswith('.xz') else 'r:gz' if name.endswith('.gz') else 'r:'
    with tarfile.open(fileobj=io.BytesIO(data), mode=mode) as t:
        with t.extractfile(b['deb_member']) as src, open(os.path.join(d, b['file'] + '.part'), 'wb') as out:
            shutil.copyfileobj(src, out, 1 << 20)
        with t.extractfile(b['deb_copyright']) as src:
            open(os.path.join(d, 'licenses', 'FluidR3_GM-copyright.txt'), 'wb').write(src.read())
    os.remove(deb)
    return os.path.join(d, b['file'] + '.part')

def extras(b, d):
    for fn, url in b.get('extras', {}).items():
        out = os.path.join(d, 'licenses', fn)
        if not os.path.exists(out):
            try: os.replace(fetch(url, out), out)
            except OSError as e: print(f'  {fn}: {e} (the bank is fine; get the licence text by hand)')

def get(b, d, copy):
    extras(b, d)
    path = os.path.join(d, b['file'])
    if os.path.exists(path) and os.path.getsize(path) == b['size'] and sha(path) == b['sha256']:
        print(f"  {b['file']}: already here, sha256 ok"); return True
    if os.path.lexists(path): os.remove(path)
    if b.get('local') and os.path.exists(b['local']) and os.path.getsize(b['local']) == b['size'] and sha(b['local']) == b['sha256']:
        if copy: shutil.copy(b['local'], path + '.part'); os.replace(path + '.part', path)
        else: os.symlink(b['local'], path)
        print(f"  {b['file']}: {'copied' if copy else 'linked'} from {b['local']} (sha256 ok)")
        if b.get('deb_copyright'):
            doc = '/usr/share/doc/fluid-soundfont-gm/copyright'
            if os.path.exists(doc): shutil.copy(doc, os.path.join(d, 'licenses', 'FluidR3_GM-copyright.txt'))
        return True
    part = fluidr3_from_deb(b, d) if b.get('deb') else fetch(b['url'], path)
    got = sha(part)
    if got != b['sha256']:
        os.remove(part); print(f"  {b['file']}: sha256 {got} does not match {b['sha256']}: removed"); return False
    os.replace(part, path)
    print(f"  {b['file']}: {os.path.getsize(path)} bytes, sha256 ok"); return True

def write_list(d):
    lines = ['# AV_Banger song / live MIDI banks (SOUNDFONT n = line n). FILE GAIN NAME. Written by',
             '# tools/fetch_free_banks.py; edit freely (16 lines at most, NAME 1-8 letters/digits).',
             f'{APPLE[0]} {APPLE[1]:.2f} {APPLE[2]}   # made from your own Mac (docs/APPLEGS_BANK.md); never shipped']
    lines += [f"{b['file']} {b['gain']:.2f} {b['name']}" for b in BANKS]
    p = os.path.join(d, 'banks.txt'); new = '\n'.join(lines) + '\n'
    if os.path.exists(p) and open(p).read() != new:
        shutil.copy(p, p + '.bak'); print(f'  {p}: old list kept as banks.txt.bak')
    open(p + '.tmp', 'w').write(new); os.replace(p + '.tmp', p)
    print(f'  wrote {p}')

def write_sources(d):
    out = ['Free sound banks for AV_Banger (fetched by tools/fetch_free_banks.py)', '']
    for b in BANKS:
        out += [f"{b['file']}  ({b['name']})", f"  {b['version']}", f"  licence: {b['licence']}",
                f"  source:  {b.get('url') or b['deb']}", f"  sha256:  {b['sha256']}  size {b['size']}", '']
    open(os.path.join(d, 'licenses', 'SOURCES.txt'), 'w').write('\n'.join(out))

DEFAULT = 'GENUSER'   # the shipped start-up bank (1.5)

def write_default(d):
    """default.txt = GENUSER, only when there is no default.txt yet and the GENUSER file is there"""
    p = os.path.join(d, 'default.txt'); b = next(x for x in BANKS if x['name'] == DEFAULT)
    if os.path.exists(p): print(f'  {p}: kept (the start-up bank chosen before)'); return
    if not os.path.exists(os.path.join(d, b['file'])): return
    open(p + '.tmp', 'w').write('# start-up song / live MIDI bank (SOUNDFONT DEFAULT n writes this; delete it for the -G bank)\n'
                                f'{DEFAULT}\n')
    os.replace(p + '.tmp', p); print(f'  wrote {p}: {DEFAULT} is the start-up bank')

def calibrate(d):
    tool = os.path.join(ROOT, 'tools', 'calibrate_bank.py')
    for b in BANKS:
        p = os.path.join(d, b['file'])
        if os.path.exists(p): subprocess.call([sys.executable, tool, p, '--name', b['name']])

def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--dir', default=os.path.join(ROOT, 'soundfonts'))
    ap.add_argument('--only', default='', help='comma list of GENUSER,FLUIDR3,MUSESCOR')
    ap.add_argument('--copy', action='store_true', help='copy FluidR3 from /usr/share/sounds/sf2 instead of a symlink')
    ap.add_argument('--calibrate', action='store_true')
    ap.add_argument('--no-list', action='store_true', help='do not write banks.txt')
    ap.add_argument('--no-default', action='store_true', help='do not write default.txt')
    a = ap.parse_args()
    d = os.path.abspath(a.dir); os.makedirs(os.path.join(d, 'licenses'), exist_ok=True)
    if a.calibrate: calibrate(d); return
    want = {x.strip().upper() for x in a.only.split(',') if x.strip()}
    ok = True
    for b in BANKS:
        if want and b['name'] not in want: continue
        print(f"{b['name']}: {b['version']} ({b['licence']})", flush=True)
        ok &= get(b, d, a.copy)
    write_sources(d)
    if not a.no_list: write_list(d)
    if not a.no_default: write_default(d)
    sys.exit(0 if ok else 1)

if __name__ == '__main__': main()
