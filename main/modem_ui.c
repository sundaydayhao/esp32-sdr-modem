#include "modem_ui.h"
#include <string.h>
#include "board_config.h"
#include "display.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "modem_session.h"
#include "modem_status.h"
#include "modem_tx.h"
#include "transport.h"
#include "ui.h"
#include "waterfall_feed.h"

static const char *TAG = "modem-ui";

static void clear_display_spectrum(spectrum_t *spectrum)
{
    if (!spectrum) {
        return;
    }
    memset(spectrum, 0, sizeof(*spectrum));
    spectrum->peak_dbfs = -120.0f;
    spectrum_reset();
}

static void ui_task(void *arg)
{
    (void)arg;
    static display_state_t state EXT_RAM_BSS_ATTR;
    static spectrum_t spectrum EXT_RAM_BSS_ATTR;
    static spectrum_msg_t spectrum_msg EXT_RAM_BSS_ATTR;
    uint32_t last_sequence = 0, last_source = UINT32_MAX, epoch = UINT32_MAX;
    int64_t last_render = 0;
    for (;;) {
        modem_status_t actual;
        modem_status_get(&actual);
        if (epoch != actual.content_epoch) {
            epoch = actual.content_epoch;
            state.text_len = 0; state.text[0] = 0;
            modem_session_flush_decoded(); clear_display_spectrum(&spectrum);
            last_sequence = 0; last_source = UINT32_MAX;
        }
        state.selected_psk_mode = actual.mode;
        state.selected_tx_psk_mode = actual.tx_mode;
        state.rx_tone_hz = actual.tone_hz; state.tx_tone_hz = actual.tx_tone_hz;
        state.display_role = actual.display_role;
        state.content_type = actual.content_type; state.content_epoch = actual.content_epoch;
        state.codec_rate = actual.codec_rate; memcpy(state.tx_text, actual.tx_text, sizeof(state.tx_text));
        state.transport_mode = transport_get_mode();
        decoded_msg_t msg;
        while (modem_session_read_decoded(&msg)) display_append_text(&state, msg.text);
        const control_cmd_t event = ui_poll(&state);
        if (event.type != CONTROL_NONE && !modem_session_post(&event))
            ESP_LOGW(TAG, "Control queue full; retry selection");
        const int64_t now = esp_timer_get_time();
        if (now - last_render >= 100000) {
            last_render = now; state.tx_active = modem_tx_active(); state.tx_queued = modem_tx_queued();
            const int32_t level = modem_session_input_level();
            state.input_abs_avg = level > 65535 ? 65535U : (uint16_t)level;
            state.selected_lane = BOARD_AUDIO_INPUT_CHANNEL; state.update_waterfall = 0;
            if (waterfall_feed_receive(&spectrum_msg) &&
                (spectrum_msg.source_key == WATERFALL_SOURCE_TX) == (state.display_role != 0)) {
                if (last_source != spectrum_msg.source_key) { clear_display_spectrum(&spectrum); last_sequence = 0; }
                last_source = spectrum_msg.source_key;
                if (spectrum_msg.sequence != last_sequence) {
                    spectrum_analyze(spectrum_msg.samples, spectrum_msg.count, spectrum_msg.sample_rate_hz, &spectrum);
                    last_sequence = spectrum_msg.sequence; waterfall_feed_set_peak_hz(spectrum.peak_hz);
                    state.update_waterfall = 1;
                }
            }
            display_render(&state, &spectrum);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

esp_err_t modem_ui_init(void)
{
    ESP_RETURN_ON_ERROR(display_init(), TAG, "display");
    return ui_init();
}

esp_err_t modem_ui_start(void)
{
    /* Never writes flash: keep its stack out of the scarce internal RAM.
     * It renders with the LVGL lock held, so it shares core 0 with the LVGL
     * task: on the DSP core it was preempted mid-render and touch waited. */
    return xTaskCreatePinnedToCoreWithCaps(ui_task, "psk_ui", 8192, NULL, 2, NULL, 0,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS ?
        ESP_OK : ESP_ERR_NO_MEM;
}
