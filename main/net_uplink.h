#pragma once
#include <stdbool.h>
#include "esp_err.h"

/* The device's only network: a Wi-Fi station on the C6 that joins a phone
 * hotspot or a router. The control API, audio and map tiles all use it. The
 * network is entered over Bluetooth, on the screen or on the USB console. */
typedef struct
{
    char ssid[33]; /* empty when no network is saved */
    char ip[16];
    bool connected;
} net_uplink_status_t;

/* Load the device credentials, start Wi-Fi and Bluetooth provisioning, and
 * join the saved network. Call from a task whose stack is in DMA-capable
 * internal RAM. */
esp_err_t net_uplink_start(void);
/* Save and join a network; an empty SSID forgets it. Safe from any task: the
 * flash write happens on the uplink's own internal-RAM stack. */
esp_err_t net_uplink_set(const char *ssid, const char *password);
void net_uplink_get_status(net_uplink_status_t *out);
