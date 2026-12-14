# Sound banks: levels, clipping, and adding your own

Songs (`.mid`) and live MIDI from the CoCo play through one sound bank at a time (SF2 or DLS). The
Pi keeps its banks in `/sbdata/soundfonts`, the `soundfonts` folder of the `AVBanger` Samba share
(`docs/SHARING.md`). `banks.txt` in that folder lists them. `SOUNDFONT n` switches banks from BASIC,
and `SOUNDFONT DEFAULT n` picks the bank used at start-up (`docs/BASIC.md`, *Sound banks*).

## Which bank starts

Since 1.5 the start-up bank is **GENUSER** (GeneralUser GS, free). `tools/fetch_free_banks.py`
writes `soundfonts/default.txt` = `GENUSER` when there is no `default.txt` yet. It never overwrites
one you already have. The daemon picks the start-up bank in this order:

1. the bank named in `default.txt`, if it is there;
2. the `-G` bank (`AppleGS-vlc-compat.dls`, if you made it: `docs/APPLEGS_BANK.md`);
3. the first bank in `banks.txt` that is there;
4. the `-F` bank (`/usr/share/sounds/sf2/FluidR3_GM.sf2`).

So a Pi without the Apple bank starts on GENUSER, and so does a Pi that has it. To start on the
Apple bank instead, type `PRINT #-2,"SOUNDFONT DEFAULT 1"` (1 = the `APPLEGS` line), or delete
`default.txt`. The choice takes effect at the next start of AV_Banger.

## How levels and clipping work (1.5)

From the synth to the speaker, in `src/`:

| Stage | Where | What it does |
|---|---|---|
| 1. synth | FluidSynth 2.6.2, one instance per engine (song, live) | renders at 44.1 kHz in float. `synth.gain` = the bank's `banks.txt` GAIN (0.81 if the bank is not listed). FluidSynth's own limiter is off. Float can go above ±1.0 (0 dBFS): a dense song on a hot bank does |
| 2. peak guard | `vlc_song_engine.c` `limit()`, in every engine | holds the engine's output at **-2 dBTP** (see below). Where nothing is that loud it does nothing (gain exactly 1) |
| 3. song / live bus | `song.c` `song_render_add`, `midi.c` | × song volume (`64`) × MIDI volume (`5F`) × 32767, added into the 32-bit mix. No clamp |
| 4. mixer | `mixer.c` `finish()` | master volume, per-speaker volume, 1/√(N/2) headroom when more than 2 sound effects play, then a peak limiter (threshold -1 dBFS, 1 ms attack, 150 ms release, no look-ahead), then a soft saturator above -1.94 dBFS, then the 16-bit clamp (counted as `clips` in the `-S` stats line, with `lim_gr` = the deepest limiter cut). `-L off` turns the limiter and the saturator off |
| 5. output | ALSA, 16-bit | other output rates are resampled by linear interpolation, which never goes above the samples' own peaks |

**The peak guard (stage 2)** looks 2 ms (88 frames) ahead. It measures the **true peak** of each
frame, including three points between each frame and the next (4x oversampling with a 12-tap
windowed sinc, so peaks that a DAC or an MP3 encoder would rebuild between samples count too). It
takes the gain that keeps the loudest peak in the window at -2 dBTP, lets that gain recover over
50 ms, and averages it over 82 frames. So the gain glides down over the 2 ms before a peak and
never steps: the most it changes between two frames is 1/82. Every output sample stays at or under
-2 dBFS, so a song or live MIDI on its own never reaches the mixer's limiter (-1 dBFS) or its
saturator (-1.94 dBFS). Where the music stays under -2 dBTP, the PCM is bit-for-bit what the synth
made.

**Before 1.5** the guard copied VLC's player. It measured sample peaks only, with a ceiling of 0.999
(-0.01 dBFS), dropped the gain **in one step** the moment a peak entered the 2 ms window, and
recovered in 5 ms. On a hot passage that is a hard clamp: steps of up to 0.34 in one frame (3.5 dB),
heard as crunch and clicks. Its output went into the mixer at full scale, so the mixer's -1 dBFS
limiter and soft saturator acted on every loud song. Nothing ever reached the 16-bit clamp
(`clips=0`), but the sound was squashed twice. For an A/B comparison or a rollback, set
`AVB_PEAK_GUARD=vlc` in the daemon's environment (systemd drop-in: `Environment=AVB_PEAK_GUARD=vlc`).
In `tools/bankrender` the same switch is `--vlc-guard`. In that mode the output is bit-identical to
1.4.

**Why FluidR3's song 3 render peaked at -0.01 dB.** `bankrender` writes the engine's output, after
the guard. At its old gain of 0.62, FluidR3 drove song 3 to **+1.6 dBFS** at its loudest moment.
The old guard pulled that down to 0.999, which is -0.01 dBFS. The old gains were matched on loudness
only (songs 2 and 3), with no limit on peaks. FluidR3 has the highest peak-to-loudness ratio of the
four banks (its attacks and drums), so at equal loudness its peaks are the hottest. Even the Apple
bank goes over full scale: **+6.5 dBFS** on song 1 and +1.3 dBFS on song 3 at its calibrated 0.81.
No gain that keeps the Apple bank's loudness can stop song 1 from going over. So the fix is a clean
guard plus gains chosen with a headroom rule, not just smaller gains.

## The gains (1.5)

Measured with `tools/calibrate_bank.py`, below. *raw* is the synth's own true peak before the guard.
*guard* is the deepest guard cut. *vs Apple* is the loudness difference against the Apple bank,
before the guard. After the guard, every row peaks at -2.00 dBFS (sample) and at most -1.45 dBTP.

