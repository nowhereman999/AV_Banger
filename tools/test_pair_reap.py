#!/usr/bin/env python3
"""test_pair_reap.py - run_argv() in src/pair.c must always reap its child (no bluetoothctl zombies).
2 Dec 2026: the Pi's cocomixerd (pid 44004) had 80 zombie bluetoothctl children after 17 h. run_argv() set
done=1 on pipe EOF and then skipped waitpid() when the child had closed its stdout but not exited yet.
This test cuts run_argv() out of src/pair.c (the real code), compiles it with a small driver and runs
children that close stdout before they exit, exit at once, print and exit, and time out. After every call
there must be no child left (waitpid(-1) = ECHILD) and the exit status must be right.
GPL-2.0-or-later.   python3 tools/test_pair_reap.py [--src src/pair.c] [--expect-fail]
"""
import os, re, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = sys.argv[sys.argv.index('--src') + 1] if '--src' in sys.argv else os.path.join(ROOT, 'src', 'pair.c')
text = open(src).read()
m = re.search(r'^static int run_argv\(.*?^}\n', text, re.S | re.M)
if not m: print('FAIL run_argv() not found'); sys.exit(1)
driver = r'''
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
%s
static int left(void) { int st; pid_t p = waitpid(-1, &st, WNOHANG); return !(p < 0 && errno == ECHILD); }
int main(void)
{
    struct { const char *name, *cmd; unsigned to; int want; const char *out; } t[] = {
        { "child closes stdout, then exits after 300 ms", "exec >&- 2>&-; sleep 0.3; exit 3", 5, 3, "" },
        { "child prints, closes stdout, exits after 200 ms", "echo hello; exec >&- 2>&-; sleep 0.2", 5, 0, "hello\n" },
        { "child exits at once", "exit 7", 5, 7, "" },
        { "child prints and exits", "echo Paired: yes", 5, 0, "Paired: yes\n" },
        { "child times out (killed, reaped)", "sleep 30", 1, -2, "" },
    };
    int fails = 0;
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        for (int rep = 0; rep < 5; rep++) {
            char out[256]; char *av[] = { "sh", "-c", (char *)t[i].cmd, NULL };
            int rc = run_argv(out, sizeof out, t[i].to, av);
            int z = left();
            int ok = !z && rc == t[i].want && !strcmp(out, t[i].out);
            if (!ok || rep == 0) printf("%%s %%s (rep %%d): rc=%%d want=%%d out=%%s zombie_or_child_left=%%d\n",
                                        ok ? "PASS" : "FAIL", t[i].name, rep, rc, t[i].want, ok ? "ok" : out, z);
            if (!ok) { fails++; while (waitpid(-1, NULL, 0) > 0) {} }
        }
    }
    printf(fails ? "SOME FAILED (%%d)\n" : "ALL PASS\n", fails);
    return fails != 0;
}
''' % m.group(0)
d = tempfile.mkdtemp(prefix='avb-reap-'); c = os.path.join(d, 't.c'); b = os.path.join(d, 't')
open(c, 'w').write(driver)
r = subprocess.run(['cc', '-O2', '-Wall', '-o', b, c], capture_output=True, text=True)
if r.returncode: print('FAIL compile\n' + r.stderr); sys.exit(1)
r = subprocess.run([b], capture_output=True, text=True, timeout=120); print(r.stdout, end='')
failed = r.returncode != 0
if '--expect-fail' in sys.argv:
    print('OK: the old code leaves children (expected)' if failed else 'UNEXPECTED: old code passed'); sys.exit(0 if failed else 1)
sys.exit(1 if failed else 0)
