// The certificate of the encrypted page. Nobody vouches for it, the device makes it itself: a browser
// warns once, and then gives the page what it keeps from unencrypted ones, the phone's position.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t cert[700];          // DER
    size_t cert_len;
    uint8_t key[160];
    size_t key_len;
} cert_t;

// Reads it from flash, or makes a new one for this name (about a second). Needs 8 kB of stack.
bool cert_get(const char *host, cert_t *out);
