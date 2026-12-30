#include "web_server.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "http_util.h"
#include "modem_web.h"
#include "net_uplink.h"
#include "ota_update.h"
#include "sdr_audio_wifi.h"
#include "sdr_web.h"

static const char *TAG = "device-api";

static void web_task(void *arg)
{
    (void)arg;
    esp_err_t err = net_uplink_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Network startup failed: %s; check C6 ESP-Hosted firmware/SDIO. RX continues.", esp_err_to_name(err));
        ota_update_confirm(false);
        vTaskDeleteWithCaps(NULL);
        return;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = 1;
    config.task_priority = 3;
    config.stack_size = 8192;
    /* The update handler writes flash, so the stack must not land in SPM. */
    config.task_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA;
    config.max_open_sockets = 5;
    config.max_uri_handlers = 24;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 2;
    config.send_wait_timeout = 2;
    ESP_LOGI(TAG, "heap before HTTP: DMA=%u largest=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    httpd_handle_t server = NULL;
    err = httpd_start(&server, &config);
    if (err == ESP_OK) err = modem_web_register(server);
    if (err == ESP_OK) err = sdr_web_register(server);
    if (err == ESP_OK) err = ota_update_register(server);
    bool healthy = err == ESP_OK;
    if (err != ESP_OK) {
        if (server) httpd_stop(server);
        ESP_LOGE(TAG, "HTTP startup failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "Android device API ready on port 80 (address and access code on screen or 'SDR PAIR')");
        esp_err_t audio=sdr_audio_wifi_start();
        if(audio!=ESP_OK){ESP_LOGE(TAG,"Wi-Fi audio startup failed: %s",esp_err_to_name(audio));healthy=false;}
    }
    /* A new image must survive a while, not just start, before it is kept. */
    if (healthy) vTaskDelay(pdMS_TO_TICKS(30000));
    ota_update_confirm(healthy);
    vTaskDeleteWithCaps(NULL);
}

esp_err_t web_server_start(void)
{
    http_boot_id_init();
    /* P4 SPM satisfies INTERNAL but IDF 5.5's flash cache guard rejects an
     * SPM stack. NVS initialization must run from DRAM (DMA-capable SRAM). */
    return xTaskCreatePinnedToCoreWithCaps(web_task, "rx_net_start", 6144, NULL, 3, NULL, 1,
                                         MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA) == pdPASS ?
        ESP_OK : ESP_ERR_NO_MEM;
}
