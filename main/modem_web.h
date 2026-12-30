#pragma once
/* HTTP routes of the modem: decoded data, status, modes, settings, image. */
#include "esp_http_server.h"

esp_err_t modem_web_register(httpd_handle_t server);
