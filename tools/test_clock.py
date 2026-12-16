#!/usr/bin/env python3
"""test_clock.py - DATE / TIME / CLOCK (frame 1F, CAPS3 0002) through the real avbangerd (silent).
GPL-2.0-or-later.

Private daemons (ALSA null, never played) on a pseudo-terminal, as test_save_say.py / test_hiscore.py.

  python3 tools/test_clock.py [--bin ./avbangerd]
"""
import argparse, os, struct, sys, time
from datetime import datetime
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, check, FAILS
from test_save_say import ask
from test_hiscore import caps3

def clock_words(r, kind):
    x = ask(r, 0x1F, kind)
    if kind == 0:
        if len(x) != 20 or x[2] != 0x1F: return None  # 7E len cmd + 16 + sum
        return struct.unpack('>8h', x[3:19])
    if len(x) != 12 or x[2] != 0x1F: return None
    return struct.unpack('>4h', x[3:11])

def tests(bin_):
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_TTS': 'off'})
    try:
        c3 = caps3(r)
        check('CAPS3 has 0800 (minimap)', c3 >= 0 and bool(c3 & 0x0800), f'0x{c3:04X}')
        check('CAPS3 has 0002 (CLOCK) and 0001 (GAME)', c3 >= 0 and (c3 & 0x0003) == 0x0003, f'0x{c3:04X}')
        # no reply for a bad kind / wrong length
        x = ask(r, 0x1F, 3)
        check('kind 3: no reply (or not a 1F answer)', not x or (len(x) >= 3 and x[2] != 0x1F) or len(x) < 3, x.hex() if x else 'empty')
        x = ask(r, 0x1F)
        check('no kind byte: no reply', not x or (len(x) >= 3 and x[2] != 0x1F) or len(x) < 3, x.hex() if x else 'empty')

        def snap():
            # Read all three, then Python local time; allow the second to roll during the query.
            ck = clock_words(r, 0)
            da = clock_words(r, 1)
            tm = clock_words(r, 2)
            now = datetime.now().astimezone()
            return ck, da, tm, now

        ck, da, tm, now = snap()
        check('CLOCK answers 8 words', ck is not None and len(ck) == 8, str(ck))
        check('DATE answers 4 words', da is not None and len(da) == 4, str(da))
        check('TIME answers 4 words', tm is not None and len(tm) == 4, str(tm))
        if ck is None or da is None or tm is None:
            return

        # Allow a 2-second window: query again if the first snap was on a second boundary.
        # datetime.weekday() is Mon=0; tm_wday / the reply is Sun=0: (weekday()+1)%7.
        ok_date = ok_time = ok_clock = ok_tz = False
        t0 = time.time()
        while time.time() - t0 < 3:
            n = datetime.now().astimezone()
            # also accept the second before/after
            cands = [n]
            # rebuild candidates from timestamps
            for off in (-2, -1, 0, 1, 2):
                cands.append(datetime.fromtimestamp(n.timestamp() + off).astimezone())
            wday = lambda d: (d.weekday() + 1) % 7  # 0=Sun
            ok_date = any(da[0] == d.year and da[1] == d.month and da[2] == d.day and da[3] == wday(d) for d in cands)
            ok_time = any(tm[0] == d.hour and tm[1] == d.minute and tm[2] == d.second and tm[3] == wday(d) for d in cands)
            ok_clock = any(ck[0] == d.year and ck[1] == d.month and ck[2] == d.day and ck[3] == wday(d)
                           and ck[4] == d.hour and ck[5] == d.minute and ck[6] == d.second for d in cands)
            off_min = int(n.utcoffset().total_seconds() // 60)
            ok_tz = ck[7] == off_min
            if ok_date and ok_time and ok_clock and ok_tz:
                break
            ck, da, tm, now = snap()
            if ck is None:
                break
        check('DATE year/month/day/weekday (0=Sun) match localtime', ok_date, f'{da} vs {datetime.now().astimezone()}')
        check('TIME hour/minute/second/weekday match localtime', ok_time, f'{tm} vs {datetime.now().astimezone()}')
        check('CLOCK 8 words match localtime (date+time)', ok_clock, f'{ck} vs {datetime.now().astimezone()}')
        off_min = int(datetime.now().astimezone().utcoffset().total_seconds() // 60)
        check(f'CLOCK tz offset is {off_min} minutes from UTC (Pi/local zone)', ok_tz, f'got {ck[7] if ck else None}, want {off_min}')
        if ck:
            check('CLOCK hour 0-23, minute/second 0-59, weekday 0-6, month 1-12',
                  0 <= ck[4] <= 23 and 0 <= ck[5] <= 59 and 0 <= ck[6] <= 59 and 0 <= ck[3] <= 6
                  and 1 <= ck[1] <= 12 and 1 <= ck[2] <= 31 and ck[0] >= 2020,
                  str(ck))
            check('DATE is CLOCK year/month/day/weekday', da == ck[:4], f'{da} vs {ck[:4]}')
            # TIME can tick one second later than the CLOCK snapshot in the same snap()
            same_t = tm == (ck[4], ck[5], ck[6], ck[3])
            tsec = ck[4]*3600 + ck[5]*60 + ck[6]
            usec = tm[0]*3600 + tm[1]*60 + tm[2]
            check('TIME is CLOCK hour,minute,second,weekday (within 2 s)',
                  same_t or (tm[3] == ck[3] and abs(usec - tsec) <= 2),
                  f'{tm} vs {ck}')
    finally:
        r.stop()

if __name__ == '__main__':
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
    a = ap.parse_args()
    tests(a.bin)
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)
