// Settings of the device itself (those of the two networks are in mesh_svc.h).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t format;
    bool setup_done;            // the first-run assistant was finished
    bool join;                  // connect to the Wi-Fi network below; otherwise only our own
    char ssid[33];
    char pass[65];
    char ap_ssid[33];           // our own network
    char ap_pass[65];           // "" = open: before the first setup and after BOOT was held
    char host[25];              // <host>.local
    char country[3];            // "PL"; "" = not chosen: nothing is transmitted
    char pin[17];               // of the page, "" = none
    uint8_t salt[16];
    bool has_pos;
    double lat;
    double lon;
    uint16_t sleep_min;         // Wi-Fi off after this long without use, 0 = never
    bool tiles;                 // the map takes its pictures from the internet
    bool nerd;                  // what the page starts with on a new phone
    uint8_t spare[4];
    // Since 2026-12-16. Settings stored before end here: the rest starts as zero (dev_cfg.c).
    uint32_t pos_time;          // UTC of a position that came from a phone, 0: typed in
    bool gps;                   // the position comes from a phone
    uint8_t share_bits;         // how exactly it goes out, as Meshtastic counts: 32 exact, 0 as 16
    uint16_t share_min;         // Meshtastic: sent by itself this often, up to 2880 (48 h), 0 = never
    char lang[3];               // of the page, "" = that of the country
    bool bt_off;                // no Bluetooth for the phone app
    bool wifi_off;              // no Wi-Fi, so no page; never together with bt_off
} dev_cfg_t;

// Needs mesh_store_init() and NVS.
void dev_cfg_load(void);
void dev_cfg_get(dev_cfg_t *out);
bool dev_cfg_set(const dev_cfg_t *cfg);
// Whether a new password of our own network is strong enough: 12 to 63 characters, among them a small and a
// capital letter, a digit and a special character, all of them ASCII. One set earlier stays in use.
#define DEV_PASS_MIN 12
#define DEV_PASS_MAX 63
bool dev_pass_ok(const char *pass);
bool dev_lang_ok(const char *lang);             // the page has it
// The language of the page: the chosen one or that of the country; "" when neither is set yet.
const char *dev_lang(const dev_cfg_t *cfg);

// A position from a phone whose page is open. Kept in RAM; flash gets it when it moved far enough,
// so that a phone in a car does not wear it out.
typedef struct {
    bool valid;                 // one came since the start
    double lat;
    double lon;
    float acc_m;
    int64_t at_us;              // esp_timer
} dev_gps_t;
void dev_gps_put(double lat, double lon, float acc_m);
void dev_gps_get(dev_gps_t *out);
