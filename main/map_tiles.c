#include "map_tiles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net_uplink.h"
#include "png.h"

static const char *TAG = "map-tiles";

/* The canvas shows at most nine tiles, two layers each with an overlay. */
#define SLOTS 48
#define PIXELS (SDR_MAP_TILE * SDR_MAP_TILE)
#define MAX_PNG (256 * 1024)
#define RETRY_MS 30000

typedef enum { SLOT_FREE, SLOT_WANTED, SLOT_LOADING, SLOT_READY, SLOT_FAILED } slot_state_t;
typedef struct
{
    slot_state_t state;
    uint8_t zoom;
    uint32_t x, y;
    uint32_t used;   /* frame that last asked for it */
    int64_t retry_ms;
    uint16_t *pixels;
} slot_t;

static slot_t slots[SLOTS];
static SemaphoreHandle_t lock;
static TaskHandle_t worker;
static uint32_t frame;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/* Copy the URL template, replacing {z}, {x} and {y}. */
static bool tile_url(char *out, size_t size, const char *format, uint8_t z, uint32_t x, uint32_t y)
{
    size_t used = 0;
    for (const char *p = format; *p;) {
        int n;
        if (p[0] == '{' && p[1] && p[2] == '}' && strchr("zxy", p[1])) {
            const uint32_t value = p[1] == 'z' ? z : p[1] == 'x' ? x : y;
            n = snprintf(out + used, size - used, "%lu", (unsigned long)value);
            p += 3;
        } else {
            n = snprintf(out + used, size - used, "%c", *p++);
        }
        if (n < 0 || (size_t)n >= size - used) return false;
        used += n;
    }
    return used > 0;
}

/* One persistent client per task: reusing the TLS session matters a lot. */
static esp_http_client_handle_t client;

static bool download(const char *url, uint8_t *body, size_t *length)
{
    if (!client) {
        const esp_http_client_config_t config = {
            .url = url,
            .user_agent = CONFIG_PSK_MAP_USER_AGENT,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .timeout_ms = 8000,
            .keep_alive_enable = true,
        };
        if (!(client = esp_http_client_init(&config))) return false;
    } else if (esp_http_client_set_url(client, url) != ESP_OK) {
        return false;
    }
    bool ok = false;
    if (esp_http_client_open(client, 0) == ESP_OK && esp_http_client_fetch_headers(client) >= 0) {
        const int status = esp_http_client_get_status_code(client);
        size_t used = 0;
        int n = 0;
        while (status == 200 && used < MAX_PNG &&
               (n = esp_http_client_read(client, (char *)body + used, MAX_PNG - used)) > 0)
            used += n;
        ok = status == 200 && n >= 0 && used > 0 && esp_http_client_is_complete_data_received(client);
        if (!ok) ESP_LOGW(TAG, "tile request failed, HTTP status %d", status);
        *length = used;
    }
    if (!ok) {
        /* A half-read reply cannot be reused. */
        esp_http_client_cleanup(client);
        client = NULL;
    }
    return ok;
}

/* Decode a 256 px PNG and lay it over the RGB565 tile. The base layer starts on
 * white; a label overlay keeps what its transparent pixels leave uncovered. */
static bool decode(const uint8_t *body, size_t length, uint16_t *out, uint8_t *rgba, bool base)
{
    png_image image = {.version = PNG_IMAGE_VERSION};
    if (!png_image_begin_read_from_memory(&image, body, length)) return false;
    image.format = PNG_FORMAT_RGBA;
    if (image.width != SDR_MAP_TILE || image.height != SDR_MAP_TILE ||
        !png_image_finish_read(&image, NULL, rgba, 0, NULL)) {
        png_image_free(&image);
        return false;
    }
    for (unsigned n = 0; n < PIXELS; ++n) {
        const uint8_t *c = rgba + 4 * n;
        const unsigned a = c[3];
        const uint16_t under = base ? 0xFFFF : out[n];
        const unsigned r = (c[0] * a + (under >> 11 << 3) * (255 - a)) / 255;
        const unsigned g = (c[1] * a + ((under >> 5 & 0x3F) << 2) * (255 - a)) / 255;
        const unsigned b = (c[2] * a + ((under & 0x1F) << 3) * (255 - a)) / 255;
        out[n] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
    }
    return true;
}

static bool fetch_layer(const char *format, const slot_t *want, uint16_t *out, uint8_t *body, uint8_t *rgba, bool base)
{
    char url[384];
    size_t length = 0;
    return tile_url(url, sizeof(url), format, want->zoom, want->x, want->y) && download(url, body, &length) &&
           decode(body, length, out, rgba, base);
}

