#pragma once

#include "display.h"
#include "esp_err.h"
#include "control.h"

esp_err_t ui_init(void);
control_cmd_t ui_poll(const display_state_t *display_state);
