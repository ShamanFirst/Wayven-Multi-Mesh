#include "mesh_scan.h"

#include <math.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mesh_plan.h"
#include "mt_proto.h"

#define SECOND_US 1000000LL
#define ROUND_US  (32 * SECOND_US)
#define EXTRA_US  (10 * SECOND_US)      // a round waits this long for the end of a packet
#define HOLD_US   (90 * SECOND_US)
#define CHANS     16

static const char *TAG = "mesh_scan";

static const uint16_t ROUNDS[] = {
    MESH_SCAN_ROUND_1,
    MESH_SCAN_ROUND_2,
    MESH_SCAN_ROUND_3,
    MESH_SCAN_ROUND_4,
    MESH_SCAN_ROUND_5,
};
#define ROUNDS_N ((int)(sizeof(ROUNDS) / sizeof(ROUNDS[0])))

typedef struct {
    int64_t listened_us;
    int64_t last_us;
    uint32_t id[MESH_SCAN_NODES];
    bool direct[MESH_SCAN_NODES];
    uint8_t hash[CHANS];
    mesh_scan_row_t r;
} row_t;

static SemaphoreHandle_t s_lock;
static EXT_RAM_BSS_ATTR row_t s_row[MESH_SCAN_ROWS];
static bool s_on;
static bool s_applied;              // the modem has the round's profiles
static int s_round;
static int64_t s_from, s_until, s_round_end, s_hold, s_tick;

bool mesh_scan_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    return s_lock != NULL;
}

static void end(int64_t now)
{
    s_on = false;
    s_applied = false;
    s_until = now;
    mesh_modem_scan(NULL, 0);
}

void mesh_scan_start(int minutes)
{
    const int64_t now = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (minutes > 0) {
        memset(s_row, 0, sizeof(s_row));
        s_from = s_tick = now;
        s_until = now + minutes * 60 * SECOND_US;
        s_round = -1;
        s_round_end = 0;
        s_hold = 0;
        s_applied = false;
        s_on = true;
    } else if (s_on) {
        end(now);
    }
    xSemaphoreGive(s_lock);
}

bool mesh_scan_on(void)
{
    return s_on;
}

void mesh_scan_hold(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_hold = esp_timer_get_time() + HOLD_US;
    xSemaphoreGive(s_lock);
}

static void begin_round(int64_t now)
{
    lr_lora_cfg_t cfg[MESH_PRESETS];
    int n = 0;
    for (int i = 0; i < MESH_PRESETS; i++) {
        if (ROUNDS[s_round] >> i & 1) {
            mesh_svc_preset(i, &cfg[n++]);
        }
    }
    if (!mesh_modem_scan(cfg, n)) {
        ESP_LOGE(TAG, "round %d does not fit", s_round);
    }
    s_applied = true;
    s_round_end = now + ROUND_US;
}

void mesh_scan_tick(void)
{
    if (!s_on) {
        return;
    }
    const int64_t now = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < MESH_SCAN_ROWS && s_on; i++) {
        lr_lora_cfg_t cfg;
        mesh_svc_preset(i < MESH_PRESETS ? i : 0, &cfg);
        // Only what a decoder really hears counts: one there was no memory for shows no time.
        s_row[i].r.now = i == MESH_PRESETS || (s_applied && mesh_modem_hears(&cfg));
        s_row[i].listened_us += s_row[i].r.now ? now - s_tick : 0;
    }
    s_tick = now;
    if (!s_on) {
        // Ended from the page while this waited.
    } else if (now >= s_until) {
        end(now);
    } else if (now < s_hold) {
        if (s_applied) {
            mesh_modem_scan(NULL, 0);
            s_applied = false;
        }
    } else if (!s_applied && s_round >= 0) {
        begin_round(now);           // the one that was interrupted
    } else if (s_round < 0 || (now >= s_round_end && (!mesh_modem_busy() || now >= s_round_end + EXTRA_US))) {
        s_round = (s_round + 1) % ROUNDS_N;
        begin_round(now);
    }
    xSemaphoreGive(s_lock);
}

// Who sent it and on which channel.
static void look_inside(int preset, row_t *t, const lora_packet_t *p)
{
    mt_header_t h;
    if (!mt_parse_header(p->data, p->len, &h)) {
        return;
    }
    const bool direct = h.hop_start == h.hop_limit;
    int i = 0;
    while (i < t->r.nodes && t->id[i] != h.from) {
        i++;
    }
    if (i < MESH_SCAN_NODES) {
        t->r.direct += direct && !(i < t->r.nodes && t->direct[i]);
        t->direct[i] = direct || (i < t->r.nodes && t->direct[i]);
        t->r.nodes += i == t->r.nodes;
        t->id[i] = h.from;
    }
    // The public channel: no name, and the key that everybody has.
    static const uint8_t KEY[1] = {1};
    uint8_t key[32];
    const size_t n = mt_expand_key(KEY, 1, key);
    if (h.channel == mt_channel_hash(mesh_svc_preset(preset, NULL), key, n)) {
        static EXT_RAM_BSS_ATTR uint8_t body[256];
        mt_data_t d;
        memcpy(body, h.body, h.body_len);
        if (mt_channel_crypt(key, n, h.from, h.id, body, h.body_len) && mt_parse_data(body, h.body_len, &d)) {
            t->r.open++;
            return;
        }
    }
    if (h.channel != 0) {               // 0: private messages with the receiver's key
        i = 0;
        while (i < t->r.chans && t->hash[i] != h.channel) {
            i++;
        }
        if (i == t->r.chans && i < CHANS) {
            t->hash[i] = h.channel;
            t->r.chans++;
        }
    }
}

void mesh_scan_packet(const lr_lora_cfg_t *cfg, const lora_packet_t *p, float rssi, uint32_t air_ms)
{
    if (!s_on) {
        return;
    }
    const int preset = mesh_svc_preset_of(cfg);
    row_t *t = &s_row[preset >= 0 ? preset : MESH_PRESETS];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    t->r.air_ms += air_ms;
    if (p->crc_ok) {
        const int8_t snr = (int8_t)lroundf(p->snr_db);
        if (t->r.packets == 0 || snr > t->r.snr || (snr == t->r.snr && (int16_t)rssi > t->r.rssi)) {
            t->r.snr = snr;
            t->r.rssi = (int16_t)rssi;
        }
        t->r.packets++;
        t->last_us = esp_timer_get_time();
        if (preset >= 0) {
            look_inside(preset, t, p);
        }
    } else {
        t->r.bad++;
    }
    xSemaphoreGive(s_lock);
}

void mesh_scan_get(mesh_scan_t *out)
{
    memset(out, 0, sizeof(*out));
    const int64_t now = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    out->on = s_on;
    out->held = s_on && now < s_hold;
    out->run_s = (uint32_t)(((s_on ? now : s_until) - s_from) / SECOND_US);
    out->left_s = s_on && s_until > now ? (uint32_t)((s_until - now) / SECOND_US) : 0;
    for (int i = 0; i < MESH_SCAN_ROWS; i++) {
        out->row[i] = s_row[i].r;
        out->row[i].now = s_on && s_row[i].r.now;
        out->row[i].listened_s = (uint32_t)(s_row[i].listened_us / SECOND_US);
        out->row[i].last_s = s_row[i].r.packets != 0 ? (int32_t)((now - s_row[i].last_us) / SECOND_US) : -1;
    }
    xSemaphoreGive(s_lock);
}
