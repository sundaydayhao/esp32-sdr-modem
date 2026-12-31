/* FM discriminator, decimation and de-emphasis adapted from
 * esp32-rtlsdr-display/main/fm_receiver.c. P4 uses its existing ES8311 owner.
 * USB/LSB use a complex bandpass before taking the real audio component.
 * CW uses a narrow filter around the carrier and a beat oscillator. DSB and
 * SAM recover the carrier (Costas loop / PLL) and demodulate coherently. */
#include "sdr_demod.h"
#include "dsp_kernels.h"
#include <math.h>
#include <string.h>

#define PI 3.14159265358979323846f
/* Peak-tracking AGC: instant attack (never overshoots the target), slow release.
 * The gain ceiling keeps an empty channel from being amplified without limit. */
#define AGC_TARGET 0.45f
#define AGC_MAX_GAIN 200.0f
#define AGC_RELEASE_S 0.5f
#define CW_HALF_WIDTH_HZ 300
#define DRM_HALF_WIDTH_HZ 5500
/* Broadcast FM channel filter: wide for a clean station, narrow for a weak one. */
#define WFM_HALF_WIDTH_HZ 90000
#define WFM_WEAK_HALF_WIDTH_HZ 65000
/* M4/M2^2 of the input is 1 for a bare carrier and 2 for noise: 1.06 is about
 * 15 dB carrier-to-noise, 1.35 about 6 dB. */
#define WFM_CLEAN_RATIO 1.06f
#define WFM_WEAK_RATIO 1.35f
#define WFM_QUALITY_SAMPLES (SDR_AUDIO_RATE / 10)
/* Second-order carrier loop, about 100 Hz natural frequency at 48 kS/s. The
 * frequency term is limited to the +/-2 kHz capture range. */
#define LOOP_ALPHA 0.0185f
#define LOOP_BETA 1.7e-4f
#define LOOP_MAX_STEP (2 * PI * 2000 / SDR_AUDIO_RATE)
static float lowpass(unsigned k, unsigned count, float cutoff, float rate)
{
    float x = (float)k - (float)(count - 1) * 0.5f;
    float h = fabsf(x) < 0.01f ? 2 * cutoff / rate : sinf(2 * PI * cutoff * x / rate) / (PI * x);
    return h * (0.54f - 0.46f * cosf(2 * PI * k / (count - 1)));
}
static float phase_angle(float y, float x)
{
    if (fabsf(y) + fabsf(x) < 1e-10f) return 0;
    float a = fabsf(y) + 1e-12f;
    float r = x < 0 ? (x + a) / (a - x) : (x - a) / (x + a);
    float angle = (x < 0 ? 0.75f : 0.25f) * PI + (0.1963f * r * r - 0.9817f) * r;
    return y < 0 ? -angle : angle;
}
static void channel_taps(float *taps, float half_width)
{
    float sum = 0;
    for (unsigned k = 0; k < SDR_WFM_TAPS; ++k) {
        taps[k] = lowpass(k, SDR_WFM_TAPS, half_width, SDR_IQ_RATE);
        sum += taps[k];
    }
    for (unsigned k = 0; k < SDR_WFM_TAPS; ++k) taps[k] /= sum;
}
void sdr_demod_set_bandwidth(sdr_demod_t *d, unsigned bandwidth_hz)
{
    if (!d || d->bandwidth_hz == bandwidth_hz) return;
    d->bandwidth_hz = bandwidth_hz;
    channel_taps(d->chan_taps, bandwidth_hz ? bandwidth_hz / 2.0f : WFM_HALF_WIDTH_HZ);
    channel_taps(d->narrow_taps, bandwidth_hz ? bandwidth_hz / 2.0f : WFM_WEAK_HALF_WIDTH_HZ);
}
bool sdr_demod_init(sdr_demod_t *d, sdr_mode_t mode, sdr_pcm_cb_t cb, void *context)
{
    if (!d || !cb || !sdr_mode_has_audio(mode)) return false;
    memset(d, 0, sizeof(*d));
    d->mode = mode; d->callback = cb; d->context = context;
    d->agc = mode != SDR_WFM && mode != SDR_NFM;
    d->agc_release = expf(-1.0f / (AGC_RELEASE_S * SDR_AUDIO_RATE));
    channel_taps(d->chan_taps, WFM_HALF_WIDTH_HZ);
    channel_taps(d->narrow_taps, WFM_WEAK_HALF_WIDTH_HZ);
    /* This lowpass is also the AM/NFM channel filter. */
    float cutoff = mode == SDR_WFM ? 13000 : mode == SDR_NFM ? 10000 : mode == SDR_AM || mode == SDR_SAM ? 8000 : mode == SDR_DSB || mode == SDR_DRM ? 6000 : 14000;
    float sum = 0;
    for (unsigned k = 0; k < SDR_DECIM_TAPS; ++k) {
        d->taps[k] = lowpass(k, SDR_DECIM_TAPS, cutoff, SDR_IQ_RATE);
        sum += d->taps[k];
    }
    for (unsigned k = 0; k < SDR_DECIM_TAPS; ++k) d->taps[k] /= sum;
    for (unsigned k = 0; k < SDR_SSB_TAPS; ++k) {
        float x = (float)k - (SDR_SSB_TAPS - 1) * 0.5f;
        float h = lowpass(k, SDR_SSB_TAPS, 1500, SDR_AUDIO_RATE);
        float angle = 2 * PI * 1800 * x / SDR_AUDIO_RATE * (mode == SDR_LSB ? -1 : 1);
        d->band_i[k] = h * cosf(angle); d->band_q[k] = h * sinf(angle);
        /* CW reuses the taps as a plain lowpass on I and Q. */
        if (mode == SDR_CW) d->band_i[k] = lowpass(k, SDR_SSB_TAPS, CW_HALF_WIDTH_HZ, SDR_AUDIO_RATE);
        if (mode == SDR_DRM) d->band_i[k] = lowpass(k, SDR_SSB_TAPS, DRM_HALF_WIDTH_HZ, SDR_AUDIO_RATE);
    }
    if (mode == SDR_CW) d->osc_step = 2 * PI * SDR_CW_PITCH_HZ / SDR_AUDIO_RATE;
    if (mode == SDR_DRM) d->osc_step = 2 * PI * SDR_DRM_IF_HZ / SDR_AUDIO_RATE;
    return true;
}
void sdr_demod_set_live(sdr_demod_t *d, bool live)
{
    if (!d) return;
    d->shift = live && sdr_tune_offset_hz(d->mode) == SDR_IF_OFFSET_HZ;
    /* On recorded AM the carrier itself sits at 0 Hz: do not notch it. */
    /* Broadcast FM is tuned on the carrier: removing DC would notch it. */
    d->remove_dc = live && d->mode != SDR_WFM;
}
/* Stores a sample in a mirrored delay line and returns the new write position,
 * where the window newest..oldest starts. */
