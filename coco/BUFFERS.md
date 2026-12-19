# AV_Banger V1.3.0 · 6809 serial driver

Use LWASM and a normal-speed CoCo with at least 32K for the tone demo. The driver runs on the CoCo. The demo works without the new [native controls](../docs/NATIVE_CONTROL.md).

## Build and run

From the directory containing the coco folder, run

    lwasm -Icoco --format=decb -o TXDEMO.BIN coco/txdemo.asm

For CoCo 1 use the supplied CoCo 1 timing option instead.

    lwasm -Icoco -DAVB_COCO1_TIMING=1 --format=decb -o TXDEMO.BIN coco/txdemo.asm

Use a test disk and transfer the matching binary as a Disk BASIC machine-language file. Save your work first. Use a clean Disk BASIC session without MIRROR. Lower the volume, wait for READY, then enter

    CLEAR 200,16383
    LOADM"TXDEMO"
    EXEC 16384

Expect three consecutive one-second tones on voice 1. The three commands have identical pitch, so they may sound continuous. BASIC can return before the audio finishes. No game files are needed.

## Call the driver

The complete listing is in [txdemo.asm](txdemo.asm). Place the optional macro include before the first use. Define AVB_WAKE EQU 1 before including the driver to enable AVB_HELLO. Call AVB_INIT and AVB_HELLO once at startup. Include avbdrv1.asm **once**, after code and data, before END. Assemble into writable RAM with a valid stack.

For a fixed command, put the bytes immediately after the call. The routine takes the saved return address into X, sends B bytes and jumps to the following instruction.

        LDB   #last-msg
        LBSR  AVB_TXINLINE
    msg     FCB $7E,$05,$37,$59,$0F,$B4,$80,$01,$27
    last    EQU *
        LDD   #$FFFF

For a packet constructed in memory, X points to its first byte and B is the byte count. In txdemo.asm the caller passes a pitch in A. The other bytes after $7E sum to $80 modulo 256. Subtract the pitch from $80 to finish the checksum.

    tone    LEAX packet,PCR
            STA 3,X
            NEGA
            ADDA #$80
            STA 8,X
            LDB #endpkt-packet
            LBSR AVB_TXBUFF
            RTS
    packet  FCB $7E,$05,$37,0,$0F,$B4,$80,$01,0
    endpkt  EQU *

Keep labels in column one and indent instructions as in txdemo.asm. A wrong inline count can transfer control into data. Both calls accept 0–255 bytes. Zero sends nothing and skips no data. B returns zero. A and CC are scratch. Y, U and DP are preserved.

Use these calls from one main-loop producer for complete write-only commands. Pending queued work drains first. AVB_BUSY prevents AVB_SERVICE from interleaving bytes, and interrupt masking is per byte. A long send still blocks the caller. Do not send from an interrupt or from another serial writer concurrently. AVB_TXBYTE remains a direct, unqueued low-level call.

The optional avbmacros.inc accepts one numeric byte per argument. AVB_SEND takes 1–255 bytes. AVB_SEND_FRAME takes a command and up to eight data bytes and calculates the length and checksum at assembly time. Both examples below emit the same inline tone packet.

    AVB_SEND $7E,$05,$37,$59,$0F,$B4,$80,$01,$27
    AVB_SEND_FRAME $37,89,15,180,128,1

The existing AVB_FRAME subroutine still queues a frame. For commands expecting replies, use AVB_QUERY. It collects LEN + 4 bytes, checks the marker, command, length and checksum and returns with carry clear on success. Missing or truncated replies still time out. The 40-byte limit includes framing. No automatic retries are made.

## Size and timing

Define AVB_MINIMAL EQU 1 for transmit-only programs. It retains initialization, DAC control, the three immediate transmit routines and optionally AVB_HELLO. Queue, query and command wrappers are excluded. FAST=1 selects the double-speed CPU timing table. Both tables use 38,400 baud. Keep the CoCo 1 at 38,400. Use 6809 or 6309 emulation mode. The separate negotiated MIRROR transports remain separate.

| Local measurement | Normal clock | Double clock |
|---|---:|---:|
| Default bytes including variables, before → after | 1881 → 1827 | 2208 → 1905 |
| TX only, without / with AVB_WAKE | 166 / 201 | 217 / 252 |
| Nine bytes, CPU cycles | 2552 → 2530 | 4433 → 4411 |
| 255 bytes, CPU cycles | 71924 → 70426 | 125219 → 123721 |
| Query with eight-byte reply | 26.133 → 4.749 ms | 15.146 → 4.456 ms |

