#pragma once
/* Commands to the modem session. The LCD, the serial console and the HTTP API
 * all produce them; only modem_session.c consumes them. */
#include <stdint.h>
#include "psk_modes.h"
#include "rx_modem.h"
#include "transport.h"

typedef enum {
    CONTROL_NONE,
    CONTROL_MODE_CHANGED,
    CONTROL_PSK_MODE_CHANGED,
    CONTROL_TRANSPORT_CHANGED,
    CONTROL_TONE_CHANGED,
    CONTROL_TX_MODE_CHANGED,
    CONTROL_DISPLAY_ROLE_CHANGED,
    CONTROL_TX_TEXT,
    CONTROL_OUTPUT_GAIN,
    CONTROL_INPUT_GAIN,
    CONTROL_RX_DIAG,
    CONTROL_RX_FEC_BRANCH,
    CONTROL_RX_CONFIG,
    CONTROL_TX_STOP,
    CONTROL_CONTENT_CHANGED,
    CONTROL_VOICE_RATE,
    CONTROL_RSID,
    CONTROL_TX_TONE
} control_type_t;

typedef struct {
    control_type_t type;
    modem_mode_t mode;
    psk_mode_t psk_mode;
    psk_mode_t tx_psk_mode;
    transport_mode_t transport_mode;
    int tone_hz;
    int tx_tone_hz;
    int display_role;
    int output_dac_volume;
    int output_hp_volume;
    float input_gain_db;
    int fec_branch_override;
    int content_type;
    uint32_t codec_rate;
    char tx_text[256];
} control_cmd_t;
