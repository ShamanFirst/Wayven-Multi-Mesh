#include "dev_cfg.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mesh_store.h"
#include "mesh_svc.h"

#define FORMAT 1
#define GPS_FRESH_US  (30 * 60 * 1000000LL)     // an older position of a phone does not go out by itself
#define GPS_KEEP_US   (10 * 60 * 1000000LL)     // flash gets a new one at most this often
#define GPS_KEEP_M    150.0
#define SHARE_BITS    16

_Static_assert(offsetof(dev_cfg_t, pos_time) == offsetof(dev_cfg_t, spare) + 4, "older settings are a prefix");

static dev_cfg_t s_cfg;
static SemaphoreHandle_t s_lock;
static dev_gps_t s_gps;
static int64_t s_kept_us;

static void defaults(dev_cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    c->format = FORMAT;
    snprintf(c->ap_ssid, sizeof(c->ap_ssid), "Wayven Multi Mesh %02X%02X", mac[4], mac[5]);
    strlcpy(c->host, "multimesh", sizeof(c->host));
    esp_fill_random(c->salt, sizeof(c->salt));
    c->tiles = false;   // A new installation contacts the map provider only after opt-in.
}

void dev_cfg_load(void)
{
    s_lock = xSemaphoreCreateMutex();
    // A device without settings is new only when it has no identity either.
    const bool fresh = mesh_store_missing("dev") && mesh_store_missing("idt");
    size_t n = 0;
    for (int i = 0; i < 3 && n == 0 && !fresh; i++) {
        vTaskDelay(pdMS_TO_TICKS(i * 50));
        n = mesh_store_read("dev", &s_cfg, sizeof(s_cfg));
    }
    if (n >= offsetof(dev_cfg_t, pos_time) && s_cfg.format == FORMAT) {
        memset((uint8_t *)&s_cfg + n, 0, sizeof(s_cfg) - n);
        s_cfg.wifi_off = s_cfg.wifi_off && !s_cfg.bt_off;      // one way in always stays
        return;
    }
    defaults(&s_cfg);
    if (fresh) {
        mesh_store_write("dev", &s_cfg, sizeof(s_cfg));
        return;
    }
    // There were settings and they cannot be read. The defaults have no PIN: a fault must not open the device
    // to everybody. So nobody gets in until a restart reads them or the owner holds BOOT (net_rescue), and
    // until then nothing is written over them.
    ESP_LOGE("dev_cfg", "the settings cannot be read (%u bytes): closed until BOOT is held", (unsigned)n);
    s_cfg.setup_done = true;
    for (size_t i = 0; i < sizeof(s_cfg.pin) - 1; i++) {
        s_cfg.pin[i] = (char)('!' + esp_random() % 94);
    }
}

void dev_cfg_get(dev_cfg_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_cfg;
    xSemaphoreGive(s_lock);
}

bool dev_cfg_set(const dev_cfg_t *cfg)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_cfg = *cfg;
    xSemaphoreGive(s_lock);
    return mesh_store_write("dev", cfg, sizeof(*cfg));
}

bool dev_pass_ok(const char *pass)
{
    bool small = false;
    bool capital = false;
    bool digit = false;
    bool special = false;
    size_t n = 0;
    for (; pass[n] != '\0'; n++) {
        const char c = pass[n];
        if (c < ' ' || c > '~') {
            return false;                       // phones do not agree on how to send other letters
        }
        small = small || (c >= 'a' && c <= 'z');
        capital = capital || (c >= 'A' && c <= 'Z');
        digit = digit || (c >= '0' && c <= '9');
        special = special || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ');
    }
    return n >= DEV_PASS_MIN && n <= DEV_PASS_MAX && small && capital && digit && special;
}

bool dev_lang_ok(const char *lang)
{
    static const char *const have[] = {"pl", "en", "de", "el", "es", "fr", "it", "nl", "ru"};
    for (size_t i = 0; i < sizeof(have) / sizeof(have[0]); i++) {
        if (strcmp(lang, have[i]) == 0) {
            return true;
        }
    }
    return false;
}

const char *dev_lang(const dev_cfg_t *cfg)
{
    static const struct {
        char country[3];
        char lang[3];
    } of[] = {{"PL", "pl"}, {"DE", "de"}, {"AT", "de"}, {"CH", "de"}, {"LI", "de"}, {"GR", "el"}, {"CY", "el"}, {"ES", "es"},
              {"FR", "fr"}, {"LU", "fr"}, {"IT", "it"}, {"NL", "nl"}, {"BE", "nl"}};
    if (dev_lang_ok(cfg->lang)) {
        return cfg->lang;
    }
    if (cfg->country[0] == '\0') {
        return "";
    }
    for (size_t i = 0; i < sizeof(of) / sizeof(of[0]); i++) {
        if (strcmp(cfg->country, of[i].country) == 0) {
            return of[i].lang;
        }
    }
    return "en";
}

const char *mesh_host_country(void)
{
    return s_cfg.country;
}

bool mesh_host_position(double *lat, double *lon)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool live = s_cfg.gps && s_gps.valid;
    *lat = live ? s_gps.lat : s_cfg.lat;
    *lon = live ? s_gps.lon : s_cfg.lon;
    const bool has = live || s_cfg.has_pos;
    xSemaphoreGive(s_lock);
    return has;
}

bool mesh_host_position_typed(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool typed = s_cfg.has_pos && !s_cfg.gps && s_cfg.pos_time == 0;
    xSemaphoreGive(s_lock);
    return typed;
}

int mesh_host_precision(void)
{
    return s_cfg.share_bits != 0 ? s_cfg.share_bits : SHARE_BITS;
}

int mesh_host_share_min(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool known = s_cfg.gps ? s_gps.valid && esp_timer_get_time() - s_gps.at_us < GPS_FRESH_US : s_cfg.has_pos;
    const int every = known ? s_cfg.share_min : 0;
    xSemaphoreGive(s_lock);
    return every;
}

static double metres(double lat1, double lon1, double lat2, double lon2)
{
    const double y = (lat2 - lat1) * 111320.0;
    const double x = (lon2 - lon1) * 111320.0 * cos(lat1 * M_PI / 180.0);
    return sqrt(x * x + y * y);
}

void dev_gps_put(double lat, double lon, float acc_m)
{
    const int64_t now = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_gps = (dev_gps_t){.valid = true, .lat = lat, .lon = lon, .acc_m = acc_m, .at_us = now};
    const bool keep = !s_cfg.has_pos || ((s_kept_us == 0 || now - s_kept_us > GPS_KEEP_US) && metres(s_cfg.lat, s_cfg.lon, lat, lon) > GPS_KEEP_M);
    dev_cfg_t c;
    if (keep) {
        s_kept_us = now;
        s_cfg.has_pos = true;
        s_cfg.lat = lat;
        s_cfg.lon = lon;
        const time_t t = time(NULL);
        s_cfg.pos_time = t > 1750000000 ? (uint32_t)t : 1;
        c = s_cfg;
    }
    xSemaphoreGive(s_lock);
    if (keep) {
        mesh_store_write("dev", &c, sizeof(c));
    }
}

void dev_gps_get(dev_gps_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_gps;
    xSemaphoreGive(s_lock);
}
