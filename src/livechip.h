/* livechip.h - AV_Banger v1.0 live chip register mode.
 * Up to 4 emulated sound chips ("slots") that the CoCo drives with register
 * writes over serial, e.g. a game's own SN76489 / AY / SID / OPL music driver.
 * Writes are time-stamped on arrival (or by CoCo frame ticks) and applied
 * sample-accurately a fixed latency later, which removes serial jitter. */
#ifndef LIVECHIP_H
#define LIVECHIP_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define LC_SLOTS 4
enum {
    LC_NONE = 0,
    LC_SN76489 = 1,   /* TI SN76489/SN76489A: 15-bit noise, /8 clock, default 3.579545 MHz */
    LC_SN76494 = 2,   /* SN76494/SN76496 family without /8 prescaler: default 0.447443 MHz (x8 = same pitch) */
    LC_SEGAPSG = 3,   /* Sega Master System / Game Gear PSG (16-bit noise, GG stereo port) */
    LC_AY8910 = 4,    /* GI AY-3-8910/8912/8913: default 1.7897725 MHz */
    LC_YM2149 = 5,    /* Yamaha YM2149 (Atari ST): default 2 MHz */
    LC_SID6581 = 6,   /* MOS 6581 (reSIDfp): default 985248 Hz (PAL C64) */
    LC_SID8580 = 7,   /* MOS 8580 */
    LC_OPL2 = 8,      /* YM3812: default 3.579545 MHz */
    LC_OPL3 = 9,      /* YMF262: default 14.31818 MHz, ports 0 and 1 */
    LC_OPLL = 10,     /* YM2413: default 3.579545 MHz */
    LC_TYPES = 11
};
void     lc_init(uint32_t rate);
void     lc_shutdown(void);
void     lc_set_sid_engine(int e);   /* 1 = reSID (default), 0 = reSIDfp; applies to later lc_attach */
/* control (command thread) */
int      lc_attach(unsigned slot, unsigned type, uint32_t clock_hz);   /* 0 ok; type 0 detaches */
int      lc_type(unsigned slot);
uint32_t lc_clock(unsigned slot);
void     lc_reset(unsigned slot);
void     lc_set_vol(unsigned slot, uint8_t vol, uint8_t pan);  /* pan 0 L, 128 centre, 255 R */
void     lc_set_bus_vol(uint8_t vol);
uint8_t  lc_bus_vol(void);
/* register writes: port 0/1 (OPL3 bank, or SN76489 GG stereo when port 1) */
void     lc_write(unsigned slot, unsigned port, uint8_t reg, uint8_t val);
void     lc_write_data(unsigned slot, uint8_t val);        /* SN76489: raw data byte */
/* timing: tick mode (writes between ticks land together at tick time) */
void     lc_tick(void);
void     lc_set_tick_rate(uint32_t centi_hz);   /* 0 = off (arrival time), e.g. 5994 = 59.94 Hz */
void     lc_set_latency(uint32_t ms);           /* default 30 ms */
uint32_t lc_writes(void);
uint32_t lc_overflows(void);
/* audio thread */
void     lc_render_add(int32_t *acc, uint32_t frames);
#ifdef __cplusplus
}
#endif
#endif
