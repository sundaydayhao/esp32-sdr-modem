#include "modem_web.h"
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "api_auth.h"
#include "content_service.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "http_util.h"
#include "modem_image.h"
#include "modem_session.h"
#include "modem_status.h"
#include "transport.h"

static esp_err_t receive_handler(httpd_req_t *req)
{
    char query[80], value[32];
    uint64_t cursor = 0, lost;
    if (httpd_req_get_url_query_len(req)) {
        if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
            httpd_query_key_value(query, "cursor", value, sizeof(value)) != ESP_OK || !value[0])
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid cursor");
        for (const char *p = value; *p; ++p)
            if (*p < '0' || *p > '9') return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid cursor");
        errno = 0;
        cursor = strtoull(value, NULL, 10);
        if (errno == ERANGE) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Cursor overflow");
    }
    uint8_t bytes[1024];
    uint32_t epoch;
    const size_t n = transport_read(&cursor, bytes, sizeof(bytes), &lost, &epoch);
    char next[24], skipped[24], generation[16];
    snprintf(next, sizeof(next), "%" PRIu64, cursor);
    snprintf(skipped, sizeof(skipped), "%" PRIu64, lost);
    snprintf(generation, sizeof(generation), "%" PRIu32, epoch);
    http_no_cache(req);
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "X-Next-Cursor", next);
    httpd_resp_set_hdr(req, "X-Lost-Bytes", skipped);
    httpd_resp_set_hdr(req, "X-Content-Epoch", generation);
    return httpd_resp_send(req, (const char *)bytes, n);
}

static esp_err_t status_handler(httpd_req_t *req)
{
    modem_status_t s;
    modem_status_get(&s);
    content_status_t cs;
    content_get_status(&cs);
    if (cs.epoch != s.content_epoch) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "Content changing; retry");
    }
    const psk_mode_info_t *mode = psk_mode_info(s.mode);
    cJSON *json = cJSON_CreateObject();
    if (!json) return http_send_json(req, NULL);
    cJSON_AddStringToObject(json, "boot_id", http_boot_id());
    cJSON_AddNumberToObject(json, "content_type", s.content_type);
    cJSON_AddNumberToObject(json, "content_epoch", s.content_epoch);
    cJSON_AddStringToObject(json, "role", s.display_role ? "TX" : "RX");
    cJSON_AddNumberToObject(json, "image_rows", cs.image_rows);
    cJSON_AddNumberToObject(json, "image_version", cs.image_version);
    cJSON_AddNumberToObject(json, "image_bad_rows", cs.image_bad_rows);
    cJSON_AddNumberToObject(json, "voice_rate", cs.voice_rate);
    cJSON_AddNumberToObject(json, "voice_packets", cs.voice_packets);
    cJSON_AddNumberToObject(json, "voice_frames", cs.voice_frames);
    cJSON_AddNumberToObject(json, "voice_crc_errors", cs.voice_crc_errors);
    cJSON_AddNumberToObject(json, "voice_tx_packets", cs.voice_tx_packets);
    cJSON_AddNumberToObject(json, "voice_tx_bytes", cs.voice_tx_bytes);
    cJSON_AddNumberToObject(json, "voice_tx_pending", cs.voice_tx_pending);
    cJSON_AddNumberToObject(json, "queue_drops", cs.queue_drops);
    cJSON_AddStringToObject(json, "voice_codec", "Codec2 700C");
    cJSON_AddBoolToObject(json, "codec_ready", cs.codec_ready);
    cJSON_AddBoolToObject(json, "voice_draining", cs.draining);
    cJSON_AddNumberToObject(json, "encoded_frames", cs.encoded_frames);
    cJSON_AddNumberToObject(json, "decoded_frames", cs.decoded_frames);
    cJSON_AddNumberToObject(json, "concealed_frames", cs.concealed_frames);
    cJSON_AddNumberToObject(json, "lost_packets", cs.lost_packets);
    cJSON_AddNumberToObject(json, "duplicates", cs.duplicates);
    cJSON_AddNumberToObject(json, "codec_max_us", cs.codec_max_us);
    cJSON_AddNumberToObject(json, "output_errors", cs.output_errors);
    char frame[VOICE_FRAME_BYTES * 3 + 1];
    for (unsigned i = 0; i < VOICE_FRAME_BYTES; ++i) snprintf(frame + i * 3, 4, "%02X ", cs.last_voice_frame[i]);
    cJSON_AddStringToObject(json, "last_voice_frame", frame);
    cJSON_AddStringToObject(json, "mode", mode->name);
    cJSON_AddNumberToObject(json, "rsid_id", s.rsid_id);
    cJSON_AddBoolToObject(json, "rsid_enabled", s.rsid_enabled);
    cJSON_AddNumberToObject(json, "rsid_detections", s.rsid_detections);
    cJSON_AddNumberToObject(json, "rsid_tone_hz", s.rsid_tone_hz);
    cJSON_AddNumberToObject(json, "mode_id", s.mode);
    cJSON_AddNumberToObject(json, "tone_hz", s.tone_hz);
    cJSON_AddNumberToObject(json, "baud", mode->baud);
    cJSON_AddNumberToObject(json, "carriers", mode->carriers);
    const double coded = mode->baud * mode->bits_per_symbol * mode->carriers;
    cJSON_AddNumberToObject(json, "information_bps", coded * (mode->fec ? (mode->punctured ? 2.0/3.0 : 0.5) : 1.0));
    cJSON_AddNumberToObject(json, "lock_state", s.lock_state);
    cJSON_AddNumberToObject(json, "input_level", s.input_level);
    cJSON_AddNumberToObject(json, "samples_per_second", s.samples_per_second);
    cJSON_AddNumberToObject(json, "dsp_load_percent", s.dsp_load_permille / 10.0);
    cJSON_AddNumberToObject(json, "dsp_max_us", s.dsp_max_us);
    cJSON_AddNumberToObject(json, "block_budget_us", s.block_budget_us);
    cJSON_AddNumberToObject(json, "deadline_misses", s.deadline_misses);
    cJSON_AddNumberToObject(json, "read_errors", s.read_errors);
    cJSON_AddNumberToObject(json, "received_bytes", (double)transport_received_bytes());
    cJSON_AddNumberToObject(json, "usb_dropped_bytes", (double)transport_usb_dropped_bytes());
    cJSON_AddNumberToObject(json, "internal_heap_min", heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(json, "uptime_ms", (double)(esp_timer_get_time() / 1000));
    return http_send_json(req, json);
}

