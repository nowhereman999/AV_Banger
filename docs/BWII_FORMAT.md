# Bells & Whistles II (Bells and Whistles 2): file format and player model

Program: **"Steppin' Out With Bells and Whistles 2"** by Matthew A. Thompson, *THE RAINBOW*
Vol. 6 No. 11, **June 1987**, p. 58 (32K ECB, CoCo 1/2/3). Copyright 1987. The same files
were on RAINBOW ON DISK / ON TAPE for June 1987: `BW2`, `BW2COCO3` and the tunes `AXEL F` and
`ENTRTANR` (the June 1987 Rainbow On Disk index lists them).

Sources used:

- Color Computer Archive, `Disks/Music/Bells & Whistles II (The Rainbow).zip` → `bells.dsk`
  (RS-DOS): `BW2.BAS`, `BW2COCO3.BAS`, `BW2INIT.BAS`, `BW3INIT.BAS`, `AXEL F.BIN`, `ENTRTANR.BIN`.
- The June 1987 article (a scan of the issue, OCR), Figures 1 (memory map), 2 (frequency
  code table) and 4 (function keys).
- A disassembly of the driver. It is the 1,792 `DATA` bytes BASIC pokes to `$7900-$7FFF`
  (BASIC line 136). Tools: f9dasm, a reassembly with lwasm 4.24 and its cycle listing, and the MC6809 Python
  emulator in a throwaway venv, used only to check what the driver does.

None of the program's code, tables or tunes are in this repository. AV_Banger's player
(`src/cocomus.cpp`, `coco::BWII`) and `tools/coco2mid.py` are original code written from these
notes. The test tunes in `testassets/src/` are CC0, made by `gen_bwii_scale.py`.

Legend: **[V]** verified (byte-exact or sample-exact check, see *Evidence*), **[A]** taken from
the article or listing text, **[I]** inferred / modelled, not measured on a real CoCo.

## Memory map [A][V]

| Address | Content |
|---|---|
| `$2E00-$2EFF` | pitch table: 128 big-endian 16-bit phase steps (index = pitch code / 2) |
| `$2F00-$2FFF` | equalizer: 256 bytes, indexed by `step >> 8` (the editor sets bands 0-127) |
| `$3000-$37FF` | 8 waveforms × 256 unsigned bytes |
| `$3800-$3FFF` | 8 envelopes × 256 unsigned bytes (one byte per tempo tick) |
| `$4000-$78E4` | music: 2,913 five-byte blocks (0-2912) |
| `$7900-$7FFF` | driver (machine language from the listing's DATA lines) |

## Files [V]

The editor saves with `SAVEM` (disk) or `CSAVEM` (cassette), exec address 40999 (`$A027`)
(BASIC lines 64-69). A disk file is a single-segment DECB binary:
`00 lenH lenL loadH loadL <data> FF 00 00 A0 27`.

| Save option | Load address | Range | AV_Banger |
|---|---|---|---|
| 1) Music | `$4000` | `$4000` to end block + 9 | plays with the cold-start tables (below) |
| 2) Music+Config ("complete") | `$2E00` | `$2E00` to end block + 9 | plays with its own tables |
| 3) Config | `$2E00` | `$2E00-$3FFF` (len `$1200`) | refused (LOAD_FAIL: no music) |

"End block + 9" means a saved file has the end block (control byte 0) and one more block after it.
The article says the end pointer may be "one or two blocks higher", so the parser stops at the
first 0 control byte. Loading uses `LOADM name, offset`: 0 normally, `EB-M` for "append",
`$1300` (CoCo Composer) and `-$F22` (Music+) for the "odd files" imports. Those imports are other
programs' formats and are not read here. Cassette (`CSAVEM`) tapes have to be turned into a DECB
disk file first.

## Blocks [V]

Five bytes: a control byte, then one byte for each of voices 1-4.

| Control | Meaning |
|---|---|
| `01-FC` | **note block**: the control byte is the length in tempo ticks (article: 1/128 = 1, 1/64 = 2, 1/32 = 4, 1/16 = 8, 1/8 = 16, 1/4 = 32, 1/2 = 64, whole = 128). Each voice byte is a pitch code |
| `FD f a b c` | command; the driver acts on the **lowest set bit** of `f`: 1 label (`a` = ASCII), 2 sync (`a` bits 0-3: reset voice 1-4 phase to `$8000`), 4 start repeat, 8 end repeat, 16 breakpoint (waits for a key), 32 tempo (`a b` = samples per tick, 16-bit, 0 = 65536), 64 music jump (`a b` = absolute address of the target block), 128 / none: NOP |
| `FE v1 v2 v3 v4` | voice volumes (0-255; the editor expects a sum ≤ 255) |
| `FF e1 e2 e3 e4` | waveform (bits 0-2) and envelope (bits 3-5) for each voice. The editor writes ≤ 63. AV_Banger refuses larger values, because the driver would read the music or the BASIC area as an envelope |
| `00` | end of music |

