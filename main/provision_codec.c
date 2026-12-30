#include "provision_codec.h"
#include <stdio.h>
#include <string.h>

bool provision_parse_network(const uint8_t *data, size_t len, char ssid[33], char password[64])
{
    if (len && (!data || memchr(data, 0, len))) return false;
    const uint8_t *split = len ? memchr(data, '\n', len) : NULL;
    const size_t ssid_len = split ? (size_t)(split - data) : len;
    const size_t pass_len = split ? len - ssid_len - 1 : 0;
    if (ssid_len > 32 || pass_len > 63 || (pass_len && (pass_len < 8 || !ssid_len))) return false;
    if (ssid_len) memcpy(ssid, data, ssid_len);
    if (pass_len) memcpy(password, split + 1, pass_len);
    ssid[ssid_len] = 0;
    password[pass_len] = 0;
    return true;
}

size_t provision_format_status(char *out, size_t size, bool connected, const char *ip,
                               const char *code, const char *ssid)
{
    const int n = snprintf(out, size, "%d\n%s\n%s\n%s", connected, ip, code, ssid);
    if (n < 0 || !size) return 0;
    return (size_t)n < size ? (size_t)n : size - 1;
}
