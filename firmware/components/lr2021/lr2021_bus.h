// What the parts of the LR2021 driver share: one command to the radio at a time (lr2021.c).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define LR_BUS_MAX 32       // bytes of arguments or of an answer

// Sends an opcode with n bytes of arguments (args may be NULL when n is 0).
esp_err_t lr_bus_send(uint16_t opcode, const uint8_t *args, size_t n);
// The same, then asks the radio whether it took the command: ESP_ERR_INVALID_RESPONSE if not.
esp_err_t lr_bus_send_checked(uint16_t opcode, const uint8_t *args, size_t n);
// Sends a command and reads its answer of m bytes, without the two status bytes in front of it.
esp_err_t lr_bus_query(uint16_t opcode, const uint8_t *args, size_t n, uint8_t *answer, size_t m);
