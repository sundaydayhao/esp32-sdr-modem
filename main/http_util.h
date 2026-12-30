#pragma once
#include "cJSON.h"
#include "esp_http_server.h"

/* Random per boot, so clients can tell that the device restarted. */
void http_boot_id_init(void);
const char *http_boot_id(void);
void http_no_cache(httpd_req_t *req);
/* Takes ownership of `json`; NULL answers with an out-of-memory error. */
esp_err_t http_send_json(httpd_req_t *req, cJSON *json);