static inline unsigned push_mirrored(float *line_i, float *line_q, unsigned pos,
                                     unsigned length, float i, float q)
{
    pos = pos ? pos - 1 : length - 1;
    line_i[pos] = line_i[pos + length] = i;
    line_q[pos] = line_q[pos + length] = q;
    return pos;
}
static float wrap_phase(float phase)
{
    if (phase > PI) phase -= 2 * PI;
    else if (phase < -PI) phase += 2 * PI;
    return phase;
}
/* Filters around 0 Hz and beats the result up to a real intermediate
 * frequency. CW is first moved down from its tuning offset (the tuner sits
 * SDR_CW_PITCH_HZ below the dial, clear of the ADC DC term); DRM leaves its DC
 * carrier unused and needs no offset. */
static float if_audio(sdr_demod_t *d, float i, float q)
{
    float c = cosf(d->osc_phase), s = sinf(d->osc_phase);
    bool cw = d->mode == SDR_CW;
    d->side_pos = push_mirrored(d->side_i, d->side_q, d->side_pos, SDR_SSB_TAPS,
                                cw ? i * c + q * s : i, cw ? q * c - i * s : q);
    d->osc_phase = wrap_phase(d->osc_phase + d->osc_step);
    i = dsp_dotprod(d->side_i + d->side_pos, d->band_i, SDR_SSB_TAPS);
    q = dsp_dotprod(d->side_q + d->side_pos, d->band_i, SDR_SSB_TAPS);
    return 2 * (i * c - q * s);
}
/* Coherent detection. DSB has no carrier, so its Costas error uses I*Q; SAM
 * locks on the carrier itself. Both return the in-phase component. */
static float coherent_audio(sdr_demod_t *d, float i, float q)
{
    float c = cosf(d->osc_phase), s = sinf(d->osc_phase);
    float in_phase = i * c + q * s, quadrature = q * c - i * s;
    float error = d->mode == SDR_SAM ? phase_angle(quadrature, in_phase)
        : in_phase * quadrature / (in_phase * in_phase + quadrature * quadrature + 1e-9f);
    d->osc_step = fminf(fmaxf(d->osc_step + LOOP_BETA * error, -LOOP_MAX_STEP), LOOP_MAX_STEP);
    d->osc_phase = wrap_phase(d->osc_phase + d->osc_step + LOOP_ALPHA * error);
    return in_phase;
}
/* A weak station trades bandwidth and treble for less noise, as a car radio
 * does. The measure is taken ahead of the channel filter, so switching the
 * filter does not feed back into it. */
