/* Composition root: brings the services up in dependency order. */
#include "audio_input.h"
#include "board_config.h"
#include "content_service.h"
#include "dsp_kernels.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "map_tiles.h"
#include "modem_session.h"
#include "modem_tx.h"
#include "modem_ui.h"
#include "sdr_service.h"
#include "transport.h"
#include "waterfall_feed.h"
#include "web_server.h"

static const char *TAG = "psk-modem";

void app_main(void)
{
    /* Build the shared FFT table before any task can use it. */
    if (!dsp_fft_init()) {
        ESP_LOGE(TAG, "FFT table init failed");
    }
    ESP_ERROR_CHECK(modem_ui_init());
    ESP_ERROR_CHECK(transport_init(TRANSPORT_MODE_USB_SERIAL));
    ESP_ERROR_CHECK(audio_input_init());
    ESP_ERROR_CHECK(audio_input_set_gain_db(BOARD_AUDIO_INPUT_GAIN_DB));

    /* Every queue exists before the first task runs. */
    ESP_ERROR_CHECK(modem_session_init());
    ESP_ERROR_CHECK(modem_tx_init());
    ESP_ERROR_CHECK(waterfall_feed_init());
    ESP_ERROR_CHECK(content_service_init());
    ESP_ERROR_CHECK(sdr_service_init());

    ESP_ERROR_CHECK(modem_session_start());
    ESP_ERROR_CHECK(modem_tx_start());
    ESP_ERROR_CHECK(modem_ui_start());
    ESP_ERROR_CHECK(web_server_start());
    /* Without it the map shows aircraft on a blank grid. */
    if (map_tiles_start() != ESP_OK) ESP_LOGW(TAG, "Map downloads unavailable");
    ESP_LOGI(TAG, "ESP32-P4 SDR modem started: RTL-SDR USB Host + Codec2/PSK");

    ESP_LOGI(TAG, "Startup heap: internal=%u DMA=%u largest_DMA=%u PSRAM=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    /* All services have their own tasks. Returning releases the boot stack. */
}
