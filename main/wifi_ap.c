#include "wifi_ap.h"
#include <string.h>
#include "device_auth.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

esp_err_t wifi_ap_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return err; /* Preserve NVS on version/space errors. */
    device_auth_info_t auth;
    /* Without per-device credentials there is no access point at all. */
    if ((err = device_auth_init(CONFIG_PSK_AP_SSID)) != ESP_OK || !device_auth_get(&auth))
        return err != ESP_OK ? err : ESP_FAIL;
    const size_t ssid_len = strlen(auth.ssid), pass_len = strlen(auth.password);
    if ((err = esp_netif_init()) != ESP_OK) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    if (!esp_netif_create_default_wifi_ap()) return ESP_ERR_NO_MEM;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if ((err = esp_wifi_init(&init)) != ESP_OK) return err;
    if ((err = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK) return err;
    wifi_config_t config = {0};
    memcpy(config.ap.ssid, auth.ssid, ssid_len);
    memcpy(config.ap.password, auth.password, pass_len);
    config.ap.ssid_len = ssid_len;
    config.ap.channel = CONFIG_PSK_AP_CHANNEL;
    config.ap.max_connection = 4;
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    if ((err = esp_wifi_set_mode(WIFI_MODE_AP)) != ESP_OK) return err;
    if ((err = esp_wifi_set_config(WIFI_IF_AP, &config)) != ESP_OK) return err;
    return esp_wifi_start();
}
