#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#define DEVICE_AUTH_NAME_MAX 33
#define DEVICE_AUTH_CODE_LEN 8

typedef struct {
    char name[DEVICE_AUTH_NAME_MAX];
    char code[DEVICE_AUTH_CODE_LEN + 1];
} device_auth_info_t;

/* Loads the per-device credentials, creating them on first boot. Needs NVS and
 * a task stack in DMA-capable internal RAM. */
esp_err_t device_auth_init(const char *name_prefix);
/* False until device_auth_init() has succeeded. */
bool device_auth_get(device_auth_info_t *info);
bool device_auth_code_ok(const char *code, size_t len);
/* Discards the credentials, Bluetooth bonds and saved network, then restarts;
 * new credentials are created on the next boot. */
esp_err_t device_auth_reset(void);
