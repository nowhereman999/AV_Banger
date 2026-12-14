#include "alsa_out.h"
#include "plat.h"
#include <alsa/asoundlib.h>
static snd_pcm_t *pcm;
static unsigned xruns;

int alsa_open(const char *dev, unsigned *rate, unsigned *period, unsigned periods)
{
    snd_pcm_hw_params_t *hw; snd_pcm_sw_params_t *sw;
    snd_pcm_uframes_t ps = *period, bs = (snd_pcm_uframes_t)*period * periods;
    int e;
    if ((e = snd_pcm_open(&pcm, dev, SND_PCM_STREAM_PLAYBACK, 0)) < 0) { plat_log("alsa open %s: %s", dev, snd_strerror(e)); return -1; }
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(pcm, hw);
    snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE);
    snd_pcm_hw_params_set_channels(pcm, hw, 2);
    snd_pcm_hw_params_set_rate_near(pcm, hw, rate, 0);
    snd_pcm_hw_params_set_period_size_near(pcm, hw, &ps, 0);
    snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &bs);
    if ((e = snd_pcm_hw_params(pcm, hw)) < 0) { plat_log("alsa hw params: %s", snd_strerror(e)); return -1; }
    snd_pcm_hw_params_get_period_size(hw, &ps, 0);
    snd_pcm_hw_params_get_buffer_size(hw, &bs);
    snd_pcm_sw_params_alloca(&sw);
    snd_pcm_sw_params_current(pcm, sw);
    snd_pcm_sw_params_set_start_threshold(pcm, sw, bs - ps);
    snd_pcm_sw_params_set_avail_min(pcm, sw, ps);
    snd_pcm_sw_params(pcm, sw);
    *period = (unsigned)ps;
    plat_log("alsa: %s %u Hz period %lu (%.1f ms) buffer %lu (%.1f ms)", dev, *rate,
             (unsigned long)ps, ps * 1000.0 / *rate, (unsigned long)bs, bs * 1000.0 / *rate);
    return 0;
}

int alsa_write(const int16_t *buf, unsigned frames)
{
    while (frames) {
        snd_pcm_sframes_t n = snd_pcm_writei(pcm, buf, frames);
        if (n == -EPIPE) { xruns++; plat_log("alsa: XRUN #%u", xruns); snd_pcm_prepare(pcm); continue; }
        if (n < 0) { if (snd_pcm_recover(pcm, (int)n, 1) < 0) return -1; continue; }
        buf += 2 * n; frames -= (unsigned)n;
    }
    return 0;
}
unsigned alsa_xruns(void) { return xruns; }
void alsa_close(void) { if (pcm) { snd_pcm_drop(pcm); snd_pcm_close(pcm); pcm = NULL; } }
