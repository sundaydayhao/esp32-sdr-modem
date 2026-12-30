#include "sdr_ook.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

void sdr_ook_reset(sdr_ook_t *ook)
{
    memset(ook, 0, sizeof(*ook));
    ook->floor = 0.01f;
    ook->peak = 0.05f;
}

void sdr_ook_push(sdr_ook_t *ook, const uint8_t *iq, size_t bytes, uint32_t sample_rate_hz,
                  sdr_ook_frame_cb_t cb, void *ctx)
{
    for (size_t n = 0; n + 1 < bytes; n += 2) {
        float i = ((float)iq[n] - 127.5f) / 128, q = ((float)iq[n + 1] - 127.5f) / 128;
        float p = i * i + q * q;
        ook->floor += (p - ook->floor) * (p < ook->floor ? 0.02f : 0.00005f);
        ook->peak = fmaxf(p, ook->peak * 0.99995f);
        float margin = fmaxf(0.015f, (ook->peak - ook->floor) * (ook->high ? 0.25f : 0.45f));
        bool high = p > ook->floor + margin;
        if (high != ook->high) {
            if (ook->count < SDR_OOK_PULSES && ook->length >= 12) ook->widths[ook->count++] = (uint32_t)((uint64_t)ook->length * 1000000 / sample_rate_hz);
            ook->length = 0; ook->high = high;
        }
        if (ook->length < sample_rate_hz) ++ook->length;
        if (!high && ook->length >= sample_rate_hz / 100 && ook->count) {
            cb(ook->widths, ook->count, ctx);
            ook->count = 0;
        }
    }
}

void sdr_ook_format(const uint32_t *widths, uint32_t count, char *text, size_t size)
{
    size_t used = (size_t)snprintf(text, size, "Raw OOK pulse widths (us):\n");
    for (uint32_t k = 0; k < count && used + 16 < size; ++k)
        used += (size_t)snprintf(text + used, size - used, "%lu ", (unsigned long)widths[k]);
}
