#!/usr/bin/env python3
"""Run daemon regressions without touching production UART/audio/socket.

Each run owns a daemon, pseudo-terminal and unique control socket. ALSA null is
paced by COCOMIXER_TEST_PACE; no speakers are opened. No process discovery/killing,
fixed socket, sudo, or system service commands are used.
"""
import argparse
import os
from pathlib import Path
import pty
import signal
import socket
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def wait_ready(process, sock, timeout=30):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if process.poll() is not None:
            raise RuntimeError(f'test daemon exited with status {process.returncode}')
        if sock.exists():
            try:
                with socket.socket(socket.AF_UNIX) as s:
                    s.settimeout(.2)
                    s.connect(str(sock))
                    s.sendall(bytes.fromhex('aa 2b 00 d5'))
                    if s.recv(6) == bytes.fromhex('aa 2b 02 00 05 dc'):
                        return
            except OSError:
                pass
        time.sleep(.05)
    raise RuntimeError('test daemon did not answer before timeout')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--daemon', type=Path, default=ROOT / 'avbangerd')
    ap.add_argument('--base', type=Path, default=ROOT,
                    help='read-only assets directory containing songs/sfx/music')
    ap.add_argument('--bank', type=Path, help='calibrated DLS bank override (-G)')
    ap.add_argument('--live-bank', type=Path, help='live-MIDI bank override (-F)')
    ap.add_argument('--log-dir', type=Path, help='new directory for logs')
    ap.add_argument('--quick', action='store_true', help='reduce protocol/CPU iterations')
    ap.add_argument('--only', nargs='+', choices=('proto', 'midi', 'avbdrv', 'sbdrv', 'song', 'game'),
                    help='run only these suites in a fresh isolated daemon')
    args = ap.parse_args()
    if args.only:   # 'sbdrv' = old name of the avbdrv suite (renamed Nov 14, 2026)
        args.only = ['avbdrv' if o == 'sbdrv' else o for o in args.only]
    daemon, base = args.daemon.resolve(), args.base.resolve()
    if not daemon.is_file():
        ap.error(f'build daemon first: {daemon}')
    if args.log_dir:
        args.log_dir.mkdir(parents=True, exist_ok=False)
        run = args.log_dir.resolve()
    else:
        run = Path(tempfile.mkdtemp(prefix='av_banger-test-'))
    sock = run / 'control.sock'
    if len(str(sock).encode()) >= 100:
        ap.error('log directory path is too long for a UNIX-domain socket')
    master, slave = pty.openpty()
    env = os.environ.copy()
    env['COCOMIXER_TEST_PACE'] = '1'
    cmd = [str(daemon), '-d', os.ttyname(slave), '-b', '38400', '-B', str(base),
           '-D', 'null', '-s', str(sock), '-S', '1', '-R', '0', '-K', '-X', '0.5']  # legacy 0.5 suite
    if args.bank:
        cmd.extend(('-G', str(args.bank.resolve())))
    if args.live_bank:
        cmd.extend(('-F', str(args.live_bank.resolve())))
    process = None
    log = (run / 'daemon.log').open('w')
    try:
        process = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=log,
                                   stderr=subprocess.STDOUT, env=env,
                                   start_new_session=True)
        print(f'Isolated daemon PID {process.pid}; logs {run}', flush=True)
        wait_ready(process, sock)
        tests = [
            ['test_proto.py', '--fd', str(master), '-n', '100' if args.quick else '300'],
            ['test_midi.py', str(sock), '--pid', str(process.pid), '--log', str(run / 'daemon.log'),
             '--secs', '2' if args.quick else '5'],
            ['test_avbdrv.py', str(sock)],
            ['test_song.py', str(sock), '--wait', '30'],
            ['test_game.py', str(sock), '--wait', '30'],
        ]
        for test in tests:
            if args.only and test[0][5:-3] not in args.only:
                continue
            print(f'== {test[0]}', flush=True)
            subprocess.run([sys.executable, str(ROOT / 'tools' / test[0]), *test[1:]],
                           check=True, timeout=100, pass_fds=(master,), env=env)
        print('ALL ISOLATED DAEMON REGRESSIONS PASSED', flush=True)
    finally:
        # Only the process group this runner created is stopped.
        if process is not None and process.poll() is None:
            os.killpg(process.pid, signal.SIGTERM)
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait(timeout=5)
        log.close()
        os.close(master)
        os.close(slave)
        sock.unlink(missing_ok=True)
        print(f'Logs retained: {run}', flush=True)


if __name__ == '__main__':
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
        print(f'FAIL: {exc}', file=sys.stderr)
        sys.exit(1)
