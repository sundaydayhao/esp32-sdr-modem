#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The two text payloads of the Bluetooth provisioning service (docs/API.md). */

/* Parses "ssid" or "ssid\npassword"; an empty payload means "forget the saved
 * network". The password is empty or 8..63 characters. */
bool provision_parse_network(const uint8_t *data, size_t len, char ssid[33], char password[64]);
/* Writes "connected\nip\naccess_code\nssid" and returns its length. The SSID
 * comes last because it is the only field with unrestricted content. */
size_t provision_format_status(char *out, size_t size, bool connected, const char *ip,
                               const char *code, const char *ssid);
