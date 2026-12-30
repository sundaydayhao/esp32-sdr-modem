#include "modem_session.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "audio_input.h"
#include "board_config.h"
#include "content_service.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "modem_diag.h"
#include "modem_status.h"
#include "modem_tx.h"
#include "psk_rx.h"
#include "rsid.h"
#include "rx_modem.h"
#include "sdr_service.h"
#include "transport.h"
#include "waterfall_feed.h"

static const char *TAG = "psk-modem";

static QueueHandle_t s_decoded_queue;
static QueueHandle_t s_control_queue;
/* The decoder includes large, inactive MFSK/RTTY workspaces; cache its active
 * PSK state in PSRAM and reserve internal SRAM for Viterbi metrics. */
static modem_t s_audio_modem EXT_RAM_BSS_ATTR;
static int16_t s_audio_samples[256];
static char s_audio_decoded[sizeof(((decoded_msg_t *)0)->text)];
static int s_display_role;
static volatile int32_t s_input_abs_avg;
static waterfall_stream_t s_rx_waterfall;
static rsid_rx_t s_rsid_rx EXT_RAM_BSS_ATTR;
#define RX_INPUT_OPEN_ABS_AVG 500U
#define TX_TEXT_DEFAULT \
    "CQ CQ CQ DE HPM6750 PSK MODEM. THIS IS A CONTINUOUS BOARD TO BOARD AUDIO LINK TEST AT 2000 HZ. COPY THE QUICK BROWN FOX 0123456789.\n"

#define DEFAULT_VOICE_RATE VOICE_RATE
/* audio_task owns controls; tx_task owns the audio DAC. */
static tx_cmd_t s_settings = {.mode = PSK_MODE_BPSK31, .tone_hz = 2000,
    .dac_volume = 70, .hp_volume = BOARD_AUDIO_OUTPUT_VOLUME, .content = CONTENT_TEXT,
    .rsid = true,
    .codec_rate = DEFAULT_VOICE_RATE, .text = TX_TEXT_DEFAULT};

static control_cmd_t s_after_drain;
static int64_t s_drain_deadline;
static int32_t calc_block_abs_avg(const int16_t *samples, size_t count)
{
    if (count == 0) {
        return 0;
    }
    int64_t abs_sum = 0;
    for (size_t i = 0; i < count; ++i) {
        const int32_t sample = samples[i];
        abs_sum += sample < 0 ? -sample : sample;
    }
    return (int32_t)(abs_sum / (int64_t)count);
}

static void publish_decoded_text(const char *decoded, size_t decoded_len)
{
    if (decoded_len == 0) {
        return;
    }

    transport_send((const uint8_t *)decoded, decoded_len);

    decoded_msg_t msg = {0};
    msg.len = decoded_len;
    const size_t shown = decoded_len < sizeof(msg.text) - 1 ? decoded_len : sizeof(msg.text) - 1;
    for (size_t i = 0; i < shown; ++i) {
        const unsigned char ch = (unsigned char)decoded[i];
        msg.text[i] = (ch >= 0x20 && ch < 0x7f) || ch == '\r' || ch == '\n' ? (char)ch : '.';
    }
    msg.text[shown] = '\0';
    (void)xQueueSend(s_decoded_queue, &msg, 0);
}

