#include "mesh_modem.h"

#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mesh_radio.h"

#define MODEM_PRIO  5
#define CENTRE_HZ   869525000
#define PERIOD_MS   4
#define BLOCK       256             // pairs per step of the front ends
#define ROUND       8               // steps before the lag is looked at again
#define GIVE_UP     (MESH_RING_PAIRS - 12288)   // this far behind, the samples are about to be overwritten
#define BIG         32768           // sample rings and the sums of slow profiles go to PSRAM

static const char *TAG = "mesh_modem";
static const BaseType_t CORE[MESH_NETS] = {[MESH_MT] = 1, [MESH_MC] = 0};

typedef struct {
    lora_fe_t *fe;
    lora_rx_t *rx;
    uint8_t rx_sf;                  // what rx has memory for
    uint32_t rx_ring;
    lr_lora_cfg_t cfg;
    lr_lora_cfg_t want;
    volatile bool change;
    volatile bool ready;
    volatile bool busy;             // a packet of this network is on the air
    int ratio;                      // stream samples per channel sample
    uint64_t base;                  // stream sample of the channel's sample 0
    mesh_net_t net;
} chan_t;

static chan_t s_chan[MESH_NETS];
static mesh_modem_cb s_cb;
// The decoder's tables are fast only in internal RAM; this much of it stays free for the others.
static volatile size_t s_reserve = 132000;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static EXT_RAM_BSS_ATTR mesh_modem_stat_t s_stat;

// The latest good packets, to find two that were on the air at the same time.
#define HEARD_KEEP 8
static EXT_RAM_BSS_ATTR struct {
    uint64_t from, to;              // stream samples
    uint8_t net;
} s_heard[HEARD_KEEP];
static unsigned s_heard_next;

static void *alloc(size_t bytes)
{
    const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    void *p = NULL;
    if (bytes < BIG && heap_caps_get_free_size(internal) > bytes + s_reserve) {
        p = heap_caps_aligned_alloc(64, bytes, internal);
    }
    return p != NULL ? p : heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM);
}

static void pair_check(const chan_t *c, uint64_t from, uint64_t to)
{
    bool pair = false;
    bool mixed = false;
    portENTER_CRITICAL(&s_lock);
    for (int i = 0; i < HEARD_KEEP; i++) {
        if (s_heard[i].to != 0 && from < s_heard[i].to && s_heard[i].from < to) {
            pair = true;
            mixed = mixed || s_heard[i].net != c->net;
        }
    }
    s_heard[s_heard_next % HEARD_KEEP].from = from;
    s_heard[s_heard_next % HEARD_KEEP].to = to;
    s_heard[s_heard_next++ % HEARD_KEEP].net = (uint8_t)c->net;
    if (pair) {
        s_stat.pairs++;
        s_stat.pairs_mixed += mixed;
        s_stat.pair_us = esp_timer_get_time();
    }
    portEXIT_CRITICAL(&s_lock);
}

static void on_packet(const lora_packet_t *p, void *ctx)
{
    const chan_t *c = ctx;
    const uint64_t from = c->base + p->start * (unsigned)c->ratio;
    const uint64_t to = c->base + p->end * (unsigned)c->ratio;
    if (p->crc_ok) {
        pair_check(c, from, to);
    }
    if (s_cb != NULL) {
        s_cb(c->net, p, mesh_radio_rssi(from, to));
    }
}

// Samples the decoder keeps: enough for the longest preamble it waits through.
static uint32_t ring_of(uint8_t sf)
{
    return sf <= 8 ? 1u << 14 : 1u << (6 + sf);
}

static void apply(chan_t *c, uint64_t at)
{
    portENTER_CRITICAL(&s_lock);
    c->cfg = c->want;
    c->change = false;
    portEXIT_CRITICAL(&s_lock);
    const lora_rx_cfg_t cfg = {
        .sf = c->cfg.sf,
        .bw_hz = c->cfg.bw_hz,
        .freq_hz = c->cfg.freq_hz,
        .sync_word = c->cfg.sync_word,
        .clock_ppm = (float)mesh_radio_crystal_ppb() / 1000.0f,
        .max_preamble = (uint16_t)(c->cfg.preamble + 16),
        .ring = ring_of(c->cfg.sf),
    };
    c->ready = false;
    if (cfg.sf == 0) {
        return;                     // the service has not set the profile yet
    }
    if (c->fe == NULL) {
        c->fe = alloc(sizeof(*c->fe));
    }
    // Another spreading factor gets a decoder of its own size, so a fast profile fits internal RAM.
    if (c->rx != NULL && (c->rx_sf != cfg.sf || c->rx_ring != cfg.ring)) {
        lora_rx_delete(c->rx, heap_caps_free);
        c->rx = NULL;
    }
    if (c->rx == NULL) {
        c->rx = lora_rx_new(&cfg, alloc, heap_caps_free);
        c->rx_sf = cfg.sf;
        c->rx_ring = cfg.ring;
    }
    if (c->rx == NULL || c->fe == NULL || !lora_fe_init(c->fe, MESH_IQ_RATE, (int32_t)c->cfg.freq_hz - CENTRE_HZ, c->cfg.bw_hz)) {
        ESP_LOGE(TAG, "no decoder for network %d", c->net);
        return;
    }
    lora_rx_config(c->rx, &cfg);
    c->ratio = (int)(MESH_IQ_RATE / (c->cfg.bw_hz * LORA_OS));
    c->base = at - lora_rx_position(c->rx) * (unsigned)c->ratio;
    c->ready = true;
}