Pitch codes in a note block: `0` = rest. Even `2-254` = new note, with step = word at `$2E00 + code`.
Odd = the same pitch as `code - 1`, **linked**: the envelope carries on instead of restarting.
A rest sets the step to 0 and **freezes** the voice's envelope (its INC is pointed at a dummy byte).
The voice keeps its old volume and phase, so the DAC keeps a DC level; the article warns about
this ("leftover values").

Repeat: start repeat saves the position and sets a flag. End repeat jumps back once if the flag is
set (and clears it), otherwise it does nothing. A music jump sets the block pointer, so a backward
jump loops forever on the CoCo.

## The driver loop [V]

Per DAC sample (self-modifying code at `$7913-$79A7`, DP = `$79`):

```
for v in 1..4:   ph[v] += step[v]                    (16-bit)
                 w = wave[v][(ph[v] >> 8) ^ $80]     (LDA A,X with X = table + $80)
                 e = env[v][epos[v] ^ $80]
                 A = A + ((w * e) >> 8) * vol[v] >> 8   (two MULs, 8-bit wrap; voice 1 starts the sum)
STA $FF20                                             (the DAC uses bits 7-2)
U += 1; if U == tempo: U = 0; ticks -= 1 (end of block at 0); epos[v] += 1 for each sounding voice
```

`vol[v] = EQ[step >> 8] * voicevolume[v] >> 8` is set when a note (even or odd code) starts.
A new note (even code) resets `epos` to `$80` (table entry 0). `epos` is 8 bits, so an envelope
wraps around after 256 ticks.

