#include "net_uplink.h"
#include <string.h>
#include "ble_provision.h"
#include "device_auth.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "net-uplink";

typedef struct { char ssid[33], password[65]; } network_t;
typedef enum { MSG_SET, MSG_LOST } kind_t;
typedef struct { kind_t kind; network_t network; } message_t;

static QueueHandle_t queue;
static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
static net_uplink_status_t status;

static void publish(const char *ssid, const char *ip)
{
    taskENTER_CRITICAL(&guard);
    if (ssid) strlcpy(status.ssid, ssid, sizeof(status.ssid));
    strlcpy(status.ip, ip ? ip : "", sizeof(status.ip));
    status.connected = ip != NULL;
    taskEXIT_CRITICAL(&guard);
}

void net_uplink_get_status(net_uplink_status_t *out)
{
    taskENTER_CRITICAL(&guard);
    *out = status;
    taskEXIT_CRITICAL(&guard);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        char ip[16];
        esp_ip4addr_ntoa(&((ip_event_got_ip_t *)data)->ip_info.ip, ip, sizeof(ip));
        publish(NULL, ip);
        ESP_LOGI(TAG, "uplink ready at %s", ip);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        publish(NULL, NULL);
        const message_t lost = {.kind = MSG_LOST};
        xQueueSend(queue, &lost, 0);
    }
}

static void save(const network_t *network)
{
    nvs_handle_t nvs;
    if (nvs_open("uplink", NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_blob(nvs, "network", network, sizeof(*network)) != ESP_OK || nvs_commit(nvs) != ESP_OK)
        ESP_LOGW(TAG, "network not saved");
    nvs_close(nvs);
}

static void load(network_t *network)
{
    nvs_handle_t nvs;
    size_t size = sizeof(*network);
    memset(network, 0, sizeof(*network));
    if (nvs_open("uplink", NVS_READONLY, &nvs) != ESP_OK) return;
    if (nvs_get_blob(nvs, "network", network, &size) != ESP_OK || size != sizeof(*network))
        memset(network, 0, sizeof(*network));
    network->ssid[32] = network->password[64] = 0;
    nvs_close(nvs);
}

static void join(const network_t *network)
{
    wifi_config_t config = {0};
    memcpy(config.sta.ssid, network->ssid, strlen(network->ssid));
    memcpy(config.sta.password, network->password, strlen(network->password));
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (err == ESP_OK) err = esp_wifi_connect();
    if (err != ESP_OK) ESP_LOGW(TAG, "join failed: %s", esp_err_to_name(err));
}

static void uplink_task(void *arg)
{
    (void)arg;
    network_t network;
    load(&network);
    publish(network.ssid, NULL);
    TickType_t wait = portMAX_DELAY;
    uint32_t delay_ms = 2000;
    if (network.ssid[0]) join(&network);
    for (;;) {
        message_t message;
        if (xQueueReceive(queue, &message, wait) != pdTRUE) {
            wait = portMAX_DELAY;
            join(&network);
        } else if (message.kind == MSG_SET) {
            network = message.network;
            save(&network);
            publish(network.ssid, NULL);
            delay_ms = 2000;
            wait = portMAX_DELAY;
            esp_wifi_disconnect();
            if (network.ssid[0]) join(&network);
        } else if (network.ssid[0]) {
            net_uplink_status_t now;
            net_uplink_get_status(&now);
            if (now.connected) delay_ms = 2000; /* a stale report */
            else {
                /* Attempts share the radio with Bluetooth: back off. */
                wait = pdMS_TO_TICKS(delay_ms);
                delay_ms = delay_ms < 30000 ? delay_ms * 2 : 60000;
            }
        }
    }
}

esp_err_t net_uplink_start(void)
{
    if (queue) return ESP_OK;
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return err; /* Preserve NVS on version/space errors. */
    device_auth_info_t auth;
    /* Without per-device credentials the device stays off the network. */
    if ((err = device_auth_init(CONFIG_SDR_DEVICE_NAME)) != ESP_OK || !device_auth_get(&auth))
        return err != ESP_OK ? err : ESP_FAIL;
    if ((err = esp_netif_init()) != ESP_OK) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    if (!netif) return ESP_ERR_NO_MEM;
    esp_netif_set_hostname(netif, auth.name); /* shown in router client lists */
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if ((err = esp_wifi_init(&init)) != ESP_OK) return err;
    if ((err = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK) return err;
    if ((err = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK) return err;
    QueueHandle_t created = xQueueCreate(4, sizeof(message_t));
    if (!created) return ESP_ERR_NO_MEM;
    queue = created;
    err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
    if (err == ESP_OK) err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    if (err == ESP_OK) err = esp_wifi_start();
    /* NVS writes need a stack in DMA-capable internal RAM, as web_server does. */
    if (err == ESP_OK && xTaskCreatePinnedToCoreWithCaps(uplink_task, "net_uplink", 4096, NULL, 3, NULL, 1,
            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA) != pdPASS)
        err = ESP_ERR_NO_MEM;
    /* The screen and USB console can still set the network without Bluetooth. */
    if (err == ESP_OK) {
        const esp_err_t ble = ble_provision_start(auth.name);
        if (ble != ESP_OK) ESP_LOGW(TAG, "Bluetooth provisioning unavailable: %s", esp_err_to_name(ble));
    }
    return err;
}

esp_err_t net_uplink_set(const char *ssid, const char *password)
{
    if (!queue) return ESP_ERR_INVALID_STATE;
    message_t message = {.kind = MSG_SET};
    const size_t ssid_len = ssid ? strlen(ssid) : 0, pass_len = password ? strlen(password) : 0;
    /* WPA passphrases are 8..63 characters; empty means an open network. */
    if (ssid_len > 32 || pass_len > 63 || (pass_len && (pass_len < 8 || !ssid_len))) return ESP_ERR_INVALID_ARG;
    if (ssid_len) memcpy(message.network.ssid, ssid, ssid_len);
    if (pass_len) memcpy(message.network.password, password, pass_len);
    return xQueueSend(queue, &message, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}
