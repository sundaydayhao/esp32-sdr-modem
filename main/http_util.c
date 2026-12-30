#include "http_util.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_random.h"

static char s_boot_id[17];

void http_boot_id_init(void)
{
    snprintf(s_boot_id, sizeof(s_boot_id), "%08" PRIx32 "%08" PRIx32, esp_random(), esp_random());
}
const char *http_boot_id(void) { return s_boot_id; }

void http_no_cache(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "X-Boot-Id", s_boot_id);
}

esp_err_t http_send_json(httpd_req_t *req, cJSON *json)
{
    if (!json) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No memory");
    char *body = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!body) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No memory");
    http_no_cache(req);
    httpd_resp_set_type(req, "application/json");
    const esp_err_t err = httpd_resp_sendstr(req, body);
    free(body);
    return err;
}
