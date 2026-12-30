/* Continuous voice packets over both FEC audio modems.
 * With SDR_FRONTEND the audio also passes through the production USB demodulator. */
#include <stdio.h>
#include "voice_fixture.h"
#include "psk_tx.h"
#include "psk_rx.h"
#include "audio_decim.h"
#ifdef SDR_FRONTEND
#include "sdr_frontend_shim.h"
#endif

static size_t fetch_pos;
static unsigned sample_clock;
static int fetch(void *user)
{
    (void)user;
    if (fetch_pos == 90 * 15) return -2;
    if (sample_clock < (fetch_pos / 15) * 3840) return -1;
    const int out = packets[fetch_pos / 15].data[fetch_pos % 15]; ++fetch_pos; return out;
}
static void audio_link(psk_mode_t mode)
{
    static psk_tx_t tx; static psk_rx_t rx; voice_wire_rx_t wire = {0}; audio_decim_state_t filter;
    audio_decim_init(&filter); psk_tx_init(&tx, 48000);
    psk_rx_config_t cfg = {.mode = mode, .sample_rate_hz = 48000, .rx_tone_hz = 2000,
        .squelch = 20, .afc_enabled = 1, .squelch_enabled = 0};
    psk_rx_init(&rx, &cfg); psk_rx_set_binary_sync(&rx, VOICE_SYNC_WORD);
    fetch_pos = 0; sample_clock = 0; n_received = 0;
    assert(psk_tx_start_binary_stream(&tx, mode, 2000, fetch, NULL) == 0);
    for (; sample_clock < 48000 * 15; sample_clock += 256) {
        int16_t pcm[256] = {0}, filtered[256]; char bytes[256];
        psk_tx_generate(&tx, pcm, 256);
        size_t n = audio_decim_process(&filter, pcm, 256, filtered, 1);
        n = psk_rx_process(&rx, filtered, n, bytes, sizeof(bytes));
        voice_wire_feed(&wire, (uint8_t *)bytes, n, receive, NULL);
    }
    printf("%s voice: received=%u/90 CRC=%u, tail=%u active=%d\n", psk_mode_name(mode), n_received,
        wire.crc_errors, n_received ? received[n_received-1].flags : 0, psk_tx_active(&tx));
    assert(!psk_tx_active(&tx) && n_received == 90 && !memcmp(received, records, sizeof(records)));
}
int main(void)
{
    build_records();
    audio_link(PSK_MODE_8PSK1200F);
    audio_link(PSK_MODE_8PSK1000F);
    puts("PASS continuous 80 ms Codec2 packets, complete final frame");
    return 0;
}
