#pragma once
#include "esp_err.h"

/* Bluetooth LE service through which the Android app hands the device a Wi-Fi
 * network (a phone hotspot or a router) and reads back its address and access
 * code. Both characteristics need an authenticated pairing: the phone user
 * types the passkey shown on the device screen. */

/* Start advertising. Call once, after esp_wifi_init() and device_auth_init(). */
esp_err_t ble_provision_start(const char *name);
/* The six-digit passkey to show while a phone is pairing, else -1. */
int ble_provision_passkey(void);
