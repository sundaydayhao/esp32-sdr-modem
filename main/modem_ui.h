#pragma once
/* The local front end: LCD, touch and serial console. */
#include "esp_err.h"

esp_err_t modem_ui_init(void);
esp_err_t modem_ui_start(void);
