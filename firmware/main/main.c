// Wayven Multi Mesh: Meshtastic and MeshCore at once over one LR2021, with a web page.
#include "api.h"
#include "ble.h"
#include "dev_cfg.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mesh_modem.h"
#include "mesh_store.h"
#include "mesh_svc.h"
#include "net.h"
#include "nvs_flash.h"
#include "web.h"

#define PIN_BUTTON 0            // BOOT on the board
#define HOLD_MS    5000
#define TRUST_S    60           // a new firmware that runs this long and shows its page is kept

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    mesh_store_init();                      // the settings are there
    dev_cfg_load();
    ble_start();                            // first: it leaves no holes where the decoders want their long tables
    api_start();
    const bool radio = mesh_svc_start();
    net_start();
    const bool page = web_start();
    mesh_modem_settled();
    if (!radio) {
        ESP_LOGE("main", "the mesh part did not start");
    }
    const gpio_config_t b = {.pin_bit_mask = 1ULL << PIN_BUTTON, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&b);
    int held = 0;
    bool trusted = false;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (gpio_get_level(PIN_BUTTON) == 0) {
            held += 50;
            if (held == HOLD_MS) {
                net_rescue();
            }
        } else {
            if (held >= 50 && held < HOLD_MS) {
                net_wake();
                ble_pair_open();
            }
            held = 0;
        }
        if (!trusted && radio && page && mesh_svc_ready() && esp_timer_get_time() > TRUST_S * 1000000LL) {
            trusted = true;
            esp_ota_mark_app_valid_cancel_rollback();
        }
    }
}
