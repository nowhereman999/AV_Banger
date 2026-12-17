/* midi.h - General MIDI synth (libfluidsynth) + MIDI byte-stream parser.
 * The parser is per-link (running status / sysex state live in midi_in_t);
 * the synth is global. Build with -DNO_MIDI to compile a silent stub. */
#ifndef MIDI_H
#define MIDI_H
#include <stdint.h>
typedef struct {
    uint8_t status;          /* running status (0 = none) */
    uint8_t need, have;      /* data bytes expected / received */
    uint8_t d[2];
    uint8_t in_sysex;
    uint8_t sx[128]; uint8_t sxn;
} midi_in_t;

void     midi_set_profile(int legacy);   /* before midi_init: 0 = calibrated (song engine), 1 = legacy */
int      midi_profile_legacy(void);
/* 0 ok; bank loads in background. Calibrated profile: polyphony is fixed at 256
 * (song profile) and bank should be the song bank. Legacy: bank = GM soundfont. */
int      midi_init(const char *bank, uint32_t rate, int polyphony);
/* Call once at start, before any bank is loaded (also with -M off: songs load a bank too). FluidSynth tries its SF2
 * loader first and prints "Not a SoundFont file" for a DLS bank (AppleGS-vlc-compat.dls) before the DLS loader reads it.
 * This quiets that one expected message for banks named *.dls (one info line instead); every other FluidSynth
 * message, and a real load failure, is shown as before. bank may be NULL or empty. */
void     midi_bank_probe_quiet(const char *bank);
unsigned midi_output_rate(void);       /* mixer rate, 0 if MIDI disabled */
void     midi_shutdown(void);
int      midi_enabled(void);       /* synth exists */
int      midi_ready(void);         /* soundfont loaded */
void     midi_in_reset(midi_in_t *m);
void     midi_in_byte(midi_in_t *m, uint8_t b);   /* feed one raw MIDI byte */
int      midi_play(const uint8_t *body, unsigned n); /* 0 OK, 2 invalid, 3 disabled, 4 full */
void     midi_panic(void);         /* live bus only: all sound off + reset controllers on 16 ch */
void     midi_gm_reset(void);      /* live bus only: reset to a fresh engine state */
void     midi_set_vol(uint8_t v);  /* MIDI bus volume 0..255 (255 = unity) */
uint8_t  midi_vol(void);
/* audio thread: render n frames and add into the int32 stereo accumulator */
void     midi_render_add(int32_t *acc, uint32_t n);
void     midi_live_render_add(int32_t *acc, uint32_t n);   /* v1.3: live MIDI bus only */
void     midi_song_render_add(int32_t *acc, uint32_t n);   /* v1.3: MIDI song bus only */
uint32_t midi_events(void);        /* channel/sysex messages delivered to the synth */
unsigned midi_active_voices(void);  /* live + song */
unsigned midi_live_voices(void);
uint32_t midi_ring_drops(void);
uint32_t midi_engine_swaps(void);
int      midi_spare_ready(void);      /* pristine engine ready for the next reset */    /* GM/GS resets served by a pristine engine */
uint16_t midi_peak(void);
/* Bank switch (sfbank.c), calibrated profile only (legacy and MIDI off: no-ops that return 0).
 * park: live MIDI goes silent and every live engine is deleted (so the old bank can be freed); 0 ok,
 * -1 the audio thread did not answer within ms (nothing changed). resume: build the live engine on
 * BANK (the bank switch has already loaded it). Events sent while parked are dropped. */
int      midi_bank_park(unsigned ms);
void     midi_bank_resume(const char *bank);          /* peak |sample| (int16 scale) since last call */
#endif
