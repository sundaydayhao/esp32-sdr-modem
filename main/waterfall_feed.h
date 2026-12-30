#pragma once
/* Carries decimated RX or TX audio from the real-time tasks to the LCD. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "audio_decim.h"
#include "esp_err.h"
#include "spectrum.h"

#define WATERFALL_SOURCE_RX 0U
#define WATERFALL_SOURCE_TX 1U

typedef struct {
    int16_t samples[SPECTRUM_MAX_SAMPLES];
    size_t count;
    uint32_t sample_rate_hz;
    uint32_t source_key;
    uint32_t sequence;
} spectrum_msg_t;

/* One per producing task; zero is a valid initial state. */
typedef struct {
    int16_t latest[SPECTRUM_BLOCK_SAMPLES];
    int16_t pending[SPECTRUM_BLOCK_SAMPLES];
    size_t pending_count;
    uint32_t sequence;
    audio_decim_state_t decim;
    uint32_t resample_phase;
} waterfall_stream_t;

esp_err_t waterfall_feed_init(void);
/* Only the source matching the current role reaches the display. */
void waterfall_feed_set_tx_role(bool tx);
void waterfall_stream_init(waterfall_stream_t *stream);
void waterfall_stream_append(waterfall_stream_t *stream, uint32_t source_key,
                             const int16_t *samples, size_t count, uint32_t source_rate_hz);
bool waterfall_feed_receive(spectrum_msg_t *msg);
/* Strongest tone on screen, reported back for diagnostics. */
void waterfall_feed_set_peak_hz(int hz);
int waterfall_feed_peak_hz(void);
