#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_server.h"

/* POST /api/ota: the body is a signed application image. */
esp_err_t ota_update_register(httpd_handle_t server);
/* After an update the new image is on trial: keep it, or roll back and reboot. */
void ota_update_confirm(bool healthy);
