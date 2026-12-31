#pragma once
#include "sdr_dc.h"
#include "sdr_types.h"

#define SDR_DECIM_TAPS 101
#define SDR_SSB_TAPS 193
#define SDR_WFM_TAPS 31
typedef void (*sdr_pcm_cb_t)(const int16_t *pcm, size_t count, void *context);
typedef struct {
    sdr_mode_t mode;
    float taps[SDR_DECIM_TAPS], band_i[SDR_SSB_TAPS], band_q[SDR_SSB_TAPS];
    /* Delay lines are mirrored (written twice) so each convolution reads one
     * contiguous window, newest sample first. */
    float in_i[2 * SDR_DECIM_TAPS], in_q[2 * SDR_DECIM_TAPS];
    float side_i[2 * SDR_SSB_TAPS], side_q[2 * SDR_SSB_TAPS];
    unsigned input_pos, side_pos, phase, pcm_count;
    /* WFM channel filter ahead of the discriminator. */
    float chan_taps[SDR_WFM_TAPS], narrow_taps[SDR_WFM_TAPS];
    float chan_i[2 * SDR_WFM_TAPS], chan_q[2 * SDR_WFM_TAPS];
    unsigned chan_pos;
    /* WFM signal quality: weak is 0 for a clean carrier and 1 for a noisy one. */
    float power_sum, power_square_sum, weak, highcut;
    unsigned power_count;
    bool narrow;
    unsigned bandwidth_hz; /* WFM channel filter; 0 follows signal quality */
    bool agc; /* audio AGC for every mode except FM; on after init */
    /* CW: beat oscillator. DSB/SAM: carrier recovery loop. */
    float osc_phase, osc_step;
    float agc_peak, agc_release;
    float previous_i, previous_q, dc_input, dc_output, deemphasis;
    sdr_dc_t dc;
    bool remove_dc, shift;
    unsigned shift_phase;
    bool have_i;
    uint8_t saved_i;
    int16_t pcm[128];
    sdr_pcm_cb_t callback;
    void *context;
} sdr_demod_t;

bool sdr_demod_init(sdr_demod_t *d, sdr_mode_t mode, sdr_pcm_cb_t callback, void *context);
/* live: the IQ comes from a tuner set per sdr_tune_offset_hz(), so the voice
 * modes must be shifted back from their offset. Recorded IQ is centred on the
 * dial: leave this off for replay. Call after sdr_demod_init(). */
void sdr_demod_set_live(sdr_demod_t *d, bool live);
/* WFM only: total channel bandwidth in Hz, or 0 to follow signal quality.
 * Call from the thread that pushes IQ. */
void sdr_demod_set_bandwidth(sdr_demod_t *d, unsigned bandwidth_hz);
void sdr_demod_push(sdr_demod_t *d, const uint8_t *iq, size_t bytes);
