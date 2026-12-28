#pragma once
#include <stdint.h>
#define ESP_MAC_WIFI_SOFTAP 1
int esp_read_mac(uint8_t *mac, int type);
