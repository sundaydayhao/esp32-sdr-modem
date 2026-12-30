#include "rx_modem.h"

#include <string.h>

static int clamp_tone(int tone_hz)
{
    return tone_hz < 100 ? 100 : tone_hz > 3500 ? 3500 : tone_hz;
}

/* Every mode or tone change restarts acquisition from a clean receiver. */
static void restart(modem_t *m)
{
    const psk_rx_config_t config = {
        .mode = m->config.psk_mode,
        .sample_rate_hz = m->config.sample_rate_hz,
        .rx_tone_hz = m->config.rx_tone_hz,
        .squelch = m->config.squelch,
        .afc_enabled = 1,
        .squelch_enabled = 1,
    };
    psk_rx_init(&m->psk_rx, &config);
}

void modem_init(modem_t *m, const modem_config_t *config)
{
    memset(m, 0, sizeof(*m));
    m->config = *config;
    m->config.rx_tone_hz = clamp_tone(config->rx_tone_hz);
    restart(m);
}

void modem_set_psk_mode(modem_t *m, psk_mode_t mode)
{
    if ((unsigned)mode >= PSK_MODE_COUNT) {
        return;
    }
    m->config.psk_mode = mode;
    restart(m);
}

void modem_set_rx_tone(modem_t *m, int tone_hz)
{
    m->config.rx_tone_hz = clamp_tone(tone_hz);
    restart(m);
}

psk_mode_t modem_get_psk_mode(const modem_t *m)
{
    return m->config.psk_mode;
}

size_t modem_process(modem_t *m, const int16_t *samples, size_t count, char *out, size_t out_size)
{
    if (out_size == 0) {
        return 0;
    }
    out[0] = '\0';
    if (!samples || count == 0) {
        return 0;
    }
    char decoded[96];
    size_t len = psk_rx_process(&m->psk_rx, samples, count, decoded, sizeof(decoded));
    if (len > out_size - 1) {
        len = out_size - 1;
    }
    memcpy(out, decoded, len);
    out[len] = '\0';
    return len;
}
