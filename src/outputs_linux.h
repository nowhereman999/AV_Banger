/* outputs_linux.h - AV_Banger 1.3 extra outputs (Linux/ALSA): USB DACs on outputs 1-4,
 * Bluetooth A2DP (BlueALSA, SBC) on output 5, HDMI multichannel on output 8.
 * Output 0 stays the -D device in main_linux.c.
 * See docs/OUTPUTS.md. */
#ifndef OUTPUTS_LINUX_H
#define OUTPUTS_LINUX_H
/* usbmap: comma list of USB port paths for outputs 1-4 (NULL = Pi 3 default
 *         "1-1.2,1-1.3,1-1.4,1-1.5"; "off" = no USB outputs)
 * hdmi:   NULL/"off" = no HDMI output; "on" = 8 channels; "2"/"6"/"8" = channels;
 *         "CH:PCM" = channels on another ALSA device (probed directly, opened via plug)
 * bt:     NULL/"off" = no Bluetooth output (default); "AA:BB:CC:DD:EE:FF" = that paired headset/speaker
 *         through BlueALSA (bluealsa:DEV=<addr>,PROFILE=a2dp); "pcm:NAME" = any other ALSA PCM;
 *         "test" = test sink (COCOMIXER_TEST_USBDEV=null). Music only: left out of "all outputs" (FF).
 * rt_prio: writer threads ask for SCHED_FIFO rt_prio-1 (just below the audio thread; 0 = none).
 * Returns 0 (outputs that are missing are simply absent; they come and go at runtime). */
int      outputs_init(unsigned rate, unsigned period, unsigned periods, int rt_prio, const char *usbmap, const char *hdmi,
                      const char *bt);
/* 1 if s is a valid -a value (off, a Bluetooth address, pcm:NAME or test) */
int      outputs_bt_valid(const char *s);
void     outputs_shutdown(void);
/* counters for the stats line: total underruns / drift corrections over outputs 1-8 (Bluetooth included) */
unsigned outputs_underruns(void);
unsigned outputs_drift_fixes(void);
#endif