static void publish_settings(modem_t *modem, modem_status_t *status)
{
    status->mode = modem_get_psk_mode(modem); status->tone_hz = modem->config.rx_tone_hz;
    status->content_type = s_settings.content; status->content_epoch = s_settings.epoch;
    status->codec_rate = s_settings.codec_rate; status->tx_mode = s_settings.mode;
    status->tx_tone_hz = s_settings.tone_hz; status->display_role = s_display_role;
    status->tx_enabled = s_settings.enabled;
    status->rsid_enabled = s_settings.rsid;
    memcpy(status->tx_text, s_settings.text, sizeof(status->tx_text));
    modem_status_set(status);
}
static void begin_session(modem_t *modem)
{
    sdr_service_set_tx_busy(s_display_role || s_settings.draining || s_settings.enabled);
    waterfall_feed_set_tx_role(s_display_role != 0);
    ++s_settings.epoch;
    rsid_rx_reset(&s_rsid_rx, modem->config.rx_tone_hz);
    psk_rx_reset(&modem->decoder.psk_rx);
    psk_rx_set_binary_sync(&modem->decoder.psk_rx,
                          s_settings.content == CONTENT_AUDIO ? VOICE_SYNC_WORD : 0);
    content_begin(s_settings.content, s_display_role != 0, s_settings.enabled,
                  s_settings.codec_rate, s_settings.epoch);
    modem_tx_submit(&s_settings);
    ESP_LOGI(TAG, "session %lu: %s/%s RX=%s TX=%s rate=%lu",
             (unsigned long)s_settings.epoch, content_name(s_settings.content), s_display_role ? "TX" : "RX",
             psk_mode_name(modem_get_psk_mode(modem)), psk_mode_name(s_settings.mode),
             (unsigned long)s_settings.codec_rate);
}
static void select_content(modem_t *modem, content_type_t type)
{
    const content_type_t old = s_settings.content;
    s_settings.content = type;
    if (type == CONTENT_AUDIO) {
        modem_set_psk_mode(modem, PSK_MODE_8PSK1200F); s_settings.mode = PSK_MODE_8PSK1200F;
        modem_set_rx_tone(modem, 2000); s_settings.tone_hz = 2000;
        if (s_display_role) s_settings.enabled = true;
    } else if (type == CONTENT_IMAGE) {
        if (!modem_image_mode_allowed(modem_get_psk_mode(modem)))
            modem_set_psk_mode(modem, PSK_MODE_8PSK1200F);
        if (!modem_image_mode_allowed(s_settings.mode)) s_settings.mode = PSK_MODE_8PSK1200F;
    } else if (old == CONTENT_AUDIO) {
        modem_set_psk_mode(modem, PSK_MODE_BPSK31); s_settings.mode = PSK_MODE_BPSK31;
    }
}
static bool mode_allowed(content_type_t content, psk_mode_t mode)
{
    return (unsigned)mode < PSK_MODE_COUNT &&
        (content != CONTENT_IMAGE || modem_image_mode_allowed(mode)) &&
        (content != CONTENT_AUDIO || mode == PSK_MODE_8PSK1200F || mode == PSK_MODE_8PSK1000F);
}
static void apply_control_event(modem_t *modem, const control_cmd_t *event)
{
    /* Reject invalid requests before changing a live voice session. */
    if (event->type == CONTROL_TX_TEXT &&
        (s_settings.content != CONTENT_TEXT || !mode_allowed(CONTENT_TEXT,event->tx_psk_mode))) return;
    if (event->type == CONTROL_PSK_MODE_CHANGED && !mode_allowed(s_settings.content, event->psk_mode)) return;
    if (event->type == CONTROL_TX_MODE_CHANGED && !mode_allowed(s_settings.content, event->tx_psk_mode)) return;
    if (event->type == CONTROL_CONTENT_CHANGED && (unsigned)event->content_type >= CONTENT_COUNT) return;
    if (event->type == CONTROL_RX_CONFIG) {
        const content_type_t type = event->content_type < 0 ? s_settings.content : (content_type_t)event->content_type;
        if ((unsigned)type >= CONTENT_COUNT || !mode_allowed(type, event->psk_mode) ||
            (type == CONTENT_AUDIO && event->tone_hz != 2000)) return;
    }
    if (event->type == CONTROL_DISPLAY_ROLE_CHANGED &&
        s_display_role == (event->display_role != 0) &&
        s_settings.enabled == (event->display_role != 0)) return;
    if (event->type == CONTROL_TX_TEXT ||
        (event->type == CONTROL_DISPLAY_ROLE_CHANGED && event->display_role)) {
        char error[96];
        if (!sdr_service_claim_tx(error, sizeof(error))) {
            ESP_LOGW(TAG, "TX blocked: %s", error);
            return;
        }
    }
    const bool reconfigure = event->type == CONTROL_TX_STOP ||
        event->type == CONTROL_DISPLAY_ROLE_CHANGED || event->type == CONTROL_CONTENT_CHANGED ||
        event->type == CONTROL_RX_CONFIG || event->type == CONTROL_PSK_MODE_CHANGED ||
        event->type == CONTROL_TX_MODE_CHANGED;
    if (reconfigure && s_settings.draining) { s_after_drain = *event; return; }
    if (reconfigure && s_settings.content == CONTENT_AUDIO && s_display_role && s_settings.enabled) {
        content_end_capture(); s_after_drain = *event;
        s_settings.draining = true; s_settings.enabled = false;
        s_drain_deadline = esp_timer_get_time() + 5000000;
        modem_tx_submit(&s_settings);
        return;
    }
    switch (event->type) {
    case CONTROL_RSID:
        s_settings.rsid = event->display_role != 0;
        rsid_rx_reset(&s_rsid_rx, modem->config.rx_tone_hz);
        modem_tx_submit(&s_settings); return;
    case CONTROL_RX_CONFIG: {
        const content_type_t type = event->content_type < 0 ? s_settings.content : (content_type_t)event->content_type;
        if ((unsigned)type >= CONTENT_COUNT || !mode_allowed(type, event->psk_mode)) return;
        if (type == CONTENT_AUDIO && event->tone_hz != 2000) return;
        if (type != s_settings.content) select_content(modem, type);
        modem_set_psk_mode(modem, event->psk_mode); modem_set_rx_tone(modem, event->tone_hz);
        s_display_role = 0; s_settings.enabled = false;
        break;
    }
    case CONTROL_CONTENT_CHANGED:
        if ((unsigned)event->content_type >= CONTENT_COUNT) return;
        select_content(modem, (content_type_t)event->content_type); break;
    case CONTROL_VOICE_RATE:
        if (event->codec_rate != VOICE_RATE) return;
        s_settings.codec_rate = event->codec_rate; break;
    case CONTROL_MODE_CHANGED:
        if (s_settings.content != CONTENT_TEXT) return;
        modem_set_mode(modem, event->mode); break;
    case CONTROL_PSK_MODE_CHANGED:
        if (!mode_allowed(s_settings.content, event->psk_mode)) return;
        modem_set_psk_mode(modem, event->psk_mode); break;
    case CONTROL_TX_MODE_CHANGED:
        if (!mode_allowed(s_settings.content, event->tx_psk_mode)) return;
        s_settings.mode = event->tx_psk_mode; break;
    case CONTROL_TRANSPORT_CHANGED:
        (void)transport_set_mode(event->transport_mode); return;
    case CONTROL_TONE_CHANGED:
        if (s_settings.content == CONTENT_AUDIO) return;
        modem_set_rx_tone(modem, event->tone_hz); break;
    case CONTROL_TX_TONE:
        if (s_settings.content == CONTENT_AUDIO) return;
        s_settings.tone_hz = event->tone_hz; break;
    case CONTROL_DISPLAY_ROLE_CHANGED:
        s_display_role = event->display_role != 0; s_settings.enabled = s_display_role != 0; break;
    case CONTROL_TX_STOP:
        s_settings.enabled = false; break;
    case CONTROL_TX_TEXT:
        if (s_settings.content != CONTENT_TEXT) return;
        s_settings.mode = event->tx_psk_mode; s_settings.tone_hz = event->tx_tone_hz;
        snprintf(s_settings.text, sizeof(s_settings.text), "%s", event->tx_text);
        s_display_role = 1; s_settings.enabled = true; break;
    case CONTROL_OUTPUT_GAIN:
        s_settings.dac_volume = event->output_dac_volume; s_settings.hp_volume = event->output_hp_volume;
        modem_tx_submit(&s_settings); return;
    case CONTROL_INPUT_GAIN:
        (void)audio_input_set_gain_db(event->input_gain_db); return;
    case CONTROL_RX_DIAG:
        modem_diag_log(modem, s_input_abs_avg); return;
    case CONTROL_RX_FEC_BRANCH:
        psk_rx_set_fec_branch_override(&modem->decoder.psk_rx, event->fec_branch_override); return;
    default: return;
    }
    begin_session(modem);
}

