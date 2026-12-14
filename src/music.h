/* music.h - streamed music player: decoder (MP3 via minimp3, WAV, Ogg Vorbis via stb_vorbis, FLAC via dr_flac,
 * AAC .m4a/.aac via src/aac.c + FAAD2) feeding
 * a lock-free SPSC ring buffer read by the audio thread. Portable core;
 * file access via stdio (Circle: provide stdio over FatFs or swap later). */
#ifndef MUSIC_H
#define MUSIC_H
#include <stdint.h>
enum { MUS_STOP = 0, MUS_PLAY = 1, MUS_PAUSE = 2 };
void     music_init(uint32_t rate, const char *dir);
void     music_play(unsigned track, int loop);   /* tracks are 1-based */
void     music_stop(void);
void     music_pause(void);
void     music_resume(void);
int      music_state(void);
unsigned music_track(void);
unsigned music_track_count(void);
unsigned music_rescan(void);
uint32_t music_starves(void);
/* 1.3 (CoCoMp3 / DY-SV5W emulation): play any MP3/WAV/OGG/FLAC/AAC file by path. tag is what
 * music_track() reports while it plays. start_ms > 0 starts part-way in (MP3: frame-exact skip
 * without decoding, WAV: byte seek, OGG: stb_vorbis seek, FLAC/AAC: sample-exact seek). */
void     music_play_file(const char *path, unsigned tag, int loop, uint32_t start_ms);
uint32_t music_pos_ms(void);          /* position of what has been heard so far (start + frames played) */
uint32_t music_ended(void);           /* counts tracks that reached their end by themselves */
int      music_track_path(unsigned track, char *out, unsigned outsz);  /* numbered track -> its file; 0 ok */
/* 1.4 start position and seek (BASIC MUSIC n,loop,pos / SEEK 1,pos, short 26/27). Positions are ms
 * (MUS_POS_MS) or hundredths of a percent of the file's length (MUS_POS_PCT, 0-10000). At or past the
 * end: a looping track wraps (the position within the loop), any other track ends at once (STREAM_END).
 * MP3 seeks use a frame index built in the decoder thread (exact length, frame-exact position); WAV byte
 * seek, OGG / FLAC / AAC sample-exact. Nothing of it runs in the audio thread. */
enum { MUS_POS_MS = 0, MUS_POS_PCT = 1 };
void     music_play_at(unsigned track, int loop, uint32_t val, int mode);
int      music_seek(uint32_t val, int mode);          /* -1 = nothing playing */
uint32_t music_total_ms(void);                        /* length of what plays, 0 = unknown (yet) */
uint32_t music_now_ms(void);                          /* position in the file (a looping track wraps) */
uint32_t music_read(int16_t *out, uint32_t frames);  /* audio thread: stereo (3-8 ch music downmixed) */
/* 1.4 multichannel: frames with *nch channels each (2 for mono/stereo files, 3-8 for multichannel
 * FLAC / WAV / Ogg / AAC); pos[] gets each channel's position (chmap.h CP_*). out must hold frames * MUS_MAXCH. */
#define MUS_MAXCH 8
uint32_t music_read_mc(int16_t *out, uint32_t frames, unsigned *nch, uint8_t pos[MUS_MAXCH]);
unsigned music_channels(void);                       /* channels of what is playing / queued: 2 or 3-8 */
int      music_service(void);                        /* decoder thread; 0 = idle */
#endif