The baseline is the V1.3.0 release. An emulated 6809 executes assembled instructions with LWASM cycle costs. Buffer tests compare a conventional LDA ,X+ / LBSR AVB_TXBYTE loop with AVB_TXBUFF, including call and return with an empty queue. Query tests use an empty request payload and a simulated Pi reply starting 1 ms after the final stop edge at 38,400 baud, 8N2. Actual adapter latency varies. These figures are local simulations. Physical timing and release testing remain open.

In the full checkout run python3 coco/test_buffers.py with LWASM and MC6809 installed. Add --baseline followed by the old avbdrv1.asm path to repeat the comparison. Regenerate from coco with python3 gen_avbdrv1.py > avbdrv1.asm and python3 gen_sbcompat.py.

## Opt-in fast serial links (CoCo 2 57,600 / CoCo 3 115,200)

By default (`AVB_LINK576=0` and `AVB_LINK115=0`), `avbdrv1.asm` stays at 38,400 baud and is byte-identical to V1.3.0. For faster game transfers with no Pi daemon changes, enable one opt-in link mode at assembly time (requires `AVB_MINIMAL=0`):

- **`AVB_LINK576 EQU 1`** (CoCo 2, `FAST=0`, 0.895 MHz): negotiates 57,600 baud via frame `$33` subcommands `05`/`06` and exits via `07`. Assembly fails if combined with `FAST=1`, `AVB_COCO1_TIMING=1`, `AVB_MINIMAL=1`, or `AVB_LINK115=1`. (+539 bytes)
- **`AVB_LINK115 EQU 1`** (CoCo 3, `FAST=1`, 1.79 MHz): checks `CAPS2` bit `$0020`, negotiates 115,200 baud 8N2 via frames `$2C`/`$2D`, and exits via frame `$33` subcommand `04`. Assembly fails if combined with `FAST=0`, `AVB_COCO1_TIMING=1`, `AVB_MINIMAL=1`, or `AVB_LINK576=1`. (+547 bytes)
- Keep CoCo 1 (`AVB_COCO1_TIMING=1`) at 38,400 baud.

Call `AVB_LINK_UP` once right after `AVB_INIT` and `AVB_HELLO` (while at 38,400). On success (`C=0`), `AVB_TXBYTE`, `AVB_TXBUFF`, `AVB_TXINLINE`, `AVB_SEND`, `AVB_SEND_FRAME`, queued sends, and `AVB_QUERY` all route through the fast engine. If the Pi does not support the rate or negotiation times out, `AVB_LINK_UP` returns with carry set (`C=1`) and leaves the driver cleanly at 38,400. Call `AVB_LINK_DOWN` on exit to return both sides to 38,400 (safe to call even if `AVB_LINK_UP` fell back to 38,400). Both calls preserve `A`, `B`, `X`, `Y`, `U`, and `DP`.

### Local MC6809-simulated 7-byte `SPRPOS` move (`AVB_TXBUFF`)

| Build | Driver bytes | Cycles | Wall time | % of 60 Hz frame |
|---|---:|---:|---:|---:|
| CoCo 1 (38,400, `AVB_COCO1_TIMING=1`) | 1811 | 1997 | 2.232 ms | 13.39% |
| CoCo 2 (38,400, default) | 1827 | 1969 | 2.200 ms | 13.20% |
| CoCo 3 (38,400, `FAST=1`) | 1905 | 3432 | 1.918 ms | 11.51% |
| CoCo 2 (57,600, `AVB_LINK576=1`) | 2366 | 1545 | 1.726 ms | 10.36% |
| CoCo 3 (115,200, `FAST=1`, `AVB_LINK115=1`) | 2452 | 1545 | 0.863 ms | 5.18% |

These figures are local MC6809 simulations (`python3 coco/test_fast_links.py`) using the hardware-qualified `[16, 15, 16, 15, 16, 15, 16, 15, 16]` TX edge schedule and verbatim `uart57600.inc` / `fastprint3.asm` RX poll/sample loops. Real CoCo 2 and CoCo 3 hardware qualification of `avbdrv1.asm` fast links remains pending.
