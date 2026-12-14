#!/usr/bin/env python3
"""The live HDMI renderer must hide SDL's default cursor; CoCoWar's windowed pointer stays."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
main = (root / "avbvideo/main.c").read_text()
pointer = (root / "avbvideo/pointer.c").read_text()

def fail(msg):
    print("FAIL:", msg)
    sys.exit(1)

live = re.search(r"static int live\(.*?\n\{(.*?)\n    while \(!quit\)", main, re.S)
if not live:
    fail("live() not found in avbvideo/main.c")
body = live.group(1)
if "SDL_CreateWindow" not in body:
    fail("SDL_CreateWindow missing from live()")
hide = body.find("SDL_ShowCursor(SDL_DISABLE)")
create = body.find("SDL_CreateWindow")
if hide < 0:
    fail("live() does not call SDL_ShowCursor(SDL_DISABLE)")
if hide < create:
    fail("SDL_ShowCursor(SDL_DISABLE) is before SDL_CreateWindow")

if "SDL_ShowCursor(SDL_ENABLE)" not in pointer:
    fail("pointer.c lost SDL_ShowCursor(SDL_ENABLE) for the CoCoWar windowed leave/focus path")
if "fd<0" not in pointer:
    fail("pointer.c must no-op when COCOWAR_POINTER_FD is unset")

src = r'''
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <stdio.h>
int main(void)
{
    if (SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *w = SDL_CreateWindow("AV_Banger",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 960, 600, 0);
    if (!w) {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_ShowCursor(SDL_DISABLE);
    int q = SDL_ShowCursor(SDL_QUERY);
    SDL_DestroyWindow(w);
    SDL_Quit();
    if (q != SDL_DISABLE) {
        fprintf(stderr, "cursor still visible (%d)\n", q);
        return 1;
    }
    printf("hdmi cursor hidden\n");
    return 0;
}
'''

cflags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "sdl2"], text=True).split()
ok = False
errors = []
for driver in ("dummy", "offscreen"):
    with tempfile.TemporaryDirectory() as tmp:
        c_path = Path(tmp) / "cursor.c"
        bin_path = Path(tmp) / "cursor"
        c_path.write_text(src)
        compile_cmd = ["cc", str(c_path), "-o", str(bin_path)] + cflags
        r = subprocess.run(compile_cmd, capture_output=True, text=True)
        if r.returncode != 0:
            errors.append(f"compile {driver}: {r.stderr.strip()}")
            continue
        env = os.environ.copy()
        env["SDL_VIDEODRIVER"] = driver
        r = subprocess.run([str(bin_path)], capture_output=True, text=True, env=env)
        if r.returncode == 0 and "hdmi cursor hidden" in r.stdout:
            ok = True
            print(f"runtime {driver}: {r.stdout.strip()}")
            break
        errors.append(f"run {driver} rc={r.returncode} stdout={r.stdout!r} stderr={r.stderr!r}")

if not ok:
    fail("SDL cursor query failed: " + " | ".join(errors))

print("PASS")
