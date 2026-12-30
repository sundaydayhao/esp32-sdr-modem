#include "device_auth.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "bootloader_random.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "nvs.h"

#define NAMESPACE "device"
/* No 0/o or 1/i/l, so codes can be copied from the screen without mistakes. */
static const char ALPHABET[] = "23456789abcdefghjkmnpqrstuvwxyz";
static const char *TAG = "device-auth";
static device_auth_info_t s_info;
static atomic_bool s_ready;

static void random_text(char *out, size_t len)
{
    const uint8_t limit = 256 - 256 % (sizeof(ALPHABET) - 1); /* no modulo bias */
    for (size_t i = 0; i < len;) {
        uint8_t byte;
        esp_fill_random(&byte, 1);
        if (byte < limit) out[i++] = ALPHABET[byte % (sizeof(ALPHABET) - 1)];
    }
    out[len] = 0;
}

static esp_err_t load_or_create(nvs_handle_t nvs, const char *key, char *out, size_t len)
{
    size_t size = len + 1;
    esp_err_t err = nvs_get_str(nvs, key, out, &size);
    if (err == ESP_OK && size == len + 1) return ESP_OK;
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND && err != ESP_ERR_NVS_INVALID_LENGTH) return err;
    random_text(out, len);
    return nvs_set_str(nvs, key, out);
}

esp_err_t device_auth_init(const char *ssid_prefix)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    char id[5];
    /* The P4 has no radio of its own to seed the RNG. */
    bootloader_random_enable();
    err = load_or_create(nvs, "id", id, 4);
    if (err == ESP_OK) err = load_or_create(nvs, "ap_pass", s_info.password, DEVICE_AUTH_PASSWORD_LEN);
    if (err == ESP_OK) err = load_or_create(nvs, "code", s_info.code, DEVICE_AUTH_CODE_LEN);
    bootloader_random_disable();
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    if (err != ESP_OK) return err;
    snprintf(s_info.ssid, sizeof(s_info.ssid), "%.27s-%s", ssid_prefix, id);
    atomic_store(&s_ready, true);
    return ESP_OK;
}

bool device_auth_get(device_auth_info_t *info)
{
    if (!atomic_load(&s_ready)) return false;
    *info = s_info;
    return true;
}

bool device_auth_code_ok(const char *code, size_t len)
{
    if (!atomic_load(&s_ready) || len != DEVICE_AUTH_CODE_LEN) return false;
    unsigned diff = 0; /* constant time */
    for (size_t i = 0; i < len; ++i) diff |= (unsigned char)code[i] ^ (unsigned char)s_info.code[i];
    return diff == 0;
}

static esp_err_t guard(httpd_req_t *req)
{
    char header[7 + DEVICE_AUTH_CODE_LEN + 1];
    if (httpd_req_get_hdr_value_str(req, "Authorization", header, sizeof(header)) == ESP_OK &&
        !strncmp(header, "Bearer ", 7) && device_auth_code_ok(header + 7, strlen(header + 7)))
        return ((esp_err_t (*)(httpd_req_t *))req->user_ctx)(req);
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Bearer");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_sendstr(req, "Access code required");
    /* Do not drain a large rejected upload; drop the connection instead. */
    return req->content_len > 1024 ? ESP_FAIL : err;
}

esp_err_t device_auth_register(httpd_handle_t server, const httpd_uri_t *route)
{
    httpd_uri_t guarded = *route;
    guarded.user_ctx = (void *)route->handler;
    guarded.handler = guard;
    return httpd_register_uri_handler(server, &guarded);
}

static void reset_task(void *arg)
{
    (void)arg;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_erase_all(nvs);
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    if (err == ESP_OK) esp_restart();
    ESP_LOGE(TAG, "Credential reset failed: %s", esp_err_to_name(err));
    vTaskDeleteWithCaps(NULL);
}

esp_err_t device_auth_reset(void)
{
    /* Flash writes need a DMA-capable internal stack, whoever the caller is. */
    return xTaskCreatePinnedToCoreWithCaps(reset_task, "auth_reset", 4096, NULL, 3, NULL, 1,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
