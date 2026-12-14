# AV_Banger game driver (`avbgame.inc`, needs avbangerd 0.5)

```
        include avbdrv.asm       ; queue + bit-banger (AVB_SERVICE from the 60 Hz IRQ)
        include avbgame.inc      ; game calls below
```

How it works: every call below only copies 1-5 bytes into the 64-byte queue and
returns. It never waits for the Pi and never masks interrupts. `AVB_SERVICE`, called
from your VSYNC IRQ (see `gamedemo.asm`, `MYIRQ`), sends up to 4 bytes per frame
(240 bytes/s). Each byte sent costs about 307 cycles at 0.89 MHz or 519 cycles FAST
(1.79 MHz) inside the IRQ; an empty queue costs about 75 cycles.

Calls preserve every register, X and U too. On return, C=0 means the command was
queued. C=1 means the queue was full, the command was dropped and `AVB_DROPS` went
up by one. Call them from one context only (the main loop), like the rest of avbdrv.

Startup: `lbsr AVB_GAMEINIT` (`AVB_INIT` + `AVB_DETECT`, blocks up to 0.5 s, so call it
once). If it returns C=0, A.B is the version (0.5 or newer). If it returns C=1 with
A=B=0, nothing answered. If it returns C=1 with any other A.B, the Pi runs an older
daemon: do not use these calls, because an older daemon would misread their bytes.

The cycle counts include the `lbsr` (9 cycles) and are the same in both speed builds
(at 0.89 MHz, 100 cycles is 0.11 ms). The bytes column is the size of the command
queued and sent.

| Call | Entry registers | Effect | Bytes on the wire | Bytes | Enqueue cycles |
|---|---|---|---|---|---|
| `AVB_SFX` | A = sfx 0-255 | One-shot sfx on an auto voice at the default volume (=`AVB_PLAY`) | `80\|s` (`40 s` for 2A or 80+) | 1 (2) | 144 (~165) |
| `AVB_SFXV` | A = voice 0-15 (16+ = auto), B = sfx, X = volume (low byte) | Sfx on that voice at that volume; restarts the voice | `44 v s vol 00` | 5 | 279 |
| `AVB_SFXP` | as `AVB_SFXV` | Same, but **protected**: auto sfx never steal it (priority) | `44 v s vol 02` | 5 | 279 |
| `AVB_LOOPON` | as `AVB_SFXV` | Looped sfx, protected (engine hum, alarm) | `44 v s vol 03` | 5 | 276 |
| `AVB_LOOPSTOP` | A = voice | Stop that voice (=`AVB_STOPV`) | `3v` | 1 | 139 |
| `AVB_RESERVE` | A = n (0 = all 16) | Auto voices use only 0..n-1, so voices n..15 belong to your explicit calls (priority) | `45 n` | 2 | 179 |
| `AVB_BGM` | A = song 1-255, B = fade in 1/10 s | Switch music: the current song fades over B/10 s while song A loads, then A loops. Starts at once if nothing plays or B = 0 | `66 n 01 t` | 4 | 239 |
| `AVB_BGMONCE` | as `AVB_BGM` | Same, new song plays once | `66 n 00 t` | 4 | 236 |
| `AVB_BGMSTOP` | A = fade in 1/10 s (0 = now) | Fade out / stop the music (=`AVB_SONGSTOP`) | `61 t` | 2 | 179 |
| `AVB_DUCK` | A = level 0-254 (/255), B = time in 1/10 s | Lower songs, the MP3 stream and live MIDI to A/255 (sfx stay full), e.g. under a voice line | `67 lvl t` | 3 | 202 |
| `AVB_UNDUCK` | A = time in 1/10 s | Back to full level | `67 FF t` | 3 | 201 |
| `AVB_PAUSEALL` / `AVB_RESUMEALL` | none | Pause/resume the song and the MP3 stream (sfx keep playing) | `62 52` / `63 53` | 2 | 169 |
| `AVB_ALLSTOP` | none | Stop all sfx, song and stream, and unduck at once | `54 67 FF 00` | 4 | 225 |
| `AVB_GAMEINIT` | none | Reset the queue and check the version (see above). Returns A = major, B = minor | `AA 2B 00 D5` (sent at once) | | blocking, up to 0.5 s |

All avbdrv calls still work alongside these (`AVB_PLAYV`, `AVB_VVOL`, `AVB_SONGVOL`, `AVB_SONGTEMPO`,
`AVB_MASTER`, MIDI...). Pan is not available: the mixer is mono-panned (centre) on every voice.

Notes
- Priority: `AVB_RESERVE 14` plus `AVB_LOOPON`/`AVB_SFXV` on voices 14-15 keeps important sounds
  safe from the auto-voice stealing that one-shot effects use (oldest non-looping voice first).
  A protected voice is never stolen; if every auto voice is protected, a new auto sfx is dropped.
- Music switch: the Pi has one song player, so `AVB_BGM` fades the old song while the new one is
  read and prepared, then starts it (a "fade-out, then in" switch, not an overlap). Calling it
  again during the fade only makes the fade shorter, and the latest song wins.
- Duck is a single global level. `54` / `AVB_STOPALL` do not reset it, but `AVB_ALLSTOP` does.
- Latency: a command reaches the Pi within about (queued bytes / 4) frames; a 5-byte call
  issued with an empty queue goes out over 2 frames (about 17-33 ms).
- `AVB_SERVICE` cost per frame with the default budget: about 1300 cycles (8.7 %) at 0.89 MHz,
  or about 2150 cycles (7.2 %) FAST, only in frames where bytes are waiting.

## GAMEDEMO (`AVBGAME.DSK`)

`LOADM"GAMEDEMO":EXEC` (0.89 MHz) or `POKE 65497,0:LOADM"GAMEDEMF":EXEC` (CoCo 3 FAST).
Song 1 starts looping at once. The spinner and frame counter keep running to show that
no call waits for the Pi.

| Key | Action |
|---|---|
| 1-8 | One-shot sfx 1-8 (`AVB_SFX`, auto voices 0-13) |
| V | Sfx 10 on voice 14 at volume $A0 (`AVB_SFXV`) |
| L | Loop sfx 9 on reserved voice 15 on/off (`AVB_LOOPON` / `AVB_LOOPSTOP`) |
| M | Next song with a 2 s fade (201 > 202 > 203 > 201, `AVB_BGM`) |
| B | Start the music again after S |
| D | Duck the music to 25 % over 0.3 s / unduck over 0.5 s |
| P | Pause/resume the music |
| S | Stop all (`AVB_ALLSTOP`) |
| Q | Quit: stop all, give the voices back (`AVB_RESERVE 0`), unhook the IRQ |
