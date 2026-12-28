#include "net.h"

#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "ble.h"
#include "dev_cfg.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TRY_MS       20000          // to join before our own network comes to help
#define AGAIN_MS     60000          // between attempts while it helps
#define RELEASE_MS   180000         // our own stays this long after joining, for the page to say the address
#define CLOCK_VALID  1750000000

static const char *TAG = "net";

static esp_netif_t *s_sta_if, *s_ap_if;
static volatile net_sta_t s_sta;
static volatile bool s_ap, s_on, s_apply, s_rescue, s_wake, s_release, s_time_net, s_scanning, s_stay;
static volatile uint8_t s_reason;
static int64_t s_since_us;          // of the state of joining
static volatile int64_t s_used_us;
static int64_t s_up_us;
static int64_t s_open_us;           // our own network is still open for the first setup, since then; 0 no
static SemaphoreHandle_t s_scan_lock;

static const char *reason_text(uint8_t r)
{
    switch (r) {
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        return "Nie widać tej sieci. Urządzenie łączy się tylko w paśmie 2,4 GHz.";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_EXPIRE:
        return "Sieć nie przyjęła hasła.";
    }
    return "Nie udało się połączyć z tą siecią.";
}

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *e = data;
        if (s_sta == NET_STA_OFF || e->reason == WIFI_REASON_ASSOC_LEAVE) {
            return;
        }
        if (s_sta != NET_STA_FAILED) {
            s_reason = e->reason;               // what our own giving up brings says nothing
        }
        if (s_sta == NET_STA_UP) {
            s_sta = NET_STA_CONNECTING;
            s_since_us = esp_timer_get_time();
        }
        if (s_sta == NET_STA_CONNECTING && !s_scanning) {
            esp_wifi_connect();
        }
    }
}

static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == IP_EVENT_STA_GOT_IP) {
        s_sta = NET_STA_UP;
        s_up_us = esp_timer_get_time();
        ESP_LOGW(TAG, "joined, address " IPSTR, IP2STR(&((ip_event_got_ip_t *)data)->ip_info.ip));
    }
}

static void on_time(struct timeval *tv)
{
    s_time_net = true;
}

static void set_ap(bool on, bool open)
{
    if (on) {
        dev_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
        dev_cfg_get(c);
        wifi_config_t w = {.ap = {.channel = 6, .max_connection = 4, .beacon_interval = 100}};
        w.ap.ssid_len = (uint8_t)strlen(c->ap_ssid);
        memcpy(w.ap.ssid, c->ap_ssid, w.ap.ssid_len);
        const bool key = c->ap_pass[0] != '\0' && !open;
        if (key) {
            strlcpy((char *)w.ap.password, c->ap_pass, sizeof(w.ap.password));
        }
        // Phones that know WPA3 use it, the others WPA2. Both with AES only.
        w.ap.authmode = key ? WIFI_AUTH_WPA2_WPA3_PSK : WIFI_AUTH_OPEN;
        if (key) {
            w.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
            w.ap.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
        }
        free(c);
        esp_wifi_set_mode(s_sta == NET_STA_OFF ? WIFI_MODE_AP : WIFI_MODE_APSTA);
        esp_err_t err = esp_wifi_set_config(WIFI_IF_AP, &w);
        if (err != ESP_OK && key) {
            // WPA3 needs a task of its own, 6 kB of internal memory. Without it WPA2 has to do.
            ESP_LOGE(TAG, "own network without WPA3: %s", esp_err_to_name(err));
            w.ap.authmode = WIFI_AUTH_WPA2_PSK;
            err = esp_wifi_set_config(WIFI_IF_AP, &w);
        }
        memset(&w, 0, sizeof(w));
        if (err != ESP_OK) {
            // What is on the air now is not what the settings say, it may even be open: off with it, then again.
            ESP_LOGE(TAG, "own network: %s", esp_err_to_name(err));
            on = false;
            s_apply = true;
            esp_wifi_set_mode(WIFI_MODE_STA);
        }
    } else {
        esp_wifi_set_mode(WIFI_MODE_STA);
    }
    s_ap = on;
    esp_netif_ip_info_t ip;
    esp_netif_get_ip_info(s_ap_if, &ip);
    names_set_ap(on, ip.ip.addr);
}

static void join(void)
{
    dev_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    dev_cfg_get(c);
    wifi_config_t w = {.sta = {.scan_method = WIFI_ALL_CHANNEL_SCAN, .sort_method = WIFI_CONNECT_AP_BY_SIGNAL}};
    memcpy(w.sta.ssid, c->ssid, strlen(c->ssid));
    memcpy(w.sta.password, c->pass, strlen(c->pass) < 64 ? strlen(c->pass) : 64);
    w.sta.pmf_cfg.capable = true;
    esp_netif_set_hostname(s_sta_if, c->host);
    free(c);
    s_sta = NET_STA_CONNECTING;
    s_since_us = esp_timer_get_time();
    s_reason = 0;
    esp_wifi_set_config(WIFI_IF_STA, &w);
    esp_wifi_connect();
}