Cycle counts (lwasm 4.24 `--6809` cycle listing of a reassembly that is byte-identical to the
DATA bytes `$7906-$79A7` after BASIC's `POKE &H7906,52:POKE &H7907,126`):

| Part | Cycles |
|---|---|
| voice 1 (`LDX# LDD# ADDD# STD< LDA A,X LDX# LDB# LDB B,X MUL LDB# MUL STA<`) | 3+3+4+5+5+3+2+5+11+2+11+4 = 58 |
| voices 2 and 3 (+ `ADDA#`) | 60 each |
| voice 4 (+ `ADDA#`, `STA >$FF20`) | 61 |
| `LEAU 1,U` `CMPU#` `BNE` + padding `MUL MUL MUL BRN BRN JMP` | 5+5+3+33+6+4 = 56 |
| **normal sample** | **295** |
| tick sample (`LDU# LEAY -1,Y BNE INC<×4 JMP<` instead of the padding) | **290** |

The article says the routine "takes 288 clock cycles to calculate and output a byte" (that would be
6,214 samples/s at 1.789 MHz). The pitch table was computed for 288 (below). The loop as printed
takes 295 cycles.

Speed [A][V]: **Fast Play** (`P`, entry `$7C50`: `STA $FFD9`, SAM R1 = 1.789773 MHz on all
addresses) gives **1,789,772.5 / 295 = 6067.0 samples/s**. This is the article's main mode, and its
Figure 2 frequencies are for it. **Slow Play** (`p`, `$79A9` after `POKE 65494,0`) runs the same
loop at 0.894886 MHz, so 3033.5 samples/s: everything is an octave lower and half the speed.
AV_Banger models Fast Play [I: the choice]. The CoCo 3 listing (`BW2COCO3`) has identical DATA
lines (it changes only the graphics and the speed-poke addresses).

Between note blocks the driver runs its parser (DAC held). AV_Banger counts those cycles from the
6809 datasheet timings of each path [I: not measured]: 361 cycles + 104 per sounding voice
(96 linked, 35 rest) from the last sample of a block to the first of the next, so about 1.6
samples. Volume / E-W / command blocks add about 84 / 231 / 55-110 cycles each. At tempo 100 that is
under 0.1% of a block's length.

## Pitch [V]

BASIC line 75 (the "Frequency Transposition" command, `OF` semitones from A = 440):

```
QT = 31214.74003 * 1.0594631^OF
for i = 127 down to 0: word[i] = min(QT, 32768) (POKEd as INT(I/256), I-256*INT(I/256)); QT = QT / 1.0594631
```

On a cold start (BASIC lines 133-134, the first `RUN`) `OF = 0`. With 288 cycles at 1.789 MHz,
`word[127] = 31214.74` is exactly F#7 (2959.96 Hz). So in the program's own design, code
`c` is MIDI key `c/2 - 25`: code 188 = A4, code 170 = C4 (Figure 2: code 2 = C, 2.044 Hz; code 254 =
Gb, 2959 Hz). Real frequency: `f = word × 6067.0 / 65536`, which is `1200·log2(288/295) = −41.6`
cents from that design, minus the truncation of each word (under 1 cent above code 60).

### Default table: where it comes from and how we know [V]

A music-only save has no table, so AV_Banger rebuilds the program's cold-start table from that formula.

- The formula is the program's own BASIC (line 75), run with `OF = 0` by the cold start (line 134).
- `AXEL F.BIN` (a complete save from the magazine's disk) holds a table equal to the formula
  with `OF = 0` in **all 128 words**.
- `ENTRTANR.BIN` holds a table equal to the formula with `OF = −14.5` in all 128 words (its
  arranger transposed it). This also confirms that the words are truncated (POKE) and that
  double-precision arithmetic reproduces Color BASIC's results here.

The other cold-start tables, also used for music-only saves: equalizer all 255; waveform 0 =
square (128 × 0, 128 × 255); envelope 0 = flat 255; waveforms and envelopes 1-7 = 0. Line 134 clears
`$3000-$78FF` with the driver's clear routine. A voice that uses table 1-7 in a music-only save is
silent, as it would be on a cold-started CoCo [V for the program; the player state is the cold start].

### Evidence for 295 cycles (−41.6 cents) [V + I]

- The cycle listing above. **[V]** The bytes are identical to the DATA, and the cycle numbers are
  lwasm's datasheet tables.
- The MC6809 Python emulator runs the original driver. Its output matches AV_Banger's model
  sample for sample, but its cycle counter is not datasheet-accurate (it charges 7 for `LDX #`),
  so it was not used for timing.
- `ENTRTANR`'s arranger retuned by −14.5 semitones. With 295 cycles the tune sounds +8 cents from
  equal temperament (in tune by ear). With 288 cycles it would be 50 cents off, a quarter tone.
  **[I]** This fits the 295-cycle count but is not a measurement.
- Not done: a recording from real hardware.

## Initial player state [I]

The driver does not reset the waveform/envelope selection, volumes or tempo between plays. A
first play after loading starts from the values the DATA lines leave: tempo 100, waveform 0 and
envelope 0 on every voice, voice volumes `$3F $40 $40 $40`, step 0, note volume 0. All phases
are set to `$8000` at every play. AV_Banger always starts from this state (also when it loops).
The article tells users to put tempo, volume and E/W blocks at the start of every tune.

## What AV_Banger does with it

- Chip bus format 11, capability bit `0x2000` (always built, no ROM, no library).
  - `.bw2` and `.bwii` are claimed by name; a bad file reports LOAD_FAIL.
  - A `.bin` is BWII only if it is a whole editor save: single-segment DECB, load `$2E00` or
    `$4000`, exec `$A027`, a whole number of blocks, a rising pitch table (complete saves), valid
    blocks up to an end block, music jumps onto block boundaries no further than the end block,
    and at least one note. Any other `.bin` stays unclaimed.
- Rendering: the 6-bit DAC sequence at the variable sample times above, linearly resampled to the
  mixer rate, with a ~0.6 Hz DC blocker and the same 20 ms end fade as Musica. These are
  AV_Banger's choices; the CoCo's analog path is not modelled.
- Breakpoints don't wait. The editor's "display while playing" mode (`$7FFF`), which adds gaps,
  is not modelled.
- End: the end block, or a **backward music jump** (one-shot: the song ends there; loop mode
  follows the jump and reports CHIP_LOOP). A tune with no backward jump restarts from the
  first block in loop mode.
- CHIPINFO: structure check only. The format has no title, so the file name is used.
- `tools/coco2mid.py` converts BWII files to `.mid`, with the gaps listed in its `--help`.

## Checks run (x86-64, silently)

- MC6809 emulator, original driver vs AV_Banger's model, DAC byte sequences equal for the whole of
  `AXEL F` (1,279,998 samples, 3:31) and `ENTRTANR` (1,484,400 samples, 4:05), and for the CC0
  files `bwii_scale.bw2`, `bwii_music.bw2` and the first pass of `bwii_loop.bw2`. Those three use
  every block type except breakpoint.
- `tools/test_v1.py`: pitch per note within 8 cents of the table word at 6067 Hz, −41.6 to −42.0
  cents from A = 440, lengths from the cycle model, the fade to zero, CPU (0.03% of one x86 core),
  .bin sniffing, LOAD_FAIL for truncated and config-only saves, CHIP_LOOP and CHIP_END.
- Not done: playing on a real CoCo or a Pi 3.
