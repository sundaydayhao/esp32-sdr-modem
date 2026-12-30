#pragma once
#include "esp_err.h"

/* Loads the device credentials and starts the WPA2 access point on the C6.
 * Call from a task whose stack is in DMA-capable internal RAM. */
esp_err_t wifi_ap_start(void);
