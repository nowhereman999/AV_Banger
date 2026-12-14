/* chipmus.h - "chip music" bus (AV_Banger v1.0): plays retro music files
 * numbered like songs from BASE/chip (NNN-name.ext, 1..65535):
 *   SID (PSID/RSID, multi-SID)          libsidplayfp + reSIDfp
 *   VGM/VGZ/S98/DRO/GYM                 AV_Banger + ymfm (OPL2/OPL3/OPL4 FM, SN76489, AY, YM2612...)
 *   MOD/XM/S3M/IT/MPTM/... trackers     libopenmpt
 *   NSF/NSFE/GBS/SPC/SAP/KSS/AY/HES     game-music-emu
 *   RAD/IMF/HSC/D00/CMF/A2M/...         AdPlug (Nuked OPL3)
 *   YM (Atari ST / Spectrum)            StSound (if built)
 *   MDX (+PDX) (Sharp X68000)           mdxmini, YM2151 via ymfm (if built)
 *   PMD .M/.M2/.MZ, FMP .OPI/.OVI/.OZI   98fmplayer fmdriver + libopna (NEC PC-98/PC-88 YM2608, if built)
 *   Musica / Musica II .MUS (CoCo)       src/cocomus.cpp, original 4-voice wavetable player (always built)
 *   Orchestra-90 CC .ORC/.ASC (CoCo)     src/cocomus.cpp, original Music Language compiler + synth (always)
 *   Bells & Whistles II .BW2/.BWII/.BIN  src/cocomus.cpp, original 4-voice wavetable/envelope player (always)
 * A decoder thread renders ahead into a ring; the audio thread only copies,
 * applies volume/fade and reports position, loops and end of track. */
#ifndef CHIPMUS_H
#define CHIPMUS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { CHIP_STOP = 0, CHIP_PLAY = 1, CHIP_PAUSE = 2, CHIP_LOADING = 3 };
enum { CF_NONE = 0, CF_SID = 1, CF_VGM = 2, CF_TRACKER = 3, CF_GME = 4, CF_ADPLUG = 5, CF_YM = 6, CF_PMD = 7, CF_MDX = 8,
       CF_MUSICA = 9, CF_ORCH90 = 10, CF_BWII = 11 };
/* capability bits (VERSION reply) */
#define CAP_SID     0x0001
#define CAP_VGM     0x0002
#define CAP_TRACKER 0x0004
#define CAP_GME     0x0008
#define CAP_ADPLUG  0x0010
#define CAP_YM      0x0020
#define CAP_PMD     0x0040      /* PC-98 PMD / FMP */
#define CAP_MDX     0x0080      /* X68000 MDX */
#define CAP_LIVECHIP 0x0100
#define CAP_EVENTS  0x0200
#define CAP_MIDI    0x0400
#define CAP_MUSICA  0x0800      /* CoCo Musica / Musica II .MUS (always) */
#define CAP_ORCH90  0x1000      /* CoCo Orchestra-90 CC .ORC/.ASC (always) */
#define CAP_BWII    0x2000      /* CoCo Bells & Whistles II .BW2/.BWII/.BIN (always) */
#define CAP_BASIC   0x4000      /* 1.2: this serial link also takes BASIC text + the BREAK hello */
#define CAP_OUTPUTS 0x8000      /* 1.3: numbered outputs, pan, speakers, routing (always) */
void     chipmus_init(uint32_t rate, const char *dir);
void     chipmus_shutdown(void);
unsigned chipmus_caps(void);
/* n = tune number, sub = subtune (1-based, 0 = file default) */
void     chipmus_play(unsigned n, unsigned sub, int loop);
void     chipmus_switch(unsigned n, unsigned sub, int loop, unsigned fade_tenths);
void     chipmus_stop(unsigned fade_tenths);
void     chipmus_pause(void);
void     chipmus_resume(void);
void     chipmus_subtune(unsigned sub);       /* restart current tune at subtune */
void     chipmus_set_vol(uint8_t v);
uint8_t  chipmus_vol(void);
void     chipmus_set_tempo(uint8_t pct);      /* 10..255 %, 0 = 100 (tracker/VGM/GME) */
uint8_t  chipmus_tempo(void);
int      chipmus_state(void);
unsigned chipmus_num(void);
unsigned chipmus_sub(void);
unsigned chipmus_subcount(void);
int      chipmus_format(void);
int      chipmus_loop(void);
uint32_t chipmus_pos_ms(void);
int      chipmus_order(void);                 /* tracker/AdPlug pattern order, -1 n/a */
int      chipmus_row(void);
uint32_t chipmus_starves(void);
unsigned chipmus_count(void);                 /* number of digit-prefixed files */
/* metadata for menus: title (NUL terminated, <= tmax-1 chars), format, subtunes */
int      chipmus_info(unsigned n, char *title, unsigned tmax, int *fmt, unsigned *subs);
/* cue points: fire EV_CUE once when reached (id 0..7) */
void     chipmus_cue_time(uint8_t id, uint32_t ms);
void     chipmus_cue_row(uint8_t id, uint8_t order, uint8_t row);
void     chipmus_cue_clear(void);
/* audio thread */
void     chipmus_render_add(int32_t *acc, uint32_t frames);
/* engine options (call before init): SID engine 0 = reSIDfp, 1 = reSID (lighter) */
void     chipmus_set_sid_engine(int e);
void     chipmus_set_tracker_interp(int taps);  /* 1,2,4,8 (default 4) */
void     chipmus_set_stereo_sep(int pct);       /* tracker stereo separation 0..200 (default 60) */
/* offline: render a file to a WAV (tests); returns frames or -1 */
long     chipmus_render_file(const char *path, unsigned sub, double seconds, const char *wav_out,
                             double *cpu_seconds, int *fmt);
#ifdef __cplusplus
}
#endif
#endif
