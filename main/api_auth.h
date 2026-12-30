#pragma once
#include "esp_http_server.h"

/* Registers a route that requires "Authorization: Bearer <access code>". */
esp_err_t api_auth_register(httpd_handle_t server, const httpd_uri_t *route);
