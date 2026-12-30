#pragma once
#include "esp_err.h"

/* Brings up the AP, HTTP API and audio stream on core 1. A missing C6 does not
 * prevent the audio tasks from starting. */
esp_err_t web_server_start(void);
