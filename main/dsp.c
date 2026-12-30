#include "dsp.h"
#include "dsp_kernels.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_check.h"
#include "esp_heap_caps.h"

struct dsp_waterfall {
    dsp_waterfall_config_t cfg;
    dsp_waterfall_line_cb_t line_cb;
    void *line_cb_ctx;
    float *window;
    float *iq;      /* windowed input, interleaved re/im */
    float *spectrum; /* FFT work buffer, interleaved re/im */
    float *avg_db;
    uint8_t *bins;
    size_t samples_used;
    size_t fft_windows_seen;
    uint32_t test_phase;
    bool average_ready;
};

static const char *TAG = "dsp";

static bool is_power_of_two(size_t value)
{
    return value && ((value & (value - 1)) == 0);
}

static uint8_t db_to_u8(const dsp_waterfall_t *dsp, float db)
{
    const float min_db = (float)dsp->cfg.db_min;
    const float max_db = (float)dsp->cfg.db_max;
    float norm = (db - min_db) / (max_db - min_db);
    if (norm < 0.0f) {
        norm = 0.0f;
    } else if (norm > 1.0f) {
        norm = 1.0f;
    }
    return (uint8_t)(norm * 255.0f + 0.5f);
}

static void emit_fft_line(dsp_waterfall_t *dsp)
{
    const size_t n = dsp->cfg.fft_size;
    memcpy(dsp->spectrum, dsp->iq, 2 * n * sizeof(float));
    if (!dsp_fft_complex(dsp->spectrum, (int)n)) {
        return;
    }

    uint8_t *bins = heap_caps_malloc(n, MALLOC_CAP_8BIT);
    if (!bins) {
        return;
    }

    for (size_t out = 0; out < n; out++) {
        size_t idx = (out + n / 2) & (n - 1);
        float re = dsp->spectrum[2 * idx];
        float im = dsp->spectrum[2 * idx + 1];
        float power = (re * re + im * im) / ((float)n * (float)n);
        float db = 10.0f * log10f(power + 1.0e-12f);
        if (dsp->cfg.average_shift > 0) {
            float prev = dsp->average_ready ? dsp->avg_db[out] : db;
            db = prev + (db - prev) / (float)(1 << dsp->cfg.average_shift);
            dsp->avg_db[out] = db;
        }
        bins[out] = db_to_u8(dsp, db);
    }

    dsp->average_ready=true;
    dsp->line_cb(bins, n, dsp->line_cb_ctx);
    heap_caps_free(bins);
}

esp_err_t dsp_waterfall_create(const dsp_waterfall_config_t *config,
                               dsp_waterfall_line_cb_t line_cb,
                               void *line_cb_ctx,
                               dsp_waterfall_t **out)
{
    ESP_RETURN_ON_FALSE(config && line_cb && out, ESP_ERR_INVALID_ARG, TAG, "bad args");
    ESP_RETURN_ON_FALSE(is_power_of_two(config->fft_size), ESP_ERR_INVALID_ARG, TAG, "FFT size must be power of two");
    ESP_RETURN_ON_FALSE(dsp_fft_init(), ESP_ERR_NO_MEM, TAG, "FFT table init failed");
    ESP_RETURN_ON_FALSE(config->db_max > config->db_min, ESP_ERR_INVALID_ARG, TAG, "invalid dB range");

    dsp_waterfall_t *dsp = calloc(1, sizeof(*dsp));
    ESP_RETURN_ON_FALSE(dsp, ESP_ERR_NO_MEM, TAG, "no memory");
    dsp->cfg = *config;
    dsp->line_cb = line_cb;
    dsp->line_cb_ctx = line_cb_ctx;

    size_t n = dsp->cfg.fft_size;
    dsp->window = heap_caps_malloc(n * sizeof(float), MALLOC_CAP_8BIT);
    dsp->iq = heap_caps_aligned_alloc(16, 2 * n * sizeof(float), MALLOC_CAP_8BIT);
    dsp->spectrum = heap_caps_aligned_alloc(16, 2 * n * sizeof(float), MALLOC_CAP_8BIT);
    dsp->avg_db = heap_caps_malloc(n * sizeof(float), MALLOC_CAP_8BIT);
    dsp->bins = heap_caps_malloc(n, MALLOC_CAP_8BIT);
    if (!dsp->bins || !dsp->window || !dsp->iq || !dsp->spectrum || !dsp->avg_db) {
        dsp_waterfall_destroy(dsp);
        return ESP_ERR_NO_MEM;
    }

    dsp_window_hann(dsp->window, (int)n);
    for (size_t i = 0; i < n; i++) {
        dsp->avg_db[i] = (float)dsp->cfg.db_min;
    }

    *out = dsp;
    return ESP_OK;
}

