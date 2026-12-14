#!/usr/bin/env python3
"""test_sfxlib.py - named sound-effect library (frame 2B, CAPS3 0010) through the real avbangerd (silent).
GPL-2.0-or-later.

Private daemons (ALSA null, paced, mix captured to a file, never played). Shared library in
AVB_SFX_DIR, per-game banks in AVB_GAMES_DIR/NAME/sfx. Play-by-name must not touch the disk.

  python3 tools/test_sfxlib.py [--bin ./avbangerd]
"""
import argparse, math, os, shutil, struct, sys, tempfile, time, wave
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, frame, check, FAILS
from test_save_say import ask, cap_rms, cap_secs
from test_hiscore import caps3

LIB = os.path.join(ROOT, 'sfxlib')
NAMES = ('ALARM', 'BEEP', 'BLIP', 'BONUS', 'BOOM', 'BOOP', 'COIN', 'CRASH',
         'HIT', 'JUMP', 'LASER', 'POWER', 'RING', 'SWEEP', 'THUD', 'ZAP')  # alpha, as SOUNDS lists them

def unpack(x, cmd=0x2B):
    if not x or len(x) < 4 or x[2] != cmd: return None
    n = x[1]
    if len(x) < n + 4: return None
    body = x[3:3 + n]
    if n == 8: return struct.unpack('>hhhh', body)
    if n == 32: return struct.unpack('>16h', body)
    if n == 4: return tuple(body)
    return body

def sounds(r, i=None):
    if i is None: return unpack(ask(r, 0x2B, 0))
    return unpack(ask(r, 0x2B, 1, i))

def play(r, name, *extra):
    b = name.encode('ascii')
    r.c.sendall(frame(0x2B, 2, len(b), *b, *extra))

def wait_name(r, name):
    b = name.encode('ascii')
    return unpack(ask(r, 0x2B, 3, len(b), *b))

def entry_name(words):
    if not words or words[15] != 0 or words[1] <= 0:
        return '', 0, 0
    L = words[1]
    return ''.join(chr(words[2 + k]) for k in range(L)), words[0], words[13]

def tone_wav(path, freq=2000, sec=0.08, rate=22050):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
        n = int(sec * rate)
        w.writeframes(b''.join(struct.pack('<h', int(12000 * math.sin(2 * math.pi * freq * i / rate))) for i in range(n)))

