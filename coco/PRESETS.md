# CoCo sound hardware presets (`AVB_LCPRESET`, avbdrv1)

**Optional since driver 1.1:** assemble with `AVB_PRESETS=1` (`lwasm -DAVB_PRESETS=1 ...`, or
`AVB_PRESETS equ 1` before `include avbdrv1.asm`). It adds 197 bytes in total (190 of code and tables,
7 of variables; FAST=0 standalone driver 1881 -> 2078 bytes, FAST=1 2208 -> 2405). Without it, `AVB_LCPRESET`,
`AVBPRESET` and the `AVB_P_*` / `AVB_T_*` equates do not exist and the driver is byte-for-byte the
1.0 driver. You can always attach the same chips by hand with `AVB_FRAME` (frame 23 `LCCLOCK`)
and `AVB_LCVOL`.

AV_Banger can stand in for the CoCo's add-on sound boards. It does this with the live-chip
emulators the Pi already has. A preset only attaches the right chip type with the board's clock
(frame `23` LCCLOCK, `slot type hz`) and sets a pan (`34`). There are **no new chip cores and no
board register maps**. After the preset, the game sends the chip's own register writes over
the serial link instead of poking the board's I/O ports:

| Chip | Native board write | AV_Banger call (after the preset) |
|---|---|---|
| AY-3-8910 / YM2149 | register select, then data | `AVB_LCREGS` (pairs) or `AVB_LCSEL` + `AVB_LCW reg,val` |
| SN76489 | one data byte | `AVB_LCDATA` or `AVB_LCSEL` + `AVB_LCD` |
| SID 6581/8580 | register 0-24 write | `AVB_LCREGS` / `AVB_LCW` |
| YMF262 OPL3 | port 0 / port 1 register + data | `AVB_LCREGS` / `AVB_LCREGS1` |
| YM2413 OPLL | register + data | `AVB_LCREGS` / `AVB_LCW` |

```
        include avbdrv1.asm
        lbsr   AVB_INIT
        AVBPRESET 0,AVB_P_COCOPSG      ; = lda #0 / ldb #AVB_P_COCOPSG / lbsr AVB_LCPRESET
        lda    #0                    ; slot 0
        ldb    #2                    ; 2 (reg,val) pairs
        ldx    #TONE                 ; fcb 0,$FA, 8,15
        lbsr   AVB_LCREGS
```

`AVB_LCPRESET`: A = first AV_Banger slot (0-3), B = preset. It queues one LCCLOCK frame
(9 bytes) and one LCVOL (4 bytes, volume 255) per chip. If the preset number is bad or the
board needs more slots than are left from A, it returns C=1, queues nothing and counts a drop.
It also returns C=1 if the queue fills. A, B, X, Y and U are preserved.

| # | Equate | Board | Chip(s) emulated | Clock | Slots | Notes |
|---|---|---|---|---|---|---|
| 1 | `AVB_P_COCOPSG` | CoCo PSG (Ed Snider) | YM2149 (type 5) | 2 MHz | 1 | The board's select/data ports are $FF5E/$FF5F. If the board is set to 1 MHz, send LCCLOCK `23 slot 5 000F4240` instead. |
| 2 | `AVB_P_GAMEMASTER` | Game Master Cartridge | SN76489 (type 1) | 4 MHz | 1 | The clock is MAME's value and is **a guess** (not verified against the board). |
| 3 | `AVB_P_SPEECHPSG` | Speech/Sound Cartridge, PSG part only | AY-3-8910 (type 4) | 1.789773 MHz | 1 | MAME: 2 × the cartridge clock. The SP0256 speech chip is **not** emulated (no speech by policy). |
| 4 | `AVB_P_SYMPHONY12` | Symphony 12 / Philharmonic-12 | 4 × AY-3-8910 | 0.894886 MHz each | 4 (A must be 0) | On the board, the four PSGs are reached through the PIA at $FF60-$FF63. The AV_Banger pan of slots 0, 1 left and 2, 3 right is our choice; the board's own L/R split is not verified. Change it with `AVB_LCVOL`. |
| 5 | `AVB_P_XSID` | CoCo X-SID | SID 8580 (type 7) | 1 MHz | 1 | The clock is MAME's value and is **a guess**. Use type 6 (6581) with `AVB_LCATTACH`/LCCLOCK for a 6581 board. |
| 6 | `AVB_P_MEGAMINI` | MEGA-mini MPI OPL3 | YMF262 OPL3 (type 9) | 14.31818 MHz | 1 | The board's "virtual slot 5" is a **Multi-Pak slot** on the MEGA-mini. It is not a AV_Banger slot: AV_Banger slots are always 0-3, so pass A = 0-3. |
| 7 | `AVB_P_SUPERSPRITE` | SuperSprite FM+ | YM2149 + YM2413 OPLL (types 5, 10) | 2 MHz / 3.579545 MHz | 2 (A, A+1) | Both chips use AV_Banger's default clocks; the board's clocks are not verified. |
| 8 | `AVB_P_SIRSOUND` | SirSound (serial) | SN76489 (type 1) | 3.579545 MHz | 1 | SirSound is driven over a serial line, so there is no port map. This preset gives a AV_Banger slot to the same chip; the clock is the default. |

Chip type equates `AVB_T_SN76489` .. `AVB_T_YM2413` (1-10) are defined as well, for use with
`AVB_LCATTACH` or your own LCCLOCK frames (`AVB_FRAME A=$23 B=6 X=slot,type,hz32`).

Not covered, by design: speech chips (SP0256, Votrax, SSI-263), live DAC streaming, and the
Orchestra-90 cartridge's DAC. Orchestra-90 *music files* play on the chip bus instead
(`~/cocomixer/chip/NNN-name.orc`, format 10; see docs/PROTOCOL_V1.md).