static int clients(void)
{
    wifi_sta_list_t l = {0};
    return s_ap && esp_wifi_ap_get_sta_list(&l) == ESP_OK ? l.num : 0;
}

// Brings Wi-Fi to what the settings say.
static void apply(bool first)
{
    dev_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    dev_cfg_get(c);
    const bool want = c->join && c->ssid[0] != '\0';
    free(c);
    s_sta = NET_STA_OFF;
    esp_wifi_disconnect();
    if (want) {
        s_sta = NET_STA_CONNECTING;
        // At start the known network is tried alone; from the page our own stays, to tell how it went.
        if (first) {
            set_ap(false, false);
        } else {
            // Another try with another network belongs to the same setup.
            s_open_us = (s_stay || s_open_us != 0) && clients() > 0 ? esp_timer_get_time() : 0;
            if (s_open_us != 0) {
                esp_wifi_set_mode(WIFI_MODE_APSTA);     // as it is: setting it again would throw everybody out
            } else {
                set_ap(true, false);
            }
        }
    } else {
        set_ap(true, false);
    }
    if (first) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_start());
        s_on = true;
    }
    s_stay = false;
    if (want) {
        join();
    }
}

static void wifi_stop(void)
{
    s_sta = NET_STA_OFF;
    esp_wifi_disconnect();
    esp_wifi_stop();
    s_on = false;
    s_ap = false;
    names_set_ap(false, 0);
}

// Switched off in the settings. Only while Bluetooth works: the device must never be out of reach.
static bool unwanted(void)
{
    dev_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    dev_cfg_get(c);
    const bool off = c->wifi_off;
    free(c);
    return off && ble_runs();
}

static void net_task(void *arg)
{
    bool kept_off = unwanted();
    if (kept_off) {
        ESP_LOGW(TAG, "Wi-Fi stays off, as set");
    } else {
        apply(true);
    }
    const esp_sntp_config_t sc = {
        .smooth_sync = false, .server_from_dhcp = false, .wait_for_sync = false, .start = true, .sync_cb = on_time,
        .renew_servers_after_new_IP = false, .ip_event_to_renew = IP_EVENT_STA_GOT_IP, .index_of_first_server = 0,
        .num_of_servers = 2, .servers = {"pool.ntp.org", "time.cloudflare.com"},
    };
    esp_netif_sntp_init(&sc);
    s_used_us = esp_timer_get_time();
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(300));
        const int64_t now = esp_timer_get_time();
        const int32_t state_ms = (int32_t)((now - s_since_us) / 1000);
        if (s_rescue) {
            s_rescue = false;
            s_wake = !s_on;
            ESP_LOGW(TAG, "own network opened with the button");
            dev_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
            dev_cfg_get(c);
            c->ap_pass[0] = '\0';
            c->pin[0] = '\0';
            c->join = false;
            c->wifi_off = false;
            dev_cfg_set(c);
            free(c);
            s_open_us = 0;
            s_stay = false;
            s_apply = s_on;
        }
        if (unwanted()) {
            if (s_on) {
                vTaskDelay(pdMS_TO_TICKS(700));     // the answer to the page goes out first
                ESP_LOGW(TAG, "Wi-Fi switched off in the settings");
                wifi_stop();
            }
            kept_off = true;
            s_wake = false;
            s_apply = false;
            continue;
        }
        if ((s_wake || kept_off || !ble_runs()) && !s_on) {     // asleep too, it comes back when Bluetooth goes
            apply(true);
            s_used_us = esp_timer_get_time();
            s_apply = false;
            s_wake = false;
            kept_off = false;
            continue;                           // state_ms is from before this attempt
        }
        kept_off = false;
        s_wake = false;
        if (!s_on) {
            continue;
        }
        if (s_apply) {
            s_apply = false;
            vTaskDelay(pdMS_TO_TICKS(700));     // the answer to the page goes out first
            apply(false);
            continue;
        }
        if (s_sta == NET_STA_CONNECTING && state_ms > TRY_MS) {
            s_sta = NET_STA_FAILED;
            s_since_us = now;
            esp_wifi_disconnect();
            ESP_LOGW(TAG, "not joined (reason %u)", s_reason);
            if (!s_ap) {
                set_ap(true, false);
            }
        } else if (s_sta == NET_STA_FAILED && state_ms > AGAIN_MS && clients() == 0) {
            join();                             // looking for it disturbs our own network: only when nobody is on it
        } else if (s_sta == NET_STA_UP && s_ap && (s_release || (now - s_up_us > RELEASE_MS * 1000LL && clients() == 0))) {
            s_release = false;
            vTaskDelay(pdMS_TO_TICKS(700));
            set_ap(false, false);
        }
        if (s_open_us != 0 && !s_ap) {
            s_open_us = 0;
        } else if (s_open_us != 0 && (now - s_open_us > RELEASE_MS * 1000LL || (now - s_open_us > TRY_MS * 1000LL && clients() == 0))) {
            ESP_LOGW(TAG, "own network takes its password");
            s_open_us = 0;
            set_ap(true, false);
        }
        dev_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
        dev_cfg_get(c);
        const int64_t sleep = c->setup_done ? c->sleep_min * 60000000LL : 0;
        free(c);
        if (clients() > 0) {
            s_used_us = now;
        }
        if (sleep > 0 && now - s_used_us > sleep && ble_runs()) {       // without Bluetooth it is the only way in
            ESP_LOGW(TAG, "nobody uses the page: Wi-Fi off until the button");
            wifi_stop();
        }
    }
}