void dsp_waterfall_destroy(dsp_waterfall_t *dsp)
{
    if (!dsp) {
        return;
    }
    heap_caps_free(dsp->window);
    heap_caps_free(dsp->iq);
    heap_caps_free(dsp->spectrum);
    heap_caps_free(dsp->avg_db);
    heap_caps_free(dsp->bins);
    free(dsp);
}

void dsp_waterfall_set_line_decimation(dsp_waterfall_t *dsp, size_t decimation)
{
    if (dsp) dsp->cfg.fft_line_decimation = decimation;
}

void dsp_waterfall_reset(dsp_waterfall_t *dsp)
{
    if (!dsp) return;
    dsp->samples_used = dsp->fft_windows_seen = 0;
    dsp->average_ready=false;
    for(size_t n=0;n<dsp->cfg.fft_size;++n)dsp->avg_db[n]=dsp->cfg.db_min;
}

esp_err_t dsp_waterfall_push_iq(dsp_waterfall_t *dsp, const uint8_t *iq, size_t len)
{
    ESP_RETURN_ON_FALSE(dsp && iq && ((len & 1) == 0), ESP_ERR_INVALID_ARG, TAG, "bad IQ buffer");
    const size_t n = dsp->cfg.fft_size;
    for (size_t i = 0; i + 1 < len; i += 2) {
        size_t pos = dsp->samples_used++;
        dsp->iq[2 * pos] = (((float)iq[i] - 127.5f) / 128.0f) * dsp->window[pos];
        dsp->iq[2 * pos + 1] = (((float)iq[i + 1] - 127.5f) / 128.0f) * dsp->window[pos];
        if (dsp->samples_used == n) {
            dsp->fft_windows_seen++;
            size_t decimation = dsp->cfg.fft_line_decimation ? dsp->cfg.fft_line_decimation : 1;
            if ((dsp->fft_windows_seen % decimation) == 0) {
                emit_fft_line(dsp);
            }
            dsp->samples_used = 0;
        }
    }
    return ESP_OK;
}

void dsp_waterfall_generate_test_line(dsp_waterfall_t *dsp)
{
    if (!dsp) {
        return;
    }

    const size_t n = dsp->cfg.fft_size;
    uint8_t *bins = heap_caps_malloc(n, MALLOC_CAP_8BIT);
    if (!bins) {
        return;
    }

    uint32_t phase = dsp->test_phase++;
    int tone_a = (int)((phase * 3U) % n);
    int tone_b = (int)((n - ((phase * 5U) % n)) % n);
    for (size_t i = 0; i < n; i++) {
        int dist_a = abs((int)i - tone_a);
        int dist_b = abs((int)i - tone_b);
        if (dist_a > (int)n / 2) {
            dist_a = (int)n - dist_a;
        }
        if (dist_b > (int)n / 2) {
            dist_b = (int)n - dist_b;
        }
        int value = 16 + (int)((i * 37U + phase * 11U) & 0x1f);
        value += 220 / (dist_a + 1);
        value += 160 / (dist_b + 2);
        if (value > 255) {
            value = 255;
        }
        bins[i] = (uint8_t)value;
    }
    dsp->line_cb(bins, n, dsp->line_cb_ctx);
    heap_caps_free(bins);
}

size_t dsp_waterfall_fft_size(const dsp_waterfall_t *dsp)
{
    return dsp ? dsp->cfg.fft_size : 0;
}