static esp_err_t modes_handler(httpd_req_t *req)
{
    cJSON *json = cJSON_CreateArray();
    if (!json) return http_send_json(req, NULL);
    for (size_t i = 0; i < psk_mode_count(); ++i) {
        cJSON *item = cJSON_CreateObject();
        if (!item) { cJSON_Delete(json); return http_send_json(req, NULL); }
        cJSON_AddNumberToObject(item, "id", i);
        cJSON_AddStringToObject(item, "name", psk_mode_info_at(i)->name);
        cJSON_AddBoolToObject(item, "image_allowed", modem_image_mode_allowed((psk_mode_t)i));
        cJSON_AddItemToArray(json, item);
    }
    return http_send_json(req, json);
}

static esp_err_t config_handler(httpd_req_t *req)
{
    char body[129], content_type[48];
    /* JSON prevents cross-origin HTML form submissions on the AP. */
    if (httpd_req_get_hdr_value_str(req, "Content-Type", content_type, sizeof(content_type)) != ESP_OK ||
        strcmp(content_type, "application/json") != 0 || req->content_len == 0 || req->content_len >= sizeof(body))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected small JSON request");
    size_t used = 0;
    while (used < req->content_len) {
        int n = httpd_req_recv(req, body + used, req->content_len - used);
        if (n <= 0) return ESP_FAIL;
        used += n;
    }
    body[used] = 0;
    cJSON *json = cJSON_ParseWithLengthOpts(body, used + 1, NULL, true);
    const cJSON *mode = cJSON_GetObjectItemCaseSensitive(json, "mode");
    const cJSON *tone = cJSON_GetObjectItemCaseSensitive(json, "tone_hz");
    const cJSON *content = cJSON_GetObjectItemCaseSensitive(json, "content_type");
    modem_status_t current;
    modem_status_get(&current);
    const int selected = content && cJSON_IsNumber(content) ? content->valueint : current.content_type;
    const bool valid = (!content || (cJSON_IsNumber(content) && content->valuedouble == selected)) &&
        selected >= 0 && selected < CONTENT_COUNT && cJSON_IsNumber(mode) && cJSON_IsNumber(tone) &&
        isfinite(mode->valuedouble) && isfinite(tone->valuedouble) &&
        mode->valuedouble >= 0 && mode->valuedouble < PSK_MODE_COUNT &&
        mode->valuedouble == mode->valueint && tone->valuedouble == tone->valueint &&
        tone->valueint >= 100 && tone->valueint <= 3500 &&
        (selected != CONTENT_IMAGE || modem_image_mode_allowed((psk_mode_t)mode->valueint)) &&
        (selected != CONTENT_AUDIO || ((mode->valueint == PSK_MODE_8PSK1200F || mode->valueint == PSK_MODE_8PSK1000F) && tone->valueint == 2000));
    if (!valid) {
        cJSON_Delete(json);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid mode or tone (100-3500 Hz)");
    }
    const control_cmd_t cmd = {.type = CONTROL_RX_CONFIG, .psk_mode = (psk_mode_t)mode->valueint,
                               .tone_hz = tone->valueint, .content_type = selected};
    const bool queued = modem_session_post(&cmd);
    cJSON_Delete(json);
    if (!queued) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "Receiver busy; retry");
    }
    httpd_resp_set_status(req, "202 Accepted");
    http_no_cache(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"queued\":true}");
}

