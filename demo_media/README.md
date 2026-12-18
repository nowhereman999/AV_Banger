# AVB Sunrise in three formats

Hear the same tune as recorded audio, a MIDI performance and a chip tune. The AV_Banger installation image already includes all three files, so you can try the commands right away.

## Try it from CoCo BASIC

If you are starting at the BASIC prompt without MIRROR, send this once to start a BASIC session.

```basic
PRINT #-2,"BASIC MODE"
```

Choose one command at a time. All three use track 201, but each command selects a different player.

| Format | BASIC command | File on the AVBanger share |
| --- | --- | --- |
| WAV audio | `PRINT #-2,"MUSIC 201"` | [music/201-avb-sunrise.wav](music/201-avb-sunrise.wav) |
| MIDI song | `PRINT #-2,"SONG 201"` | [songs/201-avb-sunrise.mid](songs/201-avb-sunrise.mid) |
| SN76489 chip tune | `PRINT #-2,"CHIP 201"` | [chip/201-avb-sunrise.vgm](chip/201-avb-sunrise.vgm) |

The players can overlap. To hear each version on its own, stop playback before trying the next command.

```basic
PRINT #-2,"STOP"
```

## Restore a missing file

Download the file from the table and copy it into the matching folder on the Pi’s `AVBanger` network share. Keep the filename intact. For example, put the MIDI file directly in `songs`. If you already use track 201 for your own music, check for a filename conflict before copying.

AVB Sunrise is an original [CC0 composition](CC0-1.0.txt). See the [media generator](../tools/make_demo_media.py) and [additional MIDI demos](../songs/README.md).
