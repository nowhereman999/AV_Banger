#!/usr/bin/env python3
"""GPL-2.0-or-later. BASIC AUTO detection. No system power helper is linked."""
import ctypes as C
from test_basic import Basic, Sim, lib, run_actor, SETI

lib.avbmode_event_hook.argtypes = [C.c_void_p, SETI, C.c_void_p]
ACTIONS = {'REBOOT NOW': 4, 'POWEROFF NOW': 3}
counts = [0, 0]


class ShortPulse(Sim):
    def _pulse(self, ctx):
        self.pi.set(self.now + 1000, 0)
        self.pi.set(self.now + 1500, 1)


def check(speed, model, lines, want=None, start=37, simtype=Sim):
    events = []
    hook = SETI(lambda _, ev: events.append(ev) if ev in (3, 4) else None)
    sim = simtype(usb=model)
    lib.avbmode_event_hook(sim.m, hook, None)
    actor = Basic(lines, speed, start_ms=start)
    sim.run(start, [actor])
    run_actor(sim, actor, start + 2500)
    assert events == ([] if want is None else [want]), (
        speed, model, simtype, start, lines, events, sim.logs)
    if want is not None:
        assert actor.sent_lines == lines
    counts[int(want is not None)] += 1


def main():
    for speed in (600, 9600):
        for cmd, event in ACTIONS.items():
            for model in (None, 'exact', 'first', 'drop', 'late'):
                for start in (1, 37, 507):
                    check(speed, model, [cmd], event, start)
                check(speed, model, ['BASIC MODE', cmd], event)
            check(speed, 'exact', [cmd.lower()], event)
            if speed == 9600:
                check(speed, 'exact', [cmd], event, simtype=ShortPulse)
            word = cmd.split()[0]
            # Every one-byte omission and every truncated prefix, plus
            # attempts to smuggle the request into another command.
            bad = {cmd[:i] for i in range(1, len(cmd))}
            bad.update(cmd[:i] + cmd[i+1:] for i in range(len(cmd)))
            bad.update((word+' TEST', cmd+'!', cmd+' 1', cmd+':STOP',
                        'STOP:'+cmd, word+'NOW', 'NOW', cmd[2:], cmd[3:]))
            for line in sorted(bad):
                for model in (None, 'exact', 'first', 'drop', 'late', 'long'):
                    check(speed, model, [line])
                if speed == 9600:
                    check(speed, 'exact', [line], simtype=ShortPulse)
            # A severely lossy adapter must fail closed when the prefix
            # cannot be distinguished. BASIC MODE remains the fallback.
            check(speed, 'long', ['BASIC MODE', cmd], event)
            check(speed, 'exact', ['BASIC MODE', cmd[1:], cmd[2:], 'NOW'])
            check(speed, 'exact', [word, 'NOW'])
            check(speed, 'exact', ['', cmd[1:], cmd[2:]])
            check(speed, 'exact', ['REBOOT TEST', cmd[1:]])
    print(f'PASS: {counts[1]} exact single events, {counts[0]} rejected cases at 600/9600')


if __name__ == '__main__':
    main()
