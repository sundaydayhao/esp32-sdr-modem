#include "api_auth.h"
#include <string.h>
#include "device_auth.h"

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

esp_err_t api_auth_register(httpd_handle_t server, const httpd_uri_t *route)
{
    httpd_uri_t guarded = *route;
    guarded.user_ctx = (void *)route->handler;
    guarded.handler = guard;
    return httpd_register_uri_handler(server, &guarded);
}