/* Newest request first: what is on screen now beats what has scrolled away. */
static slot_t *next_wanted(void)
{
    slot_t *best = NULL;
    for (unsigned n = 0; n < SLOTS; ++n)
        if (slots[n].state == SLOT_WANTED && slots[n].used == frame) {
            best = slots + n;
            break;
        }
    return best;
}

static void fetch_task(void *arg)
{
    (void)arg;
    uint8_t *body = heap_caps_malloc(MAX_PNG, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *rgba = heap_caps_malloc(PIXELS * 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body || !rgba) {
        ESP_LOGE(TAG, "no memory for tile download");
        free(body);
        free(rgba);
        worker = NULL;
        vTaskDelete(NULL);
        return;
    }
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (;;) {
            xSemaphoreTake(lock, portMAX_DELAY);
            slot_t *slot = next_wanted();
            slot_t want = {0};
            if (slot) {
                slot->state = SLOT_LOADING;
                want = *slot;
            }
            xSemaphoreGive(lock);
            if (!slot) break;
            /* A loading slot is never recycled, so its pixels are ours. */
            bool ok = fetch_layer(CONFIG_PSK_MAP_TILE_URL, &want, want.pixels, body, rgba, true);
            if (ok && CONFIG_PSK_MAP_OVERLAY_URL[0])
                ok = fetch_layer(CONFIG_PSK_MAP_OVERLAY_URL, &want, want.pixels, body, rgba, false);
            xSemaphoreTake(lock, portMAX_DELAY);
            slot->state = ok ? SLOT_READY : SLOT_FAILED;
            slot->retry_ms = now_ms() + RETRY_MS;
            xSemaphoreGive(lock);
        }
    }
}

esp_err_t map_tiles_start(void)
{
    if (worker) return ESP_OK;
    if (!lock && !(lock = xSemaphoreCreateMutex())) return ESP_ERR_NO_MEM;
    /* TLS handshakes need a deep stack. Low priority: the map never competes
     * with reception. */
    return xTaskCreatePinnedToCore(fetch_task, "map_tiles", 10240, NULL, 2, &worker, 1) == pdPASS ? ESP_OK
                                                                                                 : ESP_ERR_NO_MEM;
}

/* The slot holding this tile, else the least recently wanted one to reuse. */
static slot_t *find_slot(const sdr_map_tile_t *tile)
{
    slot_t *victim = NULL;
    for (unsigned n = 0; n < SLOTS; ++n) {
        slot_t *s = slots + n;
        if (s->state != SLOT_FREE && s->zoom == tile->zoom && s->x == tile->x && s->y == tile->y) return s;
        if (s->state != SLOT_LOADING && s->used != frame &&
            (!victim || (s->state == SLOT_FREE && victim->state != SLOT_FREE) ||
             (s->state != SLOT_FREE && victim->state != SLOT_FREE && s->used < victim->used)))
            victim = s;
    }
    if (!victim) return NULL;
    if (!victim->pixels &&
        !(victim->pixels = heap_caps_malloc(PIXELS * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)))
        return NULL;
    victim->state = SLOT_WANTED;
    victim->zoom = tile->zoom;
    victim->x = tile->x;
    victim->y = tile->y;
    return victim;
}

map_tiles_state_t map_tiles_draw(uint16_t *pixels, int width, int height, const sdr_map_view_t *view)
{
    sdr_map_tile_t tiles[24];
    const unsigned count = sdr_map_tiles(view, width, height, tiles, sizeof(tiles) / sizeof(tiles[0]));
    net_uplink_status_t uplink;
    net_uplink_get_status(&uplink);
    sdr_map_clear(pixels, width, height);
    if (!worker) return MAP_TILES_ERROR;
    unsigned missing = 0, failed = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    ++frame;
    for (unsigned n = 0; n < count; ++n) {
        slot_t *slot = find_slot(tiles + n);
        if (!slot) { ++missing; continue; }
        slot->used = frame;
        if (slot->state == SLOT_READY) {
            sdr_map_blit(pixels, width, height, tiles[n].left, tiles[n].top, slot->pixels);
            continue;
        }
        ++missing;
        if (slot->state == SLOT_FAILED) {
            if (now_ms() < slot->retry_ms) ++failed;
            else slot->state = SLOT_WANTED;
        }
    }
    xSemaphoreGive(lock);
    if (!missing) return MAP_TILES_READY;
    if (!uplink.connected) return MAP_TILES_OFFLINE;
    xTaskNotifyGive(worker);
    return failed == missing ? MAP_TILES_ERROR : MAP_TILES_LOADING;
}

const char *map_tiles_attribution(void) { return CONFIG_PSK_MAP_ATTRIBUTION; }
