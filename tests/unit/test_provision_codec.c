#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "provision_codec.h"

static bool parse(const char *text, char ssid[33], char password[64])
{
    return provision_parse_network((const uint8_t *)text, strlen(text), ssid, password);
}

int main(void)
{
    char ssid[33], password[64];
    assert(parse("My Phone\nsecret123", ssid, password));
    assert(!strcmp(ssid, "My Phone") && !strcmp(password, "secret123"));
    assert(parse("open", ssid, password) && !strcmp(ssid, "open") && !password[0]);
    assert(parse("open\n", ssid, password) && !password[0]);
    assert(parse("", ssid, password) && !ssid[0] && !password[0]); /* forget */
    assert(!parse("\nsecret123", ssid, password)); /* password without a name */
    assert(!parse("name\nshort", ssid, password));
    assert(!parse("123456789012345678901234567890123", ssid, password));
    assert(!provision_parse_network((const uint8_t *)"a\0b", 3, ssid, password));
    char longest[97];
    memset(longest, 'x', sizeof(longest));
    longest[32] = '\n';
    assert(provision_parse_network((const uint8_t *)longest, 32 + 1 + 63, ssid, password));
    assert(strlen(ssid) == 32 && strlen(password) == 63);
    assert(!provision_parse_network((const uint8_t *)longest, 32 + 1 + 64, ssid, password));

    char status[80];
    size_t len = provision_format_status(status, sizeof(status), true, "192.168.43.20", "abcdefgh", "My Phone");
    assert(len == strlen(status) && !strcmp(status, "1\n192.168.43.20\nabcdefgh\nMy Phone"));
    assert(provision_format_status(status, 8, false, "", "abcdefgh", "") == 7);
    puts("provision codec: ok");
    return 0;
}
