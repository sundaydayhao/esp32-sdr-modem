#include "waterfall_feed.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"

#define WATERFALL_SAMPLE_RATE_HZ SPECTRUM_SAMPLE_RATE_HZ
#define PREVIEW_SAMPLES 256U

static QueueHandle_t s_spectrum_queue;
static volatile bool s_tx_role;
static volatile int s_peak_hz;

esp_err_t waterfall_feed_init(void)
{
    s_spectrum_queue = xQueueCreateWithCaps(1, sizeof(spectrum_msg_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return s_spectrum_queue ? ESP_OK : ESP_ERR_NO_MEM;
}
void waterfall_feed_set_tx_role(bool tx) { s_tx_role = tx; }
void waterfall_feed_set_peak_hz(int hz) { s_peak_hz = hz; }
int waterfall_feed_peak_hz(void) { return s_peak_hz; }
bool waterfall_feed_receive(spectrum_msg_t *msg)
{
    return xQueueReceive(s_spectrum_queue, msg, 0) == pdTRUE;
}

void waterfall_stream_init(waterfall_stream_t *stream)
{
    if (!stream) {
        return;
    }

    memset(stream, 0, sizeof(*stream));
    audio_decim_init(&stream->decim);
}

static void publish_waterfall_block(uint32_t source_key, const waterfall_stream_t *stream)
{
    if (!s_spectrum_queue || !stream) {
        return;
    }
    if ((source_key == WATERFALL_SOURCE_TX) != s_tx_role) {
        return;
    }

    spectrum_msg_t msg = {
        .count = SPECTRUM_BLOCK_SAMPLES,
        .sample_rate_hz = WATERFALL_SAMPLE_RATE_HZ,
        .source_key = source_key,
        .sequence = stream->sequence,
    };
    memcpy(msg.samples, stream->latest, sizeof(msg.samples));
    (void)xQueueOverwrite(s_spectrum_queue, &msg);
}

static void waterfall_stream_append_samples(waterfall_stream_t *stream, uint32_t source_key,
                                            const int16_t *samples, size_t count)
{
    if (!stream || !samples || count == 0U) {
        return;
    }

    size_t offset = 0U;
    while (offset < count) {
        const size_t room = SPECTRUM_BLOCK_SAMPLES - stream->pending_count;
        size_t chunk = count - offset;
        if (chunk > room) {
            chunk = room;
        }
        memcpy(&stream->pending[stream->pending_count], &samples[offset],
               chunk * sizeof(stream->pending[0]));
        stream->pending_count += chunk;
        offset += chunk;

        if (stream->pending_count >= SPECTRUM_BLOCK_SAMPLES) {
            memcpy(stream->latest, stream->pending, sizeof(stream->latest));
            stream->pending_count = 0U;
            ++stream->sequence;
            publish_waterfall_block(source_key, stream);
        }
    }
}

void waterfall_stream_append(waterfall_stream_t *stream, uint32_t source_key,
                             const int16_t *samples, size_t count,
                             uint32_t source_rate_hz)
{
    if (!stream || !samples || count == 0U || source_rate_hz == 0U) {
        return;
    }

    if (source_rate_hz == WATERFALL_SAMPLE_RATE_HZ || source_rate_hz < WATERFALL_SAMPLE_RATE_HZ) {
        waterfall_stream_append_samples(stream, source_key, samples, count);
        return;
    }

    if ((source_rate_hz % WATERFALL_SAMPLE_RATE_HZ) == 0U) {
        int16_t preview[PREVIEW_SAMPLES];
        const uint32_t decimation = source_rate_hz / WATERFALL_SAMPLE_RATE_HZ;
        size_t offset = 0U;

        while (offset < count) {
            size_t chunk = count - offset;
            if (chunk > PREVIEW_SAMPLES) {
                chunk = PREVIEW_SAMPLES;
            }
            const size_t preview_count = audio_decim_process(&stream->decim, &samples[offset],
                                                      chunk, preview, decimation);
            waterfall_stream_append_samples(stream, source_key, preview, preview_count);
            offset += chunk;
        }
        return;
    }

    int16_t preview[PREVIEW_SAMPLES];
    size_t offset = 0U;

    while (offset < count) {
        size_t preview_count = 0U;
        while (offset < count && preview_count < PREVIEW_SAMPLES) {
            stream->resample_phase += WATERFALL_SAMPLE_RATE_HZ;
            if (stream->resample_phase >= source_rate_hz) {
                stream->resample_phase -= source_rate_hz;
                preview[preview_count++] = samples[offset];
            }
            ++offset;
        }
        waterfall_stream_append_samples(stream, source_key, preview, preview_count);
    }
}
