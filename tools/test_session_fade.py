#!/usr/bin/env python3
"""test_session_fade.py - RESET puts the HDMI screen back to its default state (not faded, scene gone), so a program that
ends with FADE OUT does not leave the next program a black screen.
GPL-2.0-or-later. Real avbangerd + real avbvideo renderer (SDL dummy), no emulator, no sound, ~15 s.

2026-12-02: AVBSCENE ran fine, then "it just shows a black screen". AVBSCENE ends FADE OUT 60 + RESET; RESET is
link-level, so the renderer kept the fade; the next run's BEGIN:MODE 2 line (the only thing that clears it) was lost
while the Pi switched from the 600-baud AVBHELLO session to 9600 (journal 16:13:51; the renderer ring shows run 2 starting at
the palette BEGIN). The daemon now sends VRESET on a RESET line (and FADE IN 0 + TINT OFF when a new BASIC session begins).
Frame checks: after FADE OUT 60, RESET and the next program's start the screen is the default one (the old scene is gone: ~0% lit)
AND not faded (a disc drawn without any MODE/FADE IN shows). The old daemon fails (nothing shows); a daemon that only clears the
fade at the session start fails too (the old scene is still there).

  test_session_fade.py [--daemon PATH]      (PATH = an older avbangerd: the test must then FAIL)"""
import argparse, os, shutil, subprocess, sys, time
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, os.path.join(ROOT, 'tools'))
from test_basic_daemon import Run
from PIL import Image
ap = argparse.ArgumentParser(); ap.add_argument('--daemon', default=os.path.join(ROOT, 'avbangerd')); ap.add_argument('--keep', default='/tmp/session-fade')
a = ap.parse_args()
OUT = a.keep; shutil.rmtree(OUT, ignore_errors=True); os.makedirs(OUT + '/pic')
SCENE = ['BEGIN:MODE 2:CLS 100:BORDER 0:DCLS:LAYER 5,1:COMMIT',
         'BEGIN', 'PALETTE 100 , 5 , 8 , 45 ', 'PALETTE 150 , 255 , 210 , 90 ', 'COMMIT',
         'COLOR 100:FILL 0,0,320,180,3', 'COLOR 150:DISC 160,90,40']
shm = '/avbfade-%d' % os.getpid()
env = {'AVB_LOG_BASIC': '1', 'AVB_TTS': 'off', 'AVB_PIC_DIR': os.path.abspath(OUT + '/pic')}
r = Run(a.daemon, ['-W', '100', '-X', '1', '-v', shm], env); time.sleep(0.5)
rend = subprocess.Popen([ROOT + '/build/avbvideo', '--shm', shm, '--bank', ROOT + '/testassets/video', '--grab', OUT],
    env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', AVB_PIC_DIR=os.path.abspath(OUT + '/pic')), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
def send(l): r.w(l.encode() + b'\r'); time.sleep(0.05); r.read(0.01)
def burst(): r.w(b'\x80\xff\x00\x00\xf8'); assert r.wait_log('link: BASIC 9600', 3), r.log()[-300:]   # a new program: AUTO -> BASIC detected
def lit(label):
    before = set(os.listdir(OUT)); r.w(b'GRAB\r')
    for _ in range(60):
        time.sleep(0.1); new = sorted(set(os.listdir(OUT)) - before - {'pic'})
        if new and new[-1].lower().endswith('.png'):
            time.sleep(0.2); p = '%s/%s.png' % (OUT, label); os.rename('%s/%s' % (OUT, new[-1]), p)
            px = list(Image.open(p).convert('RGB').getdata()); return sum(1 for q in px if max(q) > 8) / len(px)
    raise SystemExit('FAIL: no GRAB frame for %s: %s' % (label, r.log()[-300:]))
ok = True
try:
    burst(); time.sleep(0.3)
    for l in SCENE: send(l)
    time.sleep(1.0); f1 = lit('1_scene')
    send('FADE OUT 60'); time.sleep(2.0); f2 = lit('2_faded_out')          # what AVBSCENE does on a key: FADE OUT 60, RESET
    send('RESET'); time.sleep(0.5)
    burst(); time.sleep(0.5)                                              # the next program starts; it has sent nothing yet
    f3 = lit('3_next_program_started')
    send('COLOR 63:DISC 160,90,40'); time.sleep(0.7); f4 = lit('4_disc_after_reset')   # drawn with no MODE and no FADE IN
finally:
    rend.terminate(); r.p.terminate()
print('scene %.0f%% lit; after FADE OUT 60 %.0f%%; after RESET + next program start %.1f%%; disc drawn then %.1f%%' % (100 * f1, 100 * f2, 100 * f3, 100 * f4))
ok = f1 > 0.5 and f2 < 0.01 and f3 < 0.01 and f4 > 0.02
print('PASS RESET gives the default, un-faded screen' if ok else 'FAIL RESET did not give the default un-faded screen (%s)' % ('old scene still there' if f3 >= 0.01 else 'still faded: a drawn disc is invisible'))
sys.exit(0 if ok else 1)