static void wfm_quality(sdr_demod_t *d, float i, float q)
{
    float power = i * i + q * q;
    d->power_sum += power; d->power_square_sum += power * power;
    if (++d->power_count < WFM_QUALITY_SAMPLES) return;
    float ratio = d->power_square_sum * d->power_count /
                  fmaxf(d->power_sum * d->power_sum, 1e-12f);
    float weak = (ratio - WFM_CLEAN_RATIO) / (WFM_WEAK_RATIO - WFM_CLEAN_RATIO);
    d->weak += 0.3f * (fminf(fmaxf(weak, 0), 1) - d->weak);
    if (d->weak > 0.6f) d->narrow = true;
    else if (d->weak < 0.3f) d->narrow = false;
    d->power_sum = d->power_square_sum = 0; d->power_count = 0;
}
static void sample(sdr_demod_t *d, uint8_t raw_i, uint8_t raw_q)
{
    float i = ((float)raw_i - 127.5f) / 128.0f, q = ((float)raw_q - 127.5f) / 128.0f;
    if (d->remove_dc) sdr_dc_remove(&d->dc, &i, &q);
    if (d->shift) { /* multiply by (-j)^n: moves +fs/4 down to 0 Hz */
        float t = i;
        switch (d->shift_phase++ & 3) {
        case 1: i = q; q = -t; break;
        case 2: i = -i; q = -q; break;
        case 3: i = -q; q = t; break;
        default: break;
        }
    }
    if (d->mode == SDR_WFM) {
        d->chan_pos = push_mirrored(d->chan_i, d->chan_q, d->chan_pos, SDR_WFM_TAPS, i, q);
        if (d->phase == 0) wfm_quality(d, d->chan_i[d->chan_pos], d->chan_q[d->chan_pos]);
        const float *taps = d->narrow ? d->narrow_taps : d->chan_taps;
        i = dsp_dotprod(d->chan_i + d->chan_pos, taps, SDR_WFM_TAPS);
        q = dsp_dotprod(d->chan_q + d->chan_pos, taps, SDR_WFM_TAPS);
        float a = phase_angle(q * d->previous_i - i * d->previous_q,
                              i * d->previous_i + q * d->previous_q);
        d->previous_i = i; d->previous_q = q;
        i = a * (SDR_IQ_RATE / (2 * PI * 75000)); q = 0;
    }
    d->input_pos = push_mirrored(d->in_i, d->in_q, d->input_pos, SDR_DECIM_TAPS, i, q);
    if (++d->phase < 6) return;
    d->phase = 0;
    i = dsp_dotprod(d->in_i + d->input_pos, d->taps, SDR_DECIM_TAPS);
    q = dsp_dotprod(d->in_q + d->input_pos, d->taps, SDR_DECIM_TAPS);
    float audio = i;
    if (d->mode == SDR_USB || d->mode == SDR_LSB) {
        d->side_pos = push_mirrored(d->side_i, d->side_q, d->side_pos, SDR_SSB_TAPS, i, q);
        audio = 2 * (dsp_dotprod(d->side_i + d->side_pos, d->band_i, SDR_SSB_TAPS) -
                     dsp_dotprod(d->side_q + d->side_pos, d->band_q, SDR_SSB_TAPS));
    } else if (d->mode == SDR_AM) audio = sqrtf(i * i + q * q);
    else if (d->mode == SDR_CW || d->mode == SDR_DRM) audio = if_audio(d, i, q);
    else if (d->mode == SDR_DSB || d->mode == SDR_SAM) audio = coherent_audio(d, i, q);
    else if (d->mode == SDR_NFM) {
        audio = phase_angle(q * d->previous_i - i * d->previous_q,
                            i * d->previous_i + q * d->previous_q) * (SDR_AUDIO_RATE / (2 * PI * 5000));
        d->previous_i = i; d->previous_q = q;
    }
    float dc = audio - d->dc_input + 0.995f * d->dc_output;
    d->dc_input = audio; d->dc_output = dc; audio = dc;
    if (d->mode == SDR_WFM || d->mode == SDR_NFM || d->mode == SDR_AM || d->mode == SDR_SAM) {
        /* WFM: 50 us; voice AM/NFM: about 5 kHz audio lowpass. */
        float alpha = d->mode == SDR_WFM ? 0.29411765f : 0.48f;
        d->deemphasis += alpha * (audio - d->deemphasis);
        audio = d->deemphasis;
    }
    if (d->mode == SDR_WFM) {
        d->highcut += (1 - 0.65f * d->weak) * (audio - d->highcut);
        audio = d->highcut;
    }
    if (d->agc) {
        d->agc_peak = fmaxf(fabsf(audio), d->agc_peak * d->agc_release);
        audio *= fminf(AGC_TARGET / fmaxf(d->agc_peak, 1e-9f), AGC_MAX_GAIN);
    }
    audio *= 24000;
    if (audio > 32767) audio = 32767;
    if (audio < -32768) audio = -32768;
    d->pcm[d->pcm_count++] = (int16_t)audio;
    if (d->pcm_count == 128) {
        d->callback(d->pcm, d->pcm_count, d->context); d->pcm_count = 0;
    }
}
void sdr_demod_push(sdr_demod_t *d, const uint8_t *iq, size_t bytes)
{
    if (!d || !iq || !d->callback) return;
    for (size_t n = 0; n < bytes; ++n) {
        if (!d->have_i) { d->saved_i = iq[n]; d->have_i = true; }
        else { sample(d, d->saved_i, iq[n]); d->have_i = false; }
    }
}