void net_start(void)
{
    s_scan_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_if = esp_netif_create_default_wifi_sta();
    s_ap_if = esp_netif_create_default_wifi_ap();
    const wifi_init_config_t w = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&w));
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_ip, NULL);
    names_start();
    xTaskCreatePinnedToCore(net_task, "net", 4096, NULL, 4, NULL, 0);
}

void net_get(net_stat_t *out)
{
    memset(out, 0, sizeof(*out));
    dev_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    if (c != NULL) {
        dev_cfg_get(c);
        out->set = !c->wifi_off;
        free(c);
    }
    out->on = s_on;
    out->ap = s_ap;
    out->ap_clients = clients();
    out->sta = s_sta;
    out->time_net = s_time_net;
    if (s_sta == NET_STA_FAILED || (s_sta == NET_STA_CONNECTING && s_reason != 0)) {
        strlcpy(out->sta_error, reason_text(s_reason), sizeof(out->sta_error));
    }
    esp_netif_ip_info_t ip;
    if (s_sta == NET_STA_UP && esp_netif_get_ip_info(s_sta_if, &ip) == ESP_OK) {
        esp_ip4addr_ntoa(&ip.ip, out->sta_ip, sizeof(out->sta_ip));
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            out->rssi = ap.rssi;
        }
    }
    if (s_ap && esp_netif_get_ip_info(s_ap_if, &ip) == ESP_OK) {
        esp_ip4addr_ntoa(&ip.ip, out->ap_ip, sizeof(out->ap_ip));
    }
    uint8_t ch = 0;
    wifi_second_chan_t second;
    if (s_on && esp_wifi_get_channel(&ch, &second) == ESP_OK) {
        out->channel = ch;
    }
}

void net_apply(bool stay) { s_stay = stay; s_apply = true; }
void net_ap_release(void) { s_release = true; }
void net_touch(void) { s_used_us = esp_timer_get_time(); }
void net_wake(void) { s_wake = true; }
void net_rescue(void) { s_rescue = true; }

int net_scan(net_ap_t *out, int max)
{
    if (!s_on || xSemaphoreTake(s_scan_lock, 0) != pdTRUE) {
        return -1;
    }
    s_scanning = true;
    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_wifi_get_mode(&mode);
    if (mode == WIFI_MODE_AP) {
        esp_wifi_set_mode(WIFI_MODE_APSTA);     // scanning is the station's work
    }
    const bool trying = s_sta == NET_STA_CONNECTING;
    if (trying) {
        esp_wifi_disconnect();
    }
    const wifi_scan_config_t c = {.scan_type = WIFI_SCAN_TYPE_ACTIVE, .scan_time.active = {.min = 60, .max = 120}};
    int n = -1;
    if (esp_wifi_scan_start(&c, true) == ESP_OK) {
        uint16_t count = 40;
        wifi_ap_record_t *r = heap_caps_malloc(count * sizeof(*r), MALLOC_CAP_SPIRAM);
        n = 0;
        if (r != NULL && esp_wifi_scan_get_ap_records(&count, r) == ESP_OK) {
            for (int i = 0; i < count && n < max; i++) {
                bool known = r[i].ssid[0] == '\0';
                for (int k = 0; k < n && !known; k++) {
                    known = strcmp(out[k].ssid, (const char *)r[i].ssid) == 0;
                }
                if (!known) {
                    strlcpy(out[n].ssid, (const char *)r[i].ssid, sizeof(out[n].ssid));
                    out[n].rssi = r[i].rssi;
                    out[n++].open = r[i].authmode == WIFI_AUTH_OPEN;
                }
            }
        }
        free(r);
    }
    s_scanning = false;
    if (trying && s_sta == NET_STA_CONNECTING) {
        esp_wifi_connect();
    }
    xSemaphoreGive(s_scan_lock);
    return n;
}

void net_set_time(int64_t utc)
{
    const int64_t now = time(NULL);
    if (s_time_net || utc < CLOCK_VALID || (now > CLOCK_VALID && utc - now < 3 && now - utc < 3)) {
        return;
    }
    const struct timeval tv = {.tv_sec = (time_t)utc};
    settimeofday(&tv, NULL);
}