| Bank | GAIN | song 1 vs Apple / raw / guard | song 2 | song 3 | live notes raw | stress raw / guard |
|---|---|---|---|---|---|---|
| APPLEGS | 0.81 | 0 / +6.5 / 8.5 dB | 0 / -1.0 / 1.0 | 0 / +1.3 / 3.3 | -7.6 | +24.3 / 26.3 |
| GENUSER | 0.82 (was 0.85) | +0.4 / +8.1 / 10.1 | +0.5 / -1.9 / 0.05 | -1.1 / -1.3 / 0.7 | -5.6 | +18.0 / 20.0 |
| FLUIDR3 | 0.55 (was 0.62) | +1.9 / +9.0 / 11.0 | -1.9 / -1.6 / 0.4 | -0.2 / +0.6 / 2.6 | -8.6 | +21.1 / 23.1 |
| MUSESCOR | 0.80 (was 0.87) | +0.9 / +7.6 / 9.6 | -0.6 / +0.4 / 2.4 | -0.9 / -1.3 / 0.7 | -3.7 | +18.4 / 20.4 |

The *stress* MIDI is all 16 channels at velocity, volume and expression 127, with six-note chords in
every register, a drum kit in sixteenths with crashes, and the sustain pedal. It overloads every bank
by 18-24 dB, and the guard still holds it at -2 dBFS with no steps. Through the whole daemon
(`tools/test_headroom.py`), the stress song and 16 live channels of chords at once both come out at
exactly -2.00 dBFS, with `clips=0` and `lim_gr=0.0dB`.

## Adding your own bank

Any General MIDI / GS bank in SF2 or DLS format works. Keep its licence beside it, and do not share
banks you may not redistribute.

1. **Copy it into the share.** Drag `MyBank.sf2` into `smb://<pi>/AVBanger/soundfonts/`
   (Linux: `cp MyBank.sf2 /path/to/AVBanger/soundfonts/`). Use a plain file name: no spaces, no
   `/`, not starting with a dot. The Pi 3 has room for one big bank in memory at a time. 200 MB
   works, but loading takes about 12 s.
2. **Calibrate it** on any Linux computer or Mac with a git checkout of AV_Banger and FluidSynth
   (the `make` prerequisites in `README.md`; the tool builds `bankrender` itself). On the Pi,
   `~/cocomixer` has `bankrender` too, but its `songs` folder is your own songs: there, pass a
   checkout's songs with `--songs DIR`. The reference songs are checked by sha256.

   ```sh
   python3 tools/calibrate_bank.py /path/to/AVBanger/soundfonts/MyBank.sf2 --name MYBANK
   ```

   It renders offline (nothing plays) songs 01-03 from `songs/`, AVBBANK's live notes and the
   stress MIDI. That is about 20 minutes of music: a few minutes on a PC, much longer on a Pi 3.
   Then it picks the gain:
   * **loudness:** the bank's average loudness over songs 1-3 matches the Apple bank's (the
     reference numbers are built in, so you do not need the Apple bank);
   * **headroom:** on songs 2 and 3 the bank may need at most 1.5 dB more guard cut than the Apple
     bank needs there, and AVBBANK's live notes must not reach the guard at all;

   whichever is lower. It then renders everything again at that gain and **checks that nothing
   clips**: sample peak ≤ -2.0 dBFS and true peak ≤ -1.0 dBTP on every song, the live notes and
   the stress MIDI. It prints a table and the `banks.txt` line, for example
   `MyBank.sf2 0.74 MYBANK`. If a check fails, it says `CHECK FAILED` and exits with status 1.
3. **Add the line to `banks.txt`.** `--write` does it for you (it replaces an existing line for the
   same file and keeps the old list as `banks.txt.bak`). Or paste the line yourself. The format is
   `FILE GAIN NAME`: GAIN 0.05-4.0, NAME 1-8 capital letters or digits, at most 16 lines, and line
   n is bank n. `#` starts a comment. Lines with mistakes are skipped and logged.
4. **Try it.** On the CoCo, `PRINT #-2,"SOUNDFONT 5"` (or `SOUNDFONT 'MYBANK'`), or run `AVBBANK`
   from `AVBBASIC.DSK`. `banks.txt` is read again at each `SOUNDFONT`, so no restart is needed.
5. **Make it the start-up bank** if you like it: `PRINT #-2,"SOUNDFONT DEFAULT 5"`. It takes effect
   at the next start.

To check an existing line again, or after editing a bank, run the same command. To check only the
level by ear, `make bankrender` and
`./bankrender soundfonts/MyBank.sf2 songs/201-avb-sunrise.mid out.wav 0 60` writes a minute of song 201 to
a WAV and prints the peaks (`peak`, `tp` = true peak, `raw` = before the guard, `guard` = cut in dB,
`step` = largest gain change from one frame to the next).

## Tests

* `tools/test_headroom.py [--banks DIR]` renders, for every bank in `DIR/banks.txt`, the stress MIDI,
  songs 01-03 and the live notes. It checks the peak and true peak, that the gain never steps, that
  the PCM is bit-identical to the old guard wherever the guard is idle, and that the old guard did
  step on the stress MIDI. It then runs a private, silent daemon on GENUSER with the stress MIDI as
  a song and 16 live channels flat out, and checks that the final 16-bit mix never reaches full
  scale, stays at or under -2 dBFS, and shows `clips=0 lim_gr=0.0dB`. It also checks the
  `default.txt` rule of `fetch_free_banks.py`.
* `tools/test_sfbank.py`: switching, `banks.txt`, `default.txt` and the start-up fallbacks.