static void put_le32(uint8_t *out, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) out[i] = (uint8_t)(value >> (i * 8));
}

static esp_err_t image_handler(httpd_req_t *req)
{
    enum { BMP_BYTES = 54 + 96 * 96 * 3 };
    uint8_t *storage = heap_caps_malloc(BMP_BYTES + MODEM_IMAGE_PIXEL_COUNT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!storage) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No image memory");
    uint8_t *pixels = storage + BMP_BYTES;
    content_status_t cs;
    content_copy_image(pixels, &cs);
    memset(storage, 0, 54);
    storage[0] = 'B'; storage[1] = 'M';
    put_le32(storage + 2, BMP_BYTES); put_le32(storage + 10, 54); put_le32(storage + 14, 40);
    put_le32(storage + 18, 96); put_le32(storage + 22, 96);
    storage[26] = 1; storage[28] = 24; put_le32(storage + 34, BMP_BYTES - 54);
    for (unsigned y = 0; y < 96; ++y) for (unsigned x = 0; x < 96; ++x) {
        const uint8_t p = pixels[(95 - y) * 96 + x];
        uint8_t *rgb = storage + 54 + (y * 96 + x) * 3;
        rgb[0] = (p & 3) * 255 / 3; rgb[1] = ((p >> 2) & 7) * 255 / 7; rgb[2] = (p >> 5) * 255 / 7;
    }
    char epoch[16], version[16];
    snprintf(epoch, sizeof(epoch), "%" PRIu32, cs.epoch);
    snprintf(version, sizeof(version), "%" PRIu32, cs.image_version);
    http_no_cache(req);
    httpd_resp_set_hdr(req, "X-Content-Epoch", epoch);
    httpd_resp_set_hdr(req, "X-Image-Version", version);
    httpd_resp_set_type(req, "image/bmp");
    const esp_err_t result = httpd_resp_send(req, (const char *)storage, BMP_BYTES);
    free(storage);
    return result;
}

esp_err_t modem_web_register(httpd_handle_t server)
{
    const httpd_uri_t routes[] = {
        {.uri = "/api/rx", .method = HTTP_GET, .handler = receive_handler},
        {.uri = "/api/status", .method = HTTP_GET, .handler = status_handler},
        {.uri = "/api/modes", .method = HTTP_GET, .handler = modes_handler},
        {.uri = "/api/config", .method = HTTP_POST, .handler = config_handler},
        {.uri = "/api/image", .method = HTTP_GET, .handler = image_handler},
    };
    for (size_t i = 0; i < sizeof(routes)/sizeof(routes[0]); ++i) {
        const esp_err_t err = api_auth_register(server, &routes[i]);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}