static void modem_task(void *arg)
{
    chan_t *c = arg;
    int8_t *block = heap_caps_aligned_alloc(16, 2 * BLOCK, MALLOC_CAP_INTERNAL);
    lora_s16_t *out = heap_caps_aligned_alloc(16, LORA_FE_BLOCK * sizeof(*out), MALLOC_CAP_INTERNAL);
    uint64_t tail = mesh_radio_head();
    uint32_t epoch = mesh_radio_epoch();
    int64_t busy = 0;
    int64_t since = esp_timer_get_time();
    apply(c, tail);
    while (true) {
        uint64_t head;
        uint32_t e;
        mesh_radio_where(&head, &e);
        if (head - tail < ROUND * BLOCK && e == epoch) {
            vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));
            mesh_radio_where(&head, &e);
        }
        bool fresh = false;
        if (e != epoch) {
            epoch = e;
            tail = head;
            fresh = true;
            if (c->net == MESH_MT) {
                s_stat.resets++;
            }
        } else if (head - tail > GIVE_UP) {
            portENTER_CRITICAL(&s_lock);
            s_stat.skipped_ms += (uint32_t)((head - tail) * 1000 / MESH_IQ_RATE);
            portEXIT_CRITICAL(&s_lock);
            tail = head;
            fresh = true;
        }
        if (c->change) {
            // Making the tables of a slow profile takes longer than the ring holds: start at the end.
            apply(c, tail);
            mesh_radio_where(&head, &epoch);
            tail = head;
            fresh = true;
        }
        if (fresh && c->ready) {
            lora_rx_reset(c->rx);
            c->base = tail - lora_rx_position(c->rx) * (unsigned)c->ratio;
        }
        const uint32_t lag = (uint32_t)((head - tail) * 1000 / MESH_IQ_RATE);
        s_stat.lag_ms[c->net] = lag;
        s_stat.max_lag_ms[c->net] = lag > s_stat.max_lag_ms[c->net] ? lag : s_stat.max_lag_ms[c->net];
        const int64_t t0 = esp_timer_get_time();
        for (int i = 0; i < ROUND && tail + BLOCK <= head; i++) {
            size_t n = 0;
            const int8_t *iq = mesh_radio_samples(tail, &n);
            if (iq == NULL) {
                break;
            }
            n = n > BLOCK ? BLOCK : n & ~(size_t)15;
            if (n == 0) {
                break;
            }
            if (c->ready) {
                memcpy(block, iq, 2 * n);       // the vector code wants it aligned, and PSRAM is slow
                lora_rx_put(c->rx, out, lora_fe_run(c->fe, block, n, out));
                lora_rx_run(c->rx, on_packet, c);
            }
            tail += n;
        }
        c->busy = c->ready && lora_rx_busy(c->rx);
        const int64_t t1 = esp_timer_get_time();
        busy += t1 - t0;
        if (t1 - since > 2000000) {
            s_stat.load[c->net] = (float)busy / (float)(t1 - since);
            busy = 0;
            since = t1;
        }
    }
}

void mesh_modem_reserve(size_t bytes)
{
    s_reserve = bytes;
}

void mesh_modem_set(mesh_net_t net, const lr_lora_cfg_t *cfg)
{
    portENTER_CRITICAL(&s_lock);
    s_chan[net].want = *cfg;
    s_chan[net].change = true;
    portEXIT_CRITICAL(&s_lock);
}

void mesh_modem_get(mesh_net_t net, lr_lora_cfg_t *cfg)
{
    portENTER_CRITICAL(&s_lock);
    *cfg = s_chan[net].want;
    portEXIT_CRITICAL(&s_lock);
}

bool mesh_modem_busy(void)
{
    return s_chan[MESH_MT].busy || s_chan[MESH_MC].busy;
}

void mesh_modem_stat(mesh_modem_stat_t *out, bool reset_peaks)
{
    *out = s_stat;
    for (int i = 0; i < MESH_NETS; i++) {
        out->ready[i] = s_chan[i].ready;
        if (s_chan[i].ready) {
            out->rx[i] = *lora_rx_stat(s_chan[i].rx);
        }
        if (reset_peaks) {
            s_stat.max_lag_ms[i] = 0;
        }
    }
}

bool mesh_modem_start(mesh_modem_cb cb)
{
    s_cb = cb;
    for (int i = 0; i < MESH_NETS; i++) {
        s_chan[i].net = (mesh_net_t)i;
        if (xTaskCreatePinnedToCore(modem_task, i == MESH_MT ? "modem_mt" : "modem_mc", 5120, &s_chan[i], MODEM_PRIO, NULL,
                                    CORE[i]) != pdPASS) {
            ESP_LOGE(TAG, "no memory for a task");
            return false;
        }
    }
    return true;
}
