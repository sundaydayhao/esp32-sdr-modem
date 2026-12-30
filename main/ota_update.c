#include "ota_update.h"
#include <stdlib.h>
#include <string.h>
#include "device_auth.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "sdkconfig.h"

static const char *TAG = "ota";

#if CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT || CONFIG_SECURE_BOOT
enum { CHUNK = 4096, MAX_TIMEOUTS = 15 };

static esp_err_t fail(httpd_req_t *req, const char *status, const char *message)
{
    ESP_LOGW(TAG, "Update rejected: %s", message);
    httpd_resp_set_status(req, status);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr(req, message);
    return ESP_FAIL; /* the body may be unread: close the connection */
}

static void restart(void *arg) { (void)arg; esp_restart(); }

/* Rejects images for another chip or product before anything is erased. */
static bool header_ok(const uint8_t *data, size_t len)
{
    const size_t offset = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
    esp_image_header_t image;
    esp_app_desc_t app;
    if (len < offset + sizeof(app)) return false;
    memcpy(&image, data, sizeof(image));
    memcpy(&app, data + offset, sizeof(app));
    return image.magic == ESP_IMAGE_HEADER_MAGIC && image.chip_id == CONFIG_IDF_FIRMWARE_CHIP_ID &&
        app.magic_word == ESP_APP_DESC_MAGIC_WORD &&
        !strncmp(app.project_name, esp_app_get_description()->project_name, sizeof(app.project_name));
}

static esp_err_t ota_handler(httpd_req_t *req)
{
    char type[48];
    if (httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/octet-stream"))
        return fail(req, "400 Bad Request", "Expected application/octet-stream");
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part || req->content_len < CHUNK || req->content_len > part->size)
        return fail(req, "400 Bad Request", "Bad image size");
    uint8_t *buf = malloc(CHUNK);
    if (!buf) return fail(req, "500 Internal Server Error", "No memory");

    esp_ota_handle_t handle = 0;
    esp_err_t err = ESP_OK;
    size_t remaining = req->content_len;
    unsigned timeouts = 0;
    bool started = false;
    const char *status = "400 Bad Request", *message = "Upload interrupted";
    while (remaining) {
        /* Fill a whole chunk so the first one contains the app description. */
        const size_t want = remaining < CHUNK ? remaining : CHUNK;
        size_t used = 0;
        while (used < want) {
            const int n = httpd_req_recv(req, (char *)buf + used, want - used);
            if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < MAX_TIMEOUTS) continue;
            if (n <= 0) goto abort;
            timeouts = 0;
            used += n;
        }
        if (!started) {
            if (!header_ok(buf, used)) { message = "Not a firmware image for this product"; goto abort; }
            err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &handle);
            if (err != ESP_OK) {
                status = "409 Conflict";
                message = err == ESP_ERR_OTA_ROLLBACK_INVALID_STATE ?
                    "Previous update is still on trial; retry in a minute" : "Cannot start update";
                goto abort;
            }
            started = true;
        }
        if (esp_ota_write(handle, buf, used) != ESP_OK) {
            status = "500 Internal Server Error"; message = "Flash write failed";
            goto abort;
        }
        remaining -= used;
    }
    free(buf);
    buf = NULL;
    started = false; /* esp_ota_end() frees the handle even when it fails */
    err = esp_ota_end(handle);
    if (err != ESP_OK)
        return fail(req, "400 Bad Request", err == ESP_ERR_OTA_VALIDATE_FAILED ?
                    "Image is damaged or not signed with the product key" : "Cannot finish update");
    if (esp_ota_set_boot_partition(part) != ESP_OK)
        return fail(req, "500 Internal Server Error", "Cannot select the new image");

    ESP_LOGI(TAG, "Update stored in %s; restarting", part->label);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t sent = httpd_resp_sendstr(req, "{\"updated\":true}");
    /* Let the reply leave before the radio goes down. */
    static esp_timer_handle_t timer;
    const esp_timer_create_args_t args = {.callback = restart, .name = "ota_restart"};
    if (!timer && esp_timer_create(&args, &timer) != ESP_OK) esp_restart();
    esp_timer_start_once(timer, 1500000);
    return sent;
abort:
    if (started) esp_ota_abort(handle);
    free(buf);
    return fail(req, status, message);
}
#else
static esp_err_t ota_handler(httpd_req_t *req)
{
    /* Never accept unsigned images over the network. */
    httpd_resp_set_status(req, "501 Not Implemented");
    httpd_resp_sendstr(req, "This build does not verify signatures, so updates are disabled");
    return ESP_FAIL;
}
#endif

esp_err_t ota_update_register(httpd_handle_t server)
{
    const httpd_uri_t route = {.uri = "/api/ota", .method = HTTP_POST, .handler = ota_handler};
    return device_auth_register(server, &route);
}

void ota_update_confirm(bool healthy)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
        state != ESP_OTA_IMG_PENDING_VERIFY) return;
    if (healthy) {
        const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "New firmware confirmed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGE(TAG, "New firmware failed its start-up check; rolling back");
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
}
