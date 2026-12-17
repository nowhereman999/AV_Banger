/* mixer.h - portable voice mixer core (no OS dependencies except plat.h) */
#ifndef MIXER_H
#define MIXER_H
#include <stdint.h>
#define MIX_VOICES   16
#define MIX_MAX_SFX  256
#define MIX_DEFAULT_OUT 0xFE /* omitted SFX output; follow hardware default */
#define MIX_AUTO     0xFF
int      mixer_sound(const uint8_t *data, unsigned len);
void     mixer_init(uint32_t rate);
int      mixer_set_sfx(unsigned idx, int16_t *data, uint32_t frames); /* takes ownership */
unsigned mixer_sfx_count(void);
int      mixer_sfx_loaded(unsigned idx); /* 1 if this slot has a sample */
int      mixer_play_sfx(int voice, unsigned sfx, uint8_t vol, int loop); /* voice or -1 */
int      mixer_play_sfx_ex(int voice, unsigned sfx, uint8_t vol, int loop, int protect); /* v0.5 */
void     mixer_set_auto_pool(uint8_t n);  /* auto voices 0..n-1 (0 = all) */
void     mixer_duck(uint8_t level, uint8_t tenths); /* music/song/MIDI buses -> level/255 */
uint8_t  mixer_duck_level(void);          /* current target */
void     mixer_stop_voice(unsigned voice);
void     mixer_stop_all(void);
void     mixer_set_voice_vol(unsigned voice, uint8_t vol);
void     mixer_set_master(uint8_t vol);
void     mixer_set_music_vol(uint8_t vol);
uint8_t  mixer_master(void);
uint8_t  mixer_music_vol(void);
uint16_t mixer_active_mask(void);
uint32_t mixer_clips(void);
void     mixer_set_limiter(int on);       /* master-bus limiter, default on */
int      mixer_limiter(void);
float    mixer_limiter_min_gain(void);    /* deepest gain since last call */
/* audio thread: render frames of s16 stereo (pulls music via music_read) */
/* optional extra source (e.g. MIDI synth) added to the bus before the limiter */
typedef void (*mixer_aux_fn)(int32_t *acc, uint32_t frames);
void     mixer_set_aux(mixer_aux_fn fn);
int      mixer_add_aux(mixer_aux_fn fn, int duck);   /* v1.0: more sources (duck=1: ducked bus) */
void     mixer_set_mono(int on);                     /* v1.0: L+R mono downmix (cassette feed) */
int      mixer_mono(void);
int      mixer_play_sfx_n(int voice, unsigned sfx, uint8_t vol, int loop, int protect, int notify);
void     mixer_render(int16_t *out, uint32_t frames);   /* output 0 into out; others through the sink */

/* ---- v1.3: numbered outputs, pan, speakers, bus routing ----
 * Output 0 is the -D device (always present, stereo). 1-4 = USB sockets, 5 = Bluetooth (-a, music only),
 * 8 = HDMI (6-7 spare).
 * Speaker roles follow the HDMI / CEA-861 slot order the Pi's HDMI uses: */
#define MIX_OUTS   9
#define MIX_MAXCH  8
#define MIX_ALLOUT 0xFF
enum { SPK_FL = 0, SPK_FR, SPK_LFE, SPK_FC, SPK_RL, SPK_RR, SPK_RLC, SPK_RRC };
enum { BUSR_STREAM = 1, BUSR_SONG = 2, BUSR_MIDI = 3, BUSR_CHIP = 4, BUSR_LIVE = 5 };
/* 1.4 sound (CAPS2 0800): bus 6 = every sfx voice (volume with 08 06 v, balance with frame 14) */
#define MIX_BUS_SFX 6
void     mixer_set_sfx_vol(uint8_t vol);                 /* 255 = unity (default) */
uint8_t  mixer_sfx_vol(void);
void     mixer_set_bus_pan(unsigned bus, uint8_t pan);   /* bus 1-6, 0 = all; 0 left, 128 centre (default), 255 right */
uint8_t  mixer_bus_pan(unsigned bus);
unsigned mixer_sfx_busy(int sfx, unsigned *loops);       /* playing one-shot voices of sfx (-1 = any); loops = looping ones */
/* 1.4 SAY (CAPS2 2000): sfx s is being made; it counts as one playing one-shot voice until the maker
 * calls hold(s, -1, gen) (after starting it). gen = mixer_stop_gen() when the hold was taken: a
 * mixer_stop_all() since then has dropped the hold, and the maker should drop the sound too. */
