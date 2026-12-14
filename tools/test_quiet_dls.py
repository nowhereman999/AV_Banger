#!/usr/bin/env python3
"""test_quiet_dls.py - REV-9: a .dls song bank no longer makes FluidSynth print "Not a SoundFont file" (silent).
GPL-2.0-or-later.

FluidSynth tries its SF2 loader first, so a DLS bank (the default AppleGS-vlc-compat.dls) logged
"fluidsynth: error: Not a SoundFont file" twice at start although the bank loaded. Now: a *.dls bank logs one
info line; any other FluidSynth message and a real load failure are shown as before.

Private daemons (ALSA null, no serial port, never played):

  python3 tools/test_quiet_dls.py [--bin ./avbangerd] [--dls PATH] [--sf2 PATH]

Default banks: deps/src/fluidsynth-2.6.2/sf2/VintageDreamsWaves-v2.dls / .sf2 (skipped if absent).
"""
import argparse, os, shutil, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
FAILS = []
def check(name, cond, info=''):
    print(f"{'PASS' if cond else 'FAIL'}  {name} {info}")
    if not cond: FAILS.append(name)

def start(bin_, bank_args, env_extra=None, secs=12, want=None):
    """Run a private daemon until `want` is in its log (or secs pass); return the log text."""
    base = tempfile.mkdtemp(prefix='avbdls-')
    for d in ('sfx', 'music', 'chip', 'songs'): os.makedirs(os.path.join(base, d))
    log = os.path.join(base, 'daemon.log')
    env = dict(os.environ, COCOMIXER_TEST_MARKED='1', COCOMIXER_TEST_PACE='1', AVB_TTS='off', AVB_JOY='off')
    env.update(env_extra or {})
    p = subprocess.Popen([bin_, '-n', '-s', os.path.join(base, 's.sock'), '-D', 'null', '-B', base, '-R', '0', '-g', '-1', *bank_args],
                         env=env, stdout=open(log, 'w'), stderr=subprocess.STDOUT)
    txt = ''
    try:
        t0 = time.time()
        while time.time() - t0 < secs:
            time.sleep(0.25); txt = open(log).read()
            if want and all(w in txt for w in want): break
        time.sleep(1.0); txt = open(log).read()
    finally:
        p.terminate()
        try: p.wait(5)
        except Exception: p.kill()
        shutil.rmtree(base, ignore_errors=True)
    return txt

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
    sd = os.path.join(ROOT, 'deps', 'src', 'fluidsynth-2.6.2', 'sf2')
    ap.add_argument('--dls', default=os.path.join(sd, 'VintageDreamsWaves-v2.dls'))
    ap.add_argument('--sf2', default=os.path.join(sd, 'VintageDreamsWaves-v2.sf2'))
    a = ap.parse_args()
    if not os.path.exists(a.dls): print('SKIP  no .dls bank at', a.dls); return 0
    # 1. .dls bank (live + songs engines): loads, no error line, one info line
    t = start(a.bin, ['-G', a.dls], want=['midi: calibrated live engine'])
    check('.dls bank: the live engine loaded', 'midi: calibrated live engine' in t, t[-300:] if 'calibrated live engine' not in t else '')
    check('.dls bank: no "Not a SoundFont file" in the log', 'Not a SoundFont file' not in t)
    check('.dls bank: no "fluidsynth: error" line', 'fluidsynth: error' not in t)
    check('.dls bank: exactly one quiet info line', t.count('the song bank is a DLS file') == 1, str(t.count('the song bank is a DLS file')))
    # 2. same with MIDI off (songs still load the bank)
    t = start(a.bin, ['-G', a.dls, '-M', 'off'], secs=4)
    check('.dls bank, -M off: no "Not a SoundFont file"', 'Not a SoundFont file' not in t)
    # 3. an .sf2 bank is unchanged (it never printed the message)
    if os.path.exists(a.sf2):
        t = start(a.bin, ['-G', a.sf2], want=['midi: calibrated live engine'])
        check('.sf2 bank: loads, no info line, no error', 'midi: calibrated live engine' in t and 'the song bank is a DLS file' not in t
              and 'fluidsynth: error' not in t)
    # 4. a bad file named .dls still fails loudly (the real failure is not hidden)
    bad = os.path.join(tempfile.mkdtemp(prefix='avbdls-bad-'), 'junk.dls'); open(bad, 'wb').write(b'not a bank at all' * 50)
    t = start(a.bin, ['-G', bad], secs=6)
    check('bad .dls: the failure is still reported', ('cannot load' in t) or ('fluidsynth: error' in t) or ('midi: disabled' in t) or 'fail' in t.lower(), t[-200:])
    shutil.rmtree(os.path.dirname(bad), ignore_errors=True)
    # 5. a bad file NOT named .dls keeps FluidSynth's own messages
    bad2 = os.path.join(tempfile.mkdtemp(prefix='avbdls-bad-'), 'junk.sf2'); open(bad2, 'wb').write(b'not a bank at all' * 50)
    t = start(a.bin, ['-G', bad2], secs=6)
    check('bad .sf2: FluidSynth errors are still shown', 'fluidsynth: error' in t and 'cannot load song bank' in t, t[-200:])
    shutil.rmtree(os.path.dirname(bad2), ignore_errors=True)
    print('ALL PASS' if not FAILS else 'FAILED: ' + ', '.join(FAILS))
    return 1 if FAILS else 0
if __name__ == '__main__': sys.exit(main())
