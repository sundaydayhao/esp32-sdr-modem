#pragma once
/* On/off keying pulse-width extractor. Pure DSP, host testable. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SDR_OOK_PULSES 64U

typedef struct {
    float floor, peak;
    bool high;
    uint32_t length, count;
    uint32_t widths[SDR_OOK_PULSES]; /* microseconds, alternating levels */
} sdr_ook_t;

/* Called for each burst, after 10 ms of silence. */
typedef void (*sdr_ook_frame_cb_t)(const uint32_t *widths, uint32_t count, void *ctx);

void sdr_ook_reset(sdr_ook_t *ook);
void sdr_ook_push(sdr_ook_t *ook, const uint8_t *iq, size_t bytes, uint32_t sample_rate_hz,
                  sdr_ook_frame_cb_t cb, void *ctx);
/* "Raw OOK pulse widths (us):" followed by as many values as fit. */
void sdr_ook_format(const uint32_t *widths, uint32_t count, char *text, size_t size);
