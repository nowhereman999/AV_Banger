# Native serial controls

Use the physical serial link at 38,400 baud with automatic mode detection enabled. Finish any negotiated faster session first. Initialize the driver and call AVB_HELLO once. Check CAPS3 with AVB_QUERY, command $1E, B zero. Require carry clear, two bytes and bit $40 in AVB_RX+3 (word mask $4000). If absent, stop. The bit indicates protocol support. Power requests still require the Pi's existing AVB_ALLOW_POWER setting.

Use AVB_TXINLINE for a fixed packet or AVB_TXBUFF for one built in RAM. Frame $38 is separate from the one-byte opcode $38 that selects a chip slot. Send $7E, payload length, $38, payload and checksum. All bytes after $7E must sum to zero modulo 256. The length includes the selector. These are write-only commands. Do not wait for a binary reply or retry a power request automatically.

| Function | Payload in hex, with quoted ASCII | Effect |
|---|---|---|
| RESET | 01 | Return to AUTO, reset the scene and invoke the same pairing policy as BASIC RESET. |
| POWEROFF | 02 "OFF NOW" | Request a safe shutdown. Save files and eject shares first. |
| REBOOT | 03 "REBOOT NOW" | Request a restart. Wait for READY. |
| MODEM | 04 or 04 followed by a three-byte big-endian baud rate | Stay at 38,400 or switch after the text OK at the old rate. 00 25 80 selects 9,600. |
| PRINTER | 05 optionally followed by 1–8 ASCII letters or digits | Begin Line Printer VII capture at 38,400. Omit quotes on the wire. |
| PRINTER DEBUG | 06 01 or 06 00 | Turn raw logging on or off before capture. Leave it off for private documents. |

MODEM accepts 300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600 and 115200. After entry, use a terminal at the selected speed. End an online connection before issuing AT+EXIT. For PRINTER send document bytes, then AT+EXIT on its own line. Either native session exits to AUTO at 38,400. Start a new binary session before sending more packets. A negotiated high-speed link, nested FASTPRINT command or local socket cannot issue this frame. Bad lengths, selectors, confirmations, names, rates and checksums are ignored.

## A safe first test

Turn off printer debugging. This program checks the capability bit before it sends anything that changes a setting. A timeout, a short reply or a missing bit takes the branch to last and returns to the caller. Run at normal clock speed with at least 32K and no resident MIRROR.

```asm
AVB_WAKE EQU 1
        ORG $4000
start   LBSR AVB_INIT
        LBSR AVB_HELLO
        LDA #$1E
        CLRB
        LBSR AVB_QUERY
        BCS last
        CMPA #2
        BNE last
        LDA AVB_RX+3
        BITA #$40
        BEQ last
        LDB #last-msg
        LBSR AVB_TXINLINE
msg     FCB $7E,$02,$38,$06,$00,$C0
last    EQU *
        RTS
        INCLUDE "avbdrv1.asm"
        END start
```

**What the driver sends.** The first exchange asks for CAPS3. If supported, the second sends $7E $02 $38 $06 $00 $C0. The two payload bytes select printer logging and turn it off. The last byte balances the checksum. AVB_TXINLINE loads X from the stack and resumes at last.

See [the example routines](../coco/controls.asm). Call only the routine needed. BASIC MODE and BAUD configure the BASIC text interface and are unnecessary for native transmission.
