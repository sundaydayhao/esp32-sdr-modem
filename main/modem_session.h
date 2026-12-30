#pragma once
/* The modem session: owns the settings, applies control commands and runs RX. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "control.h"
#include "esp_err.h"

typedef struct {
    char text[96];
    size_t len;
} decoded_msg_t;

esp_err_t modem_session_init(void);
esp_err_t modem_session_start(void);
/* Never blocks; false when the control queue is full. */
bool modem_session_post(const control_cmd_t *cmd);
/* Decoded text for the local display. */
bool modem_session_read_decoded(decoded_msg_t *msg);
void modem_session_flush_decoded(void);
int32_t modem_session_input_level(void);
