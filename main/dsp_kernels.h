#pragma once

/* DSP kernels shared by firmware and host tests. The firmware build uses
 * Espressif esp-dsp (optimised for ESP32-P4); host builds use the portable C
 * below, which follows the same conventions. */

#include <math.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef ESP_PLATFORM
#include "dsps_dotprod.h"
#include "dsps_fft2r.h"
#include "dsps_wind_blackman.h"
#include "dsps_wind_hann.h"
#endif

/* sum(a[i] * b[i]). len must be positive. The P4 routine also loads (but does
 * not use) element [len] of both inputs, so keep one readable float there. */
static inline float dsp_dotprod(const float *a, const float *b, int len)
{
    float result = 0.0f;
#ifdef ESP_PLATFORM
    dsps_dotprod_f32(a, b, &result, len);
#else
    for (int i = 0; i < len; ++i) result += a[i] * b[i];
#endif
    return result;
}

/* sum(a[i * step_a] * b[i * step_b]); same constraints as dsp_dotprod. */
static inline float dsp_dotprod_step(const float *a, const float *b, int len,
                                     int step_a, int step_b)
{
    float result = 0.0f;
#ifdef ESP_PLATFORM
    dsps_dotprode_f32(a, b, &result, len, step_a, step_b);
#else
    for (int i = 0; i < len; ++i) result += a[i * step_a] * b[i * step_b];
#endif
    return result;
}

static inline void dsp_window_hann(float *window, int len)
{
#ifdef ESP_PLATFORM
    dsps_wind_hann_f32(window, len);
#else
    for (int i = 0; i < len; ++i)
        window[i] = 0.5f - 0.5f * cosf(6.28318530717958647692f * i / (len - 1));
#endif
}

static inline void dsp_window_blackman(float *window, int len)
{
#ifdef ESP_PLATFORM
    dsps_wind_blackman_f32(window, len);
#else
    for (int i = 0; i < len; ++i) {
        const float phase = 6.28318530717958647692f * i / (len - 1);
        window[i] = 0.42f - 0.5f * cosf(phase) + 0.08f * cosf(2.0f * phase);
    }
#endif
}

/* Builds the shared twiddle table. esp-dsp keeps one table for all users, so it
 * is always created at the configured maximum size. Safe to call repeatedly;
 * call once before starting tasks that run FFTs concurrently. */
static inline bool dsp_fft_init(void)
{
#ifdef ESP_PLATFORM
    return dsps_fft2r_init_fc32(NULL, CONFIG_DSP_MAX_FFT_SIZE) == ESP_OK;
#else
    return true;
#endif
}

/* In-place forward FFT of n complex values stored as re, im, re, im, ...
 * n is a power of two; output is in natural bin order, unscaled. */
static inline bool dsp_fft_complex(float *data, int n)
{
#ifdef ESP_PLATFORM
    if (!dsp_fft_init() || n > dsps_fft_w_table_size) return false;
    return dsps_fft2r_fc32(data, n) == ESP_OK &&
           dsps_bit_rev_fc32(data, n) == ESP_OK;
#else
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            for (int c = 0; c < 2; ++c) {
                const float t = data[2 * i + c];
                data[2 * i + c] = data[2 * j + c];
                data[2 * j + c] = t;
            }
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        for (int k = 0; k < len / 2; ++k) {
            const float angle = -6.28318530717958647692f * k / len;
            const float wr = cosf(angle), wi = sinf(angle);
            for (int base = k; base < n; base += len) {
                float *even = &data[2 * base], *odd = &data[2 * (base + len / 2)];
                const float vr = odd[0] * wr - odd[1] * wi;
                const float vi = odd[0] * wi + odd[1] * wr;
                odd[0] = even[0] - vr;
                odd[1] = even[1] - vi;
                even[0] += vr;
                even[1] += vi;
            }
        }
    }
    return true;
#endif
}
