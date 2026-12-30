#pragma once
/* Snapshot of the modem, published by the session and read by every front end. */
#include <stdbool.h>
#include <stdint.h>
#include "content_service.h"
#include "psk_modes.h"

typedef struct {
    psk_mode_t mode;
    int tone_hz;
    unsigned lock_state;
    unsigned input_level;
    unsigned samples_per_second;
    unsigned dsp_load_permille;
    unsigned dsp_max_us;
    unsigned block_budget_us;
    uint32_t deadline_misses;
    uint32_t read_errors;
    uint32_t rsid_detections;
    unsigned rsid_id;
    int rsid_tone_hz;
    bool rsid_enabled;
    content_type_t content_type;
    uint32_t content_epoch, codec_rate;
    psk_mode_t tx_mode;
    int tx_tone_hz, display_role, tx_enabled;
    char tx_text[256];
} modem_status_t;

void modem_status_set(const modem_status_t *status);
void modem_status_get(modem_status_t *status);
