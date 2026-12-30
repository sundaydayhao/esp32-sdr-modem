#pragma once

#include <stddef.h>
#include <stdint.h>

#include "psk_modes.h"
#include "psk_rx.h"

typedef struct {
    psk_mode_t psk_mode;
    int sample_rate_hz;
    int rx_tone_hz;
    int squelch;
} modem_config_t;

typedef struct {
    modem_config_t config;
    psk_rx_t psk_rx;
} modem_t;

void modem_init(modem_t *m, const modem_config_t *config);
void modem_set_psk_mode(modem_t *m, psk_mode_t mode);
void modem_set_rx_tone(modem_t *m, int tone_hz);
psk_mode_t modem_get_psk_mode(const modem_t *m);
/* Demodulate one block; returns the number of bytes written to out (NUL terminated). */
size_t modem_process(modem_t *m, const int16_t *samples, size_t count, char *out, size_t out_size);