static void audio_task(void *arg)
{
    (void)arg;
    const modem_config_t config = {
        .mode = MODEM_MODE_BPSK31, .psk_mode = PSK_MODE_BPSK31,
        .sample_rate_hz = BOARD_MODEM_SAMPLE_RATE_HZ, .rx_tone_hz = 2000, .squelch = 35,
    };
    modem_t *modem = &s_audio_modem;
    modem_init(modem, &config);
    modem_status_t status = {0};
    begin_session(modem);
    publish_settings(modem, &status);
    uint64_t dsp_sum = 0, dsp_samples = 0;
    uint32_t samples = 0, dsp_max = 0;
    uint8_t input_open = 0, closed_blocks = 0;
    uint32_t source_generation = sdr_service_generation();
    int64_t window_start = esp_timer_get_time(), last_yield = window_start;
    ESP_LOGI(TAG, "audio decode task started: %u samples/block", (unsigned)(sizeof(s_audio_samples)/sizeof(s_audio_samples[0])));
    for (;;) {
        control_cmd_t event;
        /* Bound control work so clients cannot starve I2S by flooding commands. */
        for (unsigned i = 0; i < 4 && xQueueReceive(s_control_queue, &event, 0) == pdTRUE; ++i) {
            apply_control_event(modem, &event);
            publish_settings(modem, &status);
        }
        if (s_settings.draining && (modem_tx_finished_epoch() == s_settings.epoch || esp_timer_get_time() >= s_drain_deadline)) {
            if (modem_tx_finished_epoch() != s_settings.epoch) ESP_LOGW(TAG, "Voice drain timeout; stopping after 5 seconds");
            s_settings.draining = false;
            apply_control_event(modem, &s_after_drain);
            publish_settings(modem, &status);
        }
        uint32_t new_generation = sdr_service_generation();
        if (new_generation != source_generation) {
            source_generation = new_generation; input_open = closed_blocks = 0;
            begin_session(modem); publish_settings(modem, &status);
        }
        bool sdr_input = sdr_service_enabled();
        size_t count = sdr_input ? sdr_service_read_audio(s_audio_samples,
            sizeof(s_audio_samples)/sizeof(s_audio_samples[0]), 20) :
            audio_input_read(s_audio_samples, sizeof(s_audio_samples)/sizeof(s_audio_samples[0]), 50);
        /* The source may change while a blocking read is in flight. Reset
         * the modem on the next iteration before accepting the new source. */
        if (source_generation != sdr_service_generation()) continue;
        if (count) {
            const int64_t block_start = esp_timer_get_time();
            if (!sdr_input) content_capture(s_audio_samples, count);
            rsid_match_t id;
            if (s_settings.rsid && !s_display_role && s_settings.content == CONTENT_TEXT &&
                rsid_rx_feed(&s_rsid_rx, s_audio_samples, count, &id)) {
                modem_set_psk_mode(modem, id.mode);
                modem_set_rx_tone(modem, (int)(id.tone_hz + 0.5f));
                status.rsid_id = id.id; status.rsid_tone_hz = (int)(id.tone_hz + 0.5f);
                rsid_rx_reset(&s_rsid_rx, status.rsid_tone_hz); s_rsid_rx.cooldown = 100;
                ++status.rsid_detections;
                ESP_LOGI(TAG, "RsID %u: %s @ %d Hz", id.id, psk_mode_name(id.mode), status.rsid_tone_hz);
                publish_settings(modem, &status);
            }
            samples += count;
            waterfall_stream_append(&s_rx_waterfall, WATERFALL_SOURCE_RX,
                                    s_audio_samples, count, BOARD_MODEM_SAMPLE_RATE_HZ);
            s_input_abs_avg = calc_block_abs_avg(s_audio_samples, count);
            if (s_input_abs_avg >= RX_INPUT_OPEN_ABS_AVG) {
                if (!input_open) {
                    modem_set_psk_mode(modem, modem_get_psk_mode(modem));
                    psk_rx_set_binary_sync(&modem->decoder.psk_rx,
                        s_settings.content == CONTENT_AUDIO ? VOICE_SYNC_WORD : 0);
                    input_open = 1;
                }
                closed_blocks = 0;
            } else if (closed_blocks < 10) { /* about 53 ms at 256 / 48 kHz */
                ++closed_blocks;
            } else {
                input_open = 0;
            }
            status.block_budget_us = (uint32_t)((uint64_t)count * 1000000 / BOARD_MODEM_SAMPLE_RATE_HZ);
            if (input_open && !s_display_role) {
                const size_t len = modem_process(modem, s_audio_samples, count,
                                                 s_audio_decoded, sizeof(s_audio_decoded));
                if (s_settings.content == CONTENT_TEXT) publish_decoded_text(s_audio_decoded, len);
                else if (content_receive((const uint8_t *)s_audio_decoded, len))
                    psk_rx_reacquire_binary(&modem->decoder.psk_rx);
            }
            const uint32_t elapsed = (uint32_t)(esp_timer_get_time() - block_start);
            dsp_sum += elapsed; dsp_samples += count;
            if (elapsed > dsp_max) dsp_max = elapsed;
            if (elapsed > status.block_budget_us) ++status.deadline_misses;
        } else {
            if (!sdr_input) ++status.read_errors;
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        const int64_t now = esp_timer_get_time();
        const uint64_t window = (uint64_t)(now - window_start);
        if (window >= 1000000) {
            psk_rx_debug_t debug;
            psk_rx_debug_snapshot(&modem->decoder.psk_rx, &debug);
            status.mode = modem_get_psk_mode(modem);
            status.tone_hz = modem->config.rx_tone_hz;
            status.lock_state = input_open ? debug.lock_state : 0;
            status.input_level = (unsigned)s_input_abs_avg;
            status.samples_per_second = (unsigned)((uint64_t)samples * 1000000 / window);
            status.dsp_load_permille = dsp_samples ? (unsigned)(dsp_sum * BOARD_MODEM_SAMPLE_RATE_HZ / (dsp_samples * 1000)) : 0;
            status.dsp_max_us = dsp_max;
            publish_settings(modem, &status);
#if BOARD_MODEM_DEBUG_LOGS
            ESP_LOGI(TAG, "RX %s load=%u.%u%% max=%uus budget=%uus late=%" PRIu32 " samples/s=%u",
                     psk_mode_name(status.mode), status.dsp_load_permille/10,
                     status.dsp_load_permille%10, dsp_max, status.block_budget_us,
                     status.deadline_misses, status.samples_per_second);
#endif
            samples = 0; dsp_sum = 0; dsp_samples = 0; dsp_max = 0;
            window_start = now;
        }
        /* I2S normally blocks. Still let core 0 idle run under sustained overload. */
        if (now - last_yield >= 20000) {
            vTaskDelay(pdMS_TO_TICKS(1));
            last_yield = esp_timer_get_time();
        }
    }
}

esp_err_t modem_session_init(void)
{
    /* Task-to-task copies belong in PSRAM; hardware DMA stays internal. */
    const UBaseType_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    s_decoded_queue = xQueueCreateWithCaps(8, sizeof(decoded_msg_t), caps);
    s_control_queue = xQueueCreateWithCaps(12, sizeof(control_cmd_t), caps);
    return s_decoded_queue && s_control_queue ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t modem_session_start(void)
{
    return xTaskCreatePinnedToCore(audio_task, "psk_audio", 16384, NULL, 8, NULL, 0) == pdPASS ?
        ESP_OK : ESP_ERR_NO_MEM;
}

bool modem_session_post(const control_cmd_t *cmd)
{
    return s_control_queue && xQueueSend(s_control_queue, cmd, 0) == pdTRUE;
}
bool modem_session_read_decoded(decoded_msg_t *msg)
{
    return xQueueReceive(s_decoded_queue, msg, 0) == pdTRUE;
}
void modem_session_flush_decoded(void) { xQueueReset(s_decoded_queue); }
int32_t modem_session_input_level(void) { return s_input_abs_avg; }
