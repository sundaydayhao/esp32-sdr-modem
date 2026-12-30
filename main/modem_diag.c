#include "modem_diag.h"
#include <inttypes.h>
#include "content_service.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "modem_status.h"
#include "sdr_service.h"
#include "transport.h"
#include "waterfall_feed.h"

static const char *TAG = "modem-diag";

void modem_diag_log(modem_t *modem, int32_t input_abs_avg)
{
    ESP_LOGI(TAG, "SDR input=%s generation=%lu", sdr_service_enabled() ? "RTL-SDR" : "line-audio",
             (unsigned long)sdr_service_generation());
    psk_rx_debug_t rx_debug;
    psk_rx_debug_snapshot(&modem->decoder.psk_rx, &rx_debug);
    ESP_LOGI(TAG,
             "diag psk=%s rx=%d Hz off=%d mHz peak=%d Hz abs=%d lock=%u sq=%d lvl=%d/%d stable=%d warm=%d sym=%u bits=%u z=%u o=%u dd=%u ch=%u unk=%u fec=%d/%d sel=%u locked=%u pairs=%u/%u total=%u vote=%u/%u out=%u soft=%u coarse=%u pk=%d/%d bins=%d frame=%u/%u/%u",
             modem_psk_mode_name(modem_get_psk_mode(modem)),
             rx_debug.tone_hz, rx_debug.carrier_offset_millihz,
             waterfall_feed_peak_hz(), (int)input_abs_avg,
             rx_debug.lock_state, rx_debug.sq_open, rx_debug.sq_level, rx_debug.sq_thresh,
             rx_debug.stable_symbols, rx_debug.warmup_symbols,
             (unsigned)rx_debug.symbols, (unsigned)rx_debug.bits,
             (unsigned)rx_debug.zeros, (unsigned)rx_debug.ones,
             (unsigned)rx_debug.delims, (unsigned)rx_debug.chars, (unsigned)rx_debug.unknown,
             rx_debug.fec_metric[0], rx_debug.fec_metric[1],
             (unsigned)rx_debug.fec_selected,
             (unsigned)rx_debug.fec_locked_branch,
             (unsigned)rx_debug.fec_pairs[0], (unsigned)rx_debug.fec_pairs[1],
             (unsigned)rx_debug.fec_pair_count,
             (unsigned)rx_debug.fec_vote_candidate, (unsigned)rx_debug.fec_vote_count,
             (unsigned)rx_debug.fec_output_enabled,
             (unsigned)rx_debug.soft_ambiguous,
             (unsigned)rx_debug.coarse_updates,
             rx_debug.timing_peak, rx_debug.timing_target, rx_debug.timing_bins,
             (unsigned)rx_debug.valid_frames, (unsigned)rx_debug.invalid_frames,
             (unsigned)rx_debug.frame_sync_events);
    content_status_t cs; content_get_status(&cs);
    ESP_LOGI(TAG, "Codec2 ready=%d rate=%lu RX=%lu packets/%lu frames CRC=%lu encode=%lu decode=%lu conceal=%lu drops=%lu max=%luus drain=%d",
        cs.codec_ready, (unsigned long)cs.voice_rate, (unsigned long)cs.voice_packets,
        (unsigned long)cs.voice_frames, (unsigned long)cs.voice_crc_errors,
        (unsigned long)cs.encoded_frames, (unsigned long)cs.decoded_frames,
        (unsigned long)cs.concealed_frames, (unsigned long)cs.queue_drops,
        (unsigned long)cs.codec_max_us, cs.draining);
    modem_status_t performance; modem_status_get(&performance);
    ESP_LOGI(TAG, "perf load=%u.%u%% max=%u/%uus late=%lu samples/s=%u readerr=%lu image_completed=%lu",
        performance.dsp_load_permille / 10, performance.dsp_load_permille % 10,
        performance.dsp_max_us, performance.block_budget_us, (unsigned long)performance.deadline_misses,
        performance.samples_per_second, (unsigned long)performance.read_errors, (unsigned long)cs.image_completed);
    ESP_LOGI(TAG, "heap internal=%u largest=%u PSRAM=%u fec_reacquires=%lu usb_dropped=%llu",
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned long)rx_debug.fec_reacquires,
        (unsigned long long)transport_usb_dropped_bytes());
}
