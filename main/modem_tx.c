#include "modem_tx.h"
#include <string.h>
#include "audio_input.h"
#include "board_config.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "modem_image.h"
#include "psk_tx.h"
#include "rsid.h"
#include "sdr_service.h"
#include "waterfall_feed.h"

#define TX_CHUNK_SAMPLES 256U

static const char *TAG = "psk-tx";
static QueueHandle_t s_tx_queue;
static waterfall_stream_t s_tx_waterfall;
static psk_tx_t s_tx_modem EXT_RAM_BSS_ATTR;
static int16_t s_tx_samples[TX_CHUNK_SAMPLES] EXT_RAM_BSS_ATTR;
static volatile bool s_tx_active;
static volatile size_t s_tx_queued;
static volatile uint32_t s_tx_finished_epoch = UINT32_MAX;

void modem_tx_submit(const tx_cmd_t *settings) { (void)xQueueOverwrite(s_tx_queue, settings); }
uint32_t modem_tx_finished_epoch(void) { return s_tx_finished_epoch; }
bool modem_tx_active(void) { return s_tx_active; }
size_t modem_tx_queued(void) { return s_tx_queued; }

static void tx_task(void *arg)
{
    (void)arg;
    psk_tx_t *tx = &s_tx_modem;
    psk_tx_init(tx, BOARD_CODEC_SAMPLE_RATE_HZ);
    tx_cmd_t config = {.epoch = UINT32_MAX};
    modem_image_tx_stream_t image_stream = {0};
    voice_tx_stream_t voice_stream = {0};
    rsid_tx_t identifier = {0};
    bool identified = false;
    ESP_LOGI(TAG, "tx task started");
    for (;;) {
        tx_cmd_t next;
        if (xQueueReceive(s_tx_queue, &next, 0) == pdTRUE) {
            (void)audio_output_set_codec_gain((uint8_t)next.dac_volume, (uint8_t)next.hp_volume);
            if (next.epoch != config.epoch) {
                psk_tx_stop(tx); audio_output_clear(); waterfall_stream_init(&s_tx_waterfall);
                modem_image_tx_stream_reset(&image_stream);
                voice_stream = (voice_tx_stream_t){.epoch = next.epoch};
                memset(&identifier, 0, sizeof(identifier)); identified = false;
            }
            config = next;
        }
        if ((config.enabled || (config.draining && s_tx_finished_epoch != config.epoch)) && !psk_tx_active(tx)) {
            if (!identified) {
                identified = true;
                if (config.content == CONTENT_TEXT && config.rsid)
                    (void)rsid_tx_start(&identifier, config.mode, config.tone_hz, BOARD_CODEC_SAMPLE_RATE_HZ);
            }
            if (identifier.active) {
                const size_t n = rsid_tx_generate(&identifier, s_tx_samples, TX_CHUNK_SAMPLES);
                if (n) (void)audio_output_write(s_tx_samples, n);
                continue;
            }
            int rc = 0;
            if (config.content == CONTENT_AUDIO) {
                /* One continuous binary/FEC stream for the entire PTT interval. */
                rc = psk_tx_start_binary_stream(tx, config.mode, config.tone_hz,
                                               content_voice_tx_fetch, &voice_stream);
            } else if (config.content == CONTENT_IMAGE) {
                rc = psk_tx_start_stream(tx, config.mode, config.tone_hz, modem_image_tx_stream_fetch, &image_stream);
            } else rc = psk_tx_start_text_loop(tx, config.mode, config.tone_hz, config.text);
            if (rc != 0) { ESP_LOGE(TAG, "TX start failed: %s", content_name(config.content)); config.enabled = false; }
        }
        if (psk_tx_active(tx)) {
            const size_t n = psk_tx_generate(tx, s_tx_samples, TX_CHUNK_SAMPLES);
            if (n) {
                (void)audio_output_write(s_tx_samples, n);
                waterfall_stream_append(&s_tx_waterfall, WATERFALL_SOURCE_TX,
                                        s_tx_samples, n, BOARD_CODEC_SAMPLE_RATE_HZ);
            }
        } else {
            bool voice = content_play_audio();
            bool monitor = sdr_service_play_audio(voice ||
                (config.content == CONTENT_AUDIO && sdr_service_decode_enabled()));
            if (!voice && !monitor) vTaskDelay(pdMS_TO_TICKS(2));
        }
        if (config.draining && !psk_tx_active(tx)) s_tx_finished_epoch = config.epoch;
        s_tx_active = psk_tx_active(tx); s_tx_queued = audio_output_queued();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

esp_err_t modem_tx_init(void)
{
    s_tx_queue = xQueueCreateWithCaps(1, sizeof(tx_cmd_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return s_tx_queue ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t modem_tx_start(void)
{
    return xTaskCreatePinnedToCore(tx_task, "psk_tx", 8192, NULL, 7, NULL, 0) == pdPASS ?
        ESP_OK : ESP_ERR_NO_MEM;
}
