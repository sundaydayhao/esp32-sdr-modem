#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "esp_http_server.h"

#define DEVICE_AUTH_SSID_MAX 33
#define DEVICE_AUTH_PASSWORD_LEN 10
#define DEVICE_AUTH_CODE_LEN 8

typedef struct {
    char ssid[DEVICE_AUTH_SSID_MAX];
    char password[DEVICE_AUTH_PASSWORD_LEN + 1];
    char code[DEVICE_AUTH_CODE_LEN + 1];
} device_auth_info_t;

/* Loads the per-device credentials, creating them on first boot. Needs NVS and
 * a task stack in DMA-capable internal RAM. */
esp_err_t device_auth_init(const char *ssid_prefix);
/* False until device_auth_init() has succeeded. */
bool device_auth_get(device_auth_info_t *info);
bool device_auth_code_ok(const char *code, size_t len);
/* Registers a route that requires "Authorization: Bearer <access code>". */
esp_err_t device_auth_register(httpd_handle_t server, const httpd_uri_t *route);
/* Discards the credentials and restarts; new ones are created on the next boot. */
esp_err_t device_auth_reset(void);
