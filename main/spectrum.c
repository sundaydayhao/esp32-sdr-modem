#include "spectrum.h"
#include "dsp_kernels.h"

#include <math.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define SPECTRUM_BSS EXT_RAM_BSS_ATTR
#else
#define SPECTRUM_BSS
#endif

#define SPECTRUM_DISPLAY_SPAN_DB 60.0f
#define BLACKMAN_COHERENT_GAIN 0.42f
#define SPECTRUM_POWER_EPSILON 1.0e-10f

typedef struct {
    int sample_rate_hz;
    float window[SPECTRUM_FFT_SIZE];
    uint8_t ready;
} spectrum_tables_t;

static spectrum_tables_t s_tables SPECTRUM_BSS;
/* Interleaved re/im, as esp-dsp expects. */
static float s_fft[2U * SPECTRUM_FFT_SIZE] SPECTRUM_BSS __attribute__((aligned(16)));
static int16_t s_history[SPECTRUM_FFT_SIZE] SPECTRUM_BSS;
static size_t s_history_count;

static void prepare_tables(int sample_rate_hz)
{
    if (s_tables.ready && s_tables.sample_rate_hz == sample_rate_hz) {
        return;
    }

    s_tables.sample_rate_hz = sample_rate_hz;
    dsp_window_blackman(s_tables.window, SPECTRUM_FFT_SIZE);
    s_tables.ready = 1U;
}

void spectrum_reset(void)
{
    memset(s_history, 0, sizeof(s_history));
    s_history_count = 0U;
    s_tables.sample_rate_hz = 0;
}

void spectrum_analyze(const int16_t *samples, size_t count, int sample_rate_hz, spectrum_t *spectrum)
{
    if (!spectrum) {
        return;
    }
    memset(spectrum, 0, sizeof(*spectrum));
    spectrum->peak_dbfs = -120.0f;
    if (!samples || count == 0U || sample_rate_hz <= 0) {
        return;
    }

    if (count > SPECTRUM_BLOCK_SAMPLES) {
        count = SPECTRUM_BLOCK_SAMPLES;
    }
    if (s_tables.sample_rate_hz != sample_rate_hz) {
        spectrum_reset();
    }
    prepare_tables(sample_rate_hz);

    if (count >= SPECTRUM_FFT_SIZE) {
        memcpy(s_history, &samples[count - SPECTRUM_FFT_SIZE], sizeof(s_history));
        s_history_count = SPECTRUM_FFT_SIZE;
    } else {
        memmove(s_history, &s_history[count],
                (SPECTRUM_FFT_SIZE - count) * sizeof(s_history[0]));
        memcpy(&s_history[SPECTRUM_FFT_SIZE - count], samples,
               count * sizeof(s_history[0]));
        if (s_history_count + count >= SPECTRUM_FFT_SIZE) {
            s_history_count = SPECTRUM_FFT_SIZE;
        } else {
            s_history_count += count;
        }
    }

    const float vscale = 2.0f / (float)SPECTRUM_FFT_SIZE;
    for (size_t n = 0; n < SPECTRUM_FFT_SIZE; ++n) {
        s_fft[2U * n] = ((float)s_history[n] / 32768.0f) * s_tables.window[n] * vscale;
        s_fft[2U * n + 1U] = 0.0f;
    }
    if (!dsp_fft_complex(s_fft, SPECTRUM_FFT_SIZE)) {
        return;
    }

    float max_power = 0.0f;
    const uint32_t nyquist_hz = (uint32_t)sample_rate_hz / 2U;
    const size_t max_hz = SPECTRUM_BINS < nyquist_hz ? SPECTRUM_BINS : nyquist_hz;

    for (size_t hz = 1U; hz < max_hz; ++hz) {
        uint32_t fft_bin = (uint32_t)(((uint64_t)hz * SPECTRUM_FFT_SIZE +
                                      (uint32_t)sample_rate_hz / 2U) /
                                      (uint32_t)sample_rate_hz);
        if (fft_bin >= SPECTRUM_FFT_SIZE / 2U) {
            fft_bin = SPECTRUM_FFT_SIZE / 2U - 1U;
        }
        const float power = s_fft[2U * fft_bin] * s_fft[2U * fft_bin] +
                            s_fft[2U * fft_bin + 1U] * s_fft[2U * fft_bin + 1U];
        if (power > max_power) {
            max_power = power;
            spectrum->peak_bin = (int)hz;
        }

        const float db = 10.0f * log10f(power + SPECTRUM_POWER_EPSILON);
        const float norm = fminf(1.0f, fmaxf(0.0f,
                                  (db + SPECTRUM_DISPLAY_SPAN_DB) /
                                  SPECTRUM_DISPLAY_SPAN_DB));
        spectrum->bins[hz] = (uint8_t)lrintf(norm * 255.0f);
    }

    if (max_power > SPECTRUM_POWER_EPSILON) {
        const float full_scale_power = BLACKMAN_COHERENT_GAIN * BLACKMAN_COHERENT_GAIN;
        spectrum->peak_hz = spectrum->peak_bin;
        spectrum->peak_dbfs = 10.0f * log10f(max_power / full_scale_power);
    }
}
