# soundfonts/

Sound banks for songs and live MIDI. Nothing here except this file is in git.

* `AppleGS-vlc-compat.dls` - bank 1 (the daemon's `-G` bank). Apple/Roland licensed: make it from your
  own Mac (`docs/APPLEGS_BANK.md`); never commit, ship or share it.
* `GeneralUser-GS.sf2`, `FluidR3_GM.sf2`, `MuseScore_General.sf2` - free banks, fetched and checked by
  `python3 tools/fetch_free_banks.py` (licences in `licenses/`).
* `banks.txt` - the list `SOUNDFONT n` / `SOUNDFONTS` use (`FILE GAIN NAME`, line n = bank n).
* `default.txt` - the NAME of the start-up bank: `GENUSER` since 1.5 (`fetch_free_banks.py` writes it when
  there is none; `SOUNDFONT DEFAULT n` changes it; without it the Apple bank starts).
* Your own SF2/DLS: put it here, `python3 tools/calibrate_bank.py soundfonts/MyBank.sf2 --name MYBANK --write`
  (checks it does not clip and adds its `banks.txt` line). See `docs/SOUNDFONTS.md`.

On the Pi this folder is `/sbdata/soundfonts` (the `soundfonts` folder of the `AVBanger` share).
