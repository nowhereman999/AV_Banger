# Guarded Fast BASIC — CoCo 1 and 2

Normal speed is the default. After loading the matching updated MIRROR disk:

```basic
RUN"MIRROR"
RUN"FAST"
RUN"MIRTEST"
```

The Meteor game is an optional separate build. Use `RUN"NORMAL"` to select normal speed
before running it again. MIRTEST options 5 and 6 select the same modes; option 1
runs 100 CLOCK queries. RUN loads a program, so save an edited BASIC program
before loading FAST, NORMAL, MIRTEST, or MIRROR.

Fast BASIC selects SAM R0 ($FFD7 / POKE 65495,0) with R1 clear. ROM accesses
can run faster while RAM remains at the normal rate. This is an opt-in mode for
compatible CoCo 1/2 hardware, not a promise that the whole game runs twice as fast.
The Pi's animations retain their existing speed. CoCo 1 remains at 38400 baud;
CoCo 2 remains at 57600. Do not use the CoCo 3 full-speed POKE on these machines.

Every helper query and HELLO clears R0 before the complete flush/transmit/receive
transaction and restores the selected mode afterward, preserving returned flags
and registers. The existing UART emitter, early-reply handoff, checksums and
receive timing are unchanged. This guard applies to PRINT #-2, mirror updates,
CLOCK, and game commands through the helper; it does not guard other cassette or
third-party serial routines.

The selection persists across END, Q and BREAK. NORMAL or helper removal restores
normal speed. Reloading MIRROR installs a fresh normal-speed helper. A failed
startup stays normal. FAST refuses to enable unless the updated helper is active.
CoCo 3 code and hardware are unchanged.

## Resident interface and memory

Existing BASE entry points remain compatible. New JMP entries are BASE+26 (FAST)
and BASE+29 (NORMAL); BASE+32 is the selected-mode byte (0/1), not the transient
wire clock. Programs can EXEC these entries without replacing their BASIC source.
Use only with this updated helper. The supplied FAST/NORMAL programs check the
new JMP entries and active flag before calling them.

| Model / RAM | BASE | FAST EXEC | NORMAL EXEC |
|---|---:|---:|---:|
| CoCo 1 16K | 12032 | 12058 | 12061 |
| CoCo 1 32/64K | 28416 | 28442 | 28445 |
| CoCo 2 16K | 11712 | 11738 | 11741 |
| CoCo 2 32/64K | 28096 | 28122 | 28125 |

The loader now reserves an additional 128 bytes below BASE, using
CLEAR 200,BASE-129. All earlier public mirror entry points retain their addresses.
Custom programs must preserve this prefix. Meteor's CLEAR already reserves enough;
its 358-byte METKEY ends at $6E65, below the new $6E80..$6EFF prefix. Its build
limit is now 384 bytes ($6D00..$6E7F), preventing future overlap.

## Validation, 7 December 2026

Real-ROM emulator tests pass on all six model/RAM builds: normal and fast editing,
LIST/CLOCK/mirror; fast INPUT/backspace, arrays/SAVE/LOAD, CLOCK100, removal,
reload, peer reboot/offline, bounded startup retry, absent peer, foreign-hook
ownership, 50 alternating FAST/NORMAL CLOCK pairs, and return to NORMAL.
A SAM audit records actual fast ROM cycles, selected-mode restoration, and zero
RAM serial-driver accesses to $FF20/$FF22 with the wrong rate. ROM video accesses
to the shared PIA port are excluded from that serial assertion.

CoCo 1 ECB1.0 also passes deliberately early reply phases 0, 90 and 512 cycles
at all three RAM sizes. Meteor's physical matrix-key test passes in both modes:
A/D steering and release, SPACE shooting, collision/score queries and Q back to
mirror, with device and mode state preserved. CoCo 3 core output is byte-identical.

The existing BREAK harness did not reach its completion trap at either normal or
fast speed, including a physical-key diagnostic. It is not a passing automated
check; BREAK was verified on physical hardware instead. Hardware tests confirmed CoCo 1 Fast
`MIRTEST` PASS 100, acceptable Meteor play (with only a modest perceived speed
difference), and (8 Dec 2026) hardware BREAK during Meteor in Fast mode returning
cleanly to the text mirror with `LIST` and `MIRTEST` option 1 PASS 100. CoCo 2 Fast
hardware validation remains optional/pending. No ROM files are distributed.

Reproduce the rate audit with tools/prepare_speed12_audit.py on the local UART-enabled
XRoar tree, then tools/test_mirror12_rom.py with AVB_SPEED_AUDIT=1 and M12_SPEED=fast.
Set M12_CASE for the scenarios above. Keep emulator
builds isolated; the preparation script restores modified source files.

## CoCo 1 hardware check

1. Mount M1R32 (or the disk matching actual RAM), RUN"MIRROR", RUN"MIRTEST";
   press 1 and confirm PASS 100 at normal speed.
2. RUN"FAST", RUN"MIRTEST", press 1; confirm PASS 100 again.
3. With a separate Meteor build on M1R32, RUN"METEOR". Compare A/D response, release and SPACE; Q returns to text.
4. RUN"NORMAL", RUN"METEOR" and compare the same controls.
5. In Fast mode, test BREAK during a BASIC loop/game, typing/backspace and LIST;
   the text mirror should return and CLOCK should still work. After game BREAK,
   PRINT #-2,"STOP" stops its music. Re-run MIRROR if a session needs recovery.
6. Reboot only the Pi, then RUN"MIRROR" once and repeat CLOCK100. MIRROR starts
   normal; RUN"FAST" selects acceleration again.
