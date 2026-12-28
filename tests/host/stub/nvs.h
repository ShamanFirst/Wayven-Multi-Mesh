#pragma once
#include <stddef.h>
typedef int nvs_handle_t;
#define NVS_READWRITE 1
#define NVS_READONLY 0
#define ESP_ERR_NVS_NOT_FOUND 5
#ifndef ESP_ERR_NO_MEM
#define ESP_ERR_NO_MEM 0x101
#endif
typedef int esp_err_t;
#define esp_err_to_name(e) ""
#define nvs_open(a,b,c) ((void)(c),1)
#define nvs_set_blob(a,b,c,d) 0
#define nvs_get_blob(a,b,c,d) 1
#define nvs_erase_key(a,b) 0
#define nvs_erase_all(a) 0
#define nvs_commit(a) 0
#define nvs_close(a) ((void)0)
