#!/usr/bin/env python3
"""Paced PCM worker/transport regression. Usage: test_song_worker.py BANK."""
import argparse, os, pathlib, shlex, struct, subprocess, sys, tempfile
root=pathlib.Path(__file__).resolve().parents[1]
ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('bank')
ap.add_argument('--song',type=pathlib.Path,help='Run an actual MIDI file at real-time speed instead of the transport fixture')
ap.add_argument('--seconds',type=int,default=310)
a=ap.parse_args()
if a.seconds<=0: ap.error('--seconds must be positive')
bank=str(pathlib.Path(a.bank).resolve(strict=True))
env=dict(os.environ)
env['PKG_CONFIG_PATH']=str(root/'deps/fluidsynth/lib/pkgconfig')+':'+env.get('PKG_CONFIG_PATH','')
flags=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','fluidsynth'],env=env,text=True))
with tempfile.TemporaryDirectory(prefix='song-worker-') as temp:
 p=pathlib.Path(temp)
 tr=bytes.fromhex('00 ff 51 03 07 a1 20 00 c0 00 00 90 3c 64 8b 20 80 3c 00 83 60 ff 2f 00')
 (p/'001.mid').write_bytes(a.song.read_bytes() if a.song else b'MThd'+struct.pack('>IHHH',6,0,1,480)+b'MTrk'+struct.pack('>I',len(tr))+tr)
 subprocess.run([*shlex.split(os.environ.get('CC','cc')),'-O2','-Wall','-Wextra','-Werror','-std=gnu11','-pthread','-I'+str(root/'src'),str(root/'tools/mixtest/songworkertest.c'),*[str(root/'src'/f) for f in ('song.c','vlc_song_engine.c','midi_schedule.c','sfbank.c')],*flags,*['-Wl,-rpath,'+f[2:] for f in flags if f.startswith('-L')],'-lm','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test'),str(p),bank,*([str(a.seconds)] if a.song else [])],check=True,timeout=a.seconds+45 if a.song else 45)