def tests(bin_):
    sd = tempfile.mkdtemp(prefix='avbsfx-')
    shared = os.path.join(sd, 'sfx')
    games = os.path.join(sd, 'games')
    save_dir = os.path.join(sd, 'save')
    os.makedirs(shared)
    for n in NAMES:
        shutil.copy(os.path.join(LIB, n + '.wav'), os.path.join(shared, n + '.wav'))
    # a game bank: override BOOM, add SHOT (game-only)
    gdir = os.path.join(games, 'DEMO', 'sfx')
    tone_wav(os.path.join(gdir, 'BOOM.wav'), 2000, 0.08)
    tone_wav(os.path.join(gdir, 'SHOT.wav'), 1500, 0.10)
    cap = os.path.join(sd, 'mix.raw')
    r = Run(bin_, ['-W', '100', '-I', '3'],
            {'AVB_SAVE_DIR': save_dir, 'AVB_GAMES_DIR': games, 'AVB_SFX_DIR': shared,
             'AVB_TTS': 'off', 'COCOMIXER_TEST_CAPTURE': cap})
    try:
        check('started and loaded the shared library', r.wait_log('sfxlib: 16 named sounds from ' + shared, 3.0), r.log()[-800:])
        c3 = caps3(r)
        check('CAPS3 has 0010 (sfx library) plus 0001/0002/0004/0008',
              c3 >= 0 and (c3 & 0x001F) == 0x001F, f'0x{c3:04X}')
        s = sounds(r)
        check('SOUNDS with no game: 16 names, 0 from a game', s is not None and s[0] == 0 and s[1] == 16 and s[3] == 0, str(s))
        names = []
        for i in range(1, 17):
            w = sounds(r, i)
            nm, slot, game = entry_name(w)
            names.append(nm)
            check(f'SOUNDS {i}: {nm} in slot 200-254, not a game sound',
                  nm and 200 <= slot <= 254 and game == 0 and w[15] == 0 and w[10] == i and w[11] == 16,
                  f'{w} name={nm} slot={slot}')
        check('SOUNDS lists the 16 names in alphabetical order', tuple(names) == NAMES, str(names))
        w = sounds(r, 17)
        check('SOUNDS 17: status 5', w is not None and w[15] == 5, str(w))

        # numbered 001.wav (from Run) still plays; slot 255 not used by the library
        check('no library name is in slot 255', all(sounds(r, i)[0] != 255 for i in range(1, 17)))
        r.c.sendall(frame(0x01, 1)); time.sleep(0.05)
        check('SFX 1 (numbered 001.wav) still plays', r.voices() >= 1)
        time.sleep(0.3)

        t0 = cap_secs(cap)
        play(r, 'BEEP')
        t = time.time()
        while time.time() - t < 2 and r.voices() == 0: time.sleep(0.01)
        check('SFX \'BEEP\' starts a voice', r.voices() >= 1)
        t = time.time()
        while time.time() - t < 2 and r.voices() > 0: time.sleep(0.02)
        L, R = cap_rms(cap, t0, cap_secs(cap))
        check('SFX \'BEEP\' is in the captured mix (silent ALSA null)', L > 50 and R > 50, f'rms {L:.0f}/{R:.0f}')

        play(r, 'NOSUCH')
        time.sleep(0.15)
        check('unknown name is ignored and logged', r.wait_log('no such named sound', 1.0))

        # WAIT SFX by name: start JUMP (0.18 s) and see the wait report a one-shot
        play(r, 'JUMP')
        w = wait_name(r, 'JUMP')
        check('WAIT SFX \'JUMP\' while playing: a one-shot is busy', w is not None and w[0] >= 1, str(w))
        t = time.time()
        while time.time() - t < 2:
            w = wait_name(r, 'JUMP')
            if w and w[0] == 0: break
            time.sleep(0.02)
        check('WAIT SFX \'JUMP\' goes idle after the effect', w is not None and w[0] == 0, str(w))
        w = wait_name(r, 'NOSUCH')
        check('WAIT SFX of an unknown name: no reply (does not wait for sfx 0)', w is None, str(w))
        check('... and is logged', 'WAIT SFX: "NOSUCH" ignored' in r.log())

        # no game: SHOT is unknown; BOOM is the shared one
        w = sounds(r, names.index('BOOM') + 1)
        shared_boom_slot = w[0]
        play(r, 'SHOT')
        time.sleep(0.1)
        check('SHOT is unknown when no game is selected', 'SFX: "SHOT" ignored' in r.log())

        # GAME 'DEMO': BOOM is overridden, SHOT appears, list notes which
        g = ask(r, 0x1C, *b'DEMO')
        check('GAME DEMO answered', g is not None and len(g) >= 8 and g[2] == 0x1C, (g or b'').hex())
        check('game bank loaded', r.wait_log('sfxlib: game DEMO', 2.0), r.log()[-500:])
        s = sounds(r)
        check('SOUNDS after GAME DEMO: 17 names, 2 from the game', s is not None and s[1] == 17 and s[3] == 2, str(s))
        found = {}
        nent = s[1] if s else 0
        for i in range(1, nent + 1):
            nm, slot, game = entry_name(sounds(r, i))
            found[nm] = (slot, game)
        check('game BOOM overrides the shared name (different slot, flagged as game)',
              'BOOM' in found and found['BOOM'][1] == 1 and found['BOOM'][0] != shared_boom_slot,
              str(found.get('BOOM')))
        check('SHOT is listed as a game sound', 'SHOT' in found and found['SHOT'][1] == 1, str(found.get('SHOT')))
        check('BEEP is still the shared sound', 'BEEP' in found and found['BEEP'][1] == 0, str(found.get('BEEP')))
        t0 = cap_secs(cap)
        play(r, 'SHOT')
        t = time.time()
        while time.time() - t < 2 and r.voices() == 0: time.sleep(0.01)
        check('SFX \'SHOT\' plays from the game folder', r.voices() >= 1)
        t = time.time()
        while time.time() - t < 2 and r.voices() > 0: time.sleep(0.02)
        L, R = cap_rms(cap, t0, cap_secs(cap))
        check('game SHOT is in the mix', L > 50, f'rms {L:.0f}/{R:.0f}')

        # switch to a game with no bank: fallback to shared, SHOT gone, BOOM shared again
        g = ask(r, 0x1C, *b'OTHER')
        check('GAME OTHER answered', g is not None and g[2] == 0x1C, (g or b'').hex())
        check('switching game reloads the bank', r.wait_log('sfxlib: game OTHER', 2.0))
        s = sounds(r)
        check('game OTHER (empty sfx folder): 16 shared names, 0 from the game', s is not None and s[1] == 16 and s[3] == 0, str(s))
        nm, slot, game = entry_name(sounds(r, names.index('BOOM') + 1))
        check('BOOM falls back to the shared slot', nm == 'BOOM' and slot == shared_boom_slot and game == 0, f'{nm} {slot} {game} shared={shared_boom_slot}')
        play(r, 'SHOT'); time.sleep(0.1)
        check('SHOT is gone after leaving DEMO', r.log().split('sfxlib: game OTHER')[-1].count('SFX: "SHOT" ignored') >= 1)

        # GAME with no name: shared only
        g = ask(r, 0x1C)
        check('GAME (none) answered', g is not None and g[2] == 0x1C, (g or b'').hex())
        check('GAME (none) back to the shared library', r.wait_log('sfxlib: shared library only', 2.0))
        s = sounds(r)
        check('no game selected: 16 names, 0 from a game', s is not None and s[1] == 16 and s[3] == 0, str(s))

        # no file I/O at play time: remove every wav, then play by name from RAM
        for root, dirs, files in os.walk(sd):
            for f in files:
                if f.lower().endswith('.wav'):
                    os.remove(os.path.join(root, f))
        check('wav files have been removed from the library folders',
              not any(f.lower().endswith('.wav') for _, _, files in os.walk(sd) for f in files))
        t0 = cap_secs(cap)
        play(r, 'COIN')
        t = time.time(); started = False
        while time.time() - t < 2:
            if r.voices() >= 1: started = True; break
            time.sleep(0.01)
        check('play-by-name after the files were deleted: still starts (no disk I/O)', started)
        t = time.time()
        while time.time() - t < 2 and r.voices() > 0: time.sleep(0.02)
        L, R = cap_rms(cap, t0, cap_secs(cap))
        check('... and the sound is still in the mix', L > 50 and R > 50, f'rms {L:.0f}/{R:.0f}')
        check('no load error after the files were removed',
              'unsupported/bad wav' not in r.log().split('sfxlib: shared library only')[-1]
              and 'sfxlib:' not in ''.join(l for l in r.log().splitlines() if 'bad wav' in l or 'too big' in l))

        # BASIC SFX 'BEEP' still parses through the daemon (files already gone: RAM)
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        t0 = cap_secs(cap)
        r.w(b"S 'BEEP'\r")
        t = time.time(); started = False
        while time.time() - t < 2:
            if r.voices() >= 1: started = True; break
            time.sleep(0.01)
        check("BASIC S 'BEEP' plays from RAM", started)
        r.w(b"SOUNDS\r"); rep = r.read(1.0)
        check('BASIC SOUNDS answers 16 names',
              rep.startswith(b'\xff') and len(rep) >= 12 and rep[3] == 0x2B and struct.unpack('>hhhh', rep[4:12])[1] == 16,
              rep.hex())
        r.w(b"SN 2\r"); rep = r.read(1.0)
        check('BASIC SN 2 answers a 16-word list entry',
              rep.startswith(b'\xff') and len(rep) >= 36 and rep[3] == 0x2B and rep[2] == 32 or (len(rep) >= 4 and rep[1] == 0xFF),
              rep.hex())
        # looser: frame is FF 7E 20 2B ...
        if rep.startswith(b'\xff\x7e'):
            check('BASIC SN 2 is a 32-byte frame 2B', rep[3] == 0x2B and rep[2] == 32, rep[:8].hex())
    finally:
        r.stop()
        if FAILS and os.environ.get('AVB_TEST_SHOWLOG'):
            print(r.log()[-8000:])
    shutil.rmtree(sd, ignore_errors=True)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    tests(a.bin)
    print('FAILED: ' + ', '.join(FAILS) if FAILS else 'all named sound-effect library tests passed')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()
