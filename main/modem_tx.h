#pragma once
/* The transmit task, sole owner of the audio output. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "content_service.h"
#include "esp_err.h"
#include "psk_modes.h"

typedef struct {
    psk_mode_t mode;
    int tone_hz, dac_volume, hp_volume;
    content_type_t content;
    bool enabled, draining, rsid;
    uint32_t epoch, codec_rate;
    char text[256];
} tx_cmd_t;

esp_err_t modem_tx_init(void);
esp_err_t modem_tx_start(void);
/* Latest settings win; the task picks them up between audio chunks. */
void modem_tx_submit(const tx_cmd_t *settings);
/* Epoch of the last draining session that has finished sending. */
uint32_t modem_tx_finished_epoch(void);
bool modem_tx_active(void);
size_t modem_tx_queued(void);
