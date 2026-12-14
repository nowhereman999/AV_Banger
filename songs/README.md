# songs/

The example songs shipped with AV_Banger. They are **original tunes made for this project and released under CC0-1.0
(public domain; no credit needed)**. Nothing in them is copied from any song, MIDI file or recording.

| Song | File | Tune | Length |
|---|---|---|---|
| 201 | `201-avb-sunrise.mid` | "AVB Sunrise": flute melody, strings, piano arpeggio, bass, drums (loops cleanly) | 69 s |
| 202 | `202-avb-march.mid` | "AVB March": trumpet and brass march, tuba, trombone stabs, drums (loops cleanly) | 32 s |
| 203 | `203-avb-fanfare.mid` | "AVB Fanfare": short brass fanfare (one shot) | 3 s |

`SONG 201` / `LOOP 201` from BASIC, or `AVB_SONG` with A = 201 from machine code. `SONGPLAY`/`SONGDEMO` list entries 1-3 play 201-203.

They are written by `tools/make_demo_media.py` (melodies are note lists in that script; `python3 tools/make_demo_media.py OUTDIR`
rewrites them byte for byte, and `tools/test_demo_media.py` checks that). The same script also writes a plain WAV (`MUSIC 201`) and an
SN76489 VGM (`CHIP 201`, in `demo_media/chip/`). Songs 1-3 used to be three third-party MIDI files (Mission Impossible, Cloudbusting,
Shine On You Crazy Diamond). They were removed from the repository for copyright reasons (they remain in older git history).
**Do not add other people's songs to this folder.** Your own songs go on the Pi (`tools/addsong.sh`), not into git.