void     mixer_sfx_hold(unsigned s, int delta, uint32_t gen);
uint32_t mixer_stop_gen(void);
unsigned mixer_sfx_playing(unsigned s);                  /* active voices of sfx s (holds not counted) */
enum { VM_PAN = 0, VM_SPK = 1, VM_ROOM = 2 };
/* sink for outputs 1-8: called from the audio thread after each block */
typedef void (*mixer_sink_fn)(unsigned out, const int16_t *buf, uint32_t frames, unsigned nch);
void     mixer_set_sink(mixer_sink_fn fn);
/* present: nch 1-8 (0 = absent). role_ch[spk] = channel index of that speaker or -1 (NULL = slot order) */
void     mixer_set_output(unsigned out, unsigned nch, const int8_t *role_ch);
unsigned mixer_output_nch(unsigned out);               /* 0 = absent */
int      mixer_add_aux_bus(mixer_aux_fn fn, int duck, unsigned bus);
void     mixer_default_output(unsigned out); /* invalid out = no default destination */
void     mixer_route_bus(unsigned bus, unsigned out);  /* bus 1-5 (0 = all), out 0-8, FF = all wired outputs */
unsigned mixer_bus_route(unsigned bus);                /* one output (FF = all wired; several: the lowest) */
/* 1.4 multi-route: a set of outputs per bus. Bits 0-8 = outputs 0-8, MIX_RM_ALLWIRED = every output
 * that FF reaches (all present outputs except music-only Bluetooth). Mask 0 is ignored. */
#define MIX_RM_OUTS     0x01FFu
#define MIX_RM_ALLWIRED 0x8000u
void     mixer_route_bus_mask(unsigned bus, unsigned mask);
unsigned mixer_bus_route_mask(unsigned bus);           /* as set (bits 0-8 + MIX_RM_ALLWIRED) */
/* 1.4 bus placement on multichannel outputs (CAPS2 0080). A bus (1-5, 0 = all) plays:
 *   MIX_BP_FRONT          L on front left, R on front right (default; reset)
 *   MIX_BP_ROOM  angle    its stereo pair turned to a room angle (00 front, 40 right, 80 back, C0 left):
 *                         L and R sit 30 degrees either side of the angle (left kept on the listener's left)
 *   MIX_BP_SPK   spk      (L+R)/2 on ONE speaker 0-7 (0 FL 1 FR 2 LFE 3 FC 4 SL 5 SR 6 BL 7 BR)
 *   MIX_BP_SPKS  mask     a set of speakers (bit n = speaker n): left-side speakers get L, right-side R,
 *                         centre and sub (L+R)/2; one bit = as MIX_BP_SPK. FB = surround fill, FF = + sub
 * On a stereo output room = a balance (sin(angle)), speakers fold onto their side; mono outputs get L+R.
 * Placement is per bus and applies on every output the bus is routed to. */
enum { MIX_BP_FRONT = 0, MIX_BP_ROOM = 1, MIX_BP_SPK = 2, MIX_BP_SPKS = 3 };
void     mixer_place_bus(unsigned bus, unsigned mode, uint8_t pos);   /* bad mode / speaker / mask 0: ignored */
unsigned mixer_bus_place(unsigned bus);                /* mode << 8 | pos (0 = front, the default) */
/* float gains [ch][0..1] (from bus L, R) a bus with this placement gets on an output; for tests */
void     mixer_bus_gains(unsigned mode, uint8_t pos, unsigned out, float g[MIX_MAXCH][2]);
/* play on an auto voice: mode VM_PAN pos = pan (00 L, 80 C, FF R), VM_SPK pos = speaker 0-7,
 * VM_ROOM pos = angle (00 front, 40 right, 80 back, C0 left); out 0-8 or MIX_ALLOUT */
int      mixer_play_at(unsigned sfx, uint8_t vol, unsigned mode, uint8_t pos, unsigned out);
void     mixer_set_voice_pos(unsigned voice, unsigned mode, uint8_t pos);
void     mixer_set_voice_out(unsigned voice, unsigned out);
void     mixer_set_out_gain(unsigned out, uint8_t lvol, uint8_t rvol);
void     mixer_set_spk_gain(unsigned out, unsigned spk, uint8_t vol);
/* music-only output (Bluetooth): left out of "all outputs" (FF) in play commands and 3A; buses and
 * explicit output numbers still reach it */
void     mixer_set_out_music_only(unsigned out, int on);
/* float gains [ch][0..1] (from source L, R) a voice gets on an output; for tests */
void     mixer_voice_gains(unsigned mode, uint8_t pos, unsigned out, float g[MIX_MAXCH][2]);
#endif
