#include "mesh_modem.h"

#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mesh_radio.h"

#define MODEM_PRIO  5
#define CENTRE_HZ   869525000
#define PERIOD_MS   4
#define BLOCK       256             // pairs per step of the front ends
#define ROUND       8               // steps before the lag is looked at again
#define GIVE_UP     (MESH_RING_PAIRS - 12288)   // this far behind, the samples are about to be overwritten
#define START_MS    8000
#define SECOND_LATE 32000           // samples SECOND may be behind FRONT
#define SECOND_KEEP 12000           // internal RAM SECOND leaves on top of the others' share
#define SLOW_SF     10
#define BIG         16384           // sample rings and the sums of slow profiles go to PSRAM

static const char *TAG = "mesh_modem";

// Three tasks. FRONT turns the radio's stream into Meshtastic's channel, for both of its profiles, and
// decodes one; SECOND decodes the other. FRONT shares its core with the radio's own task, which needs
// 40 % of it: a slow profile (SLOW_SF and up) does not keep up there and goes to SECOND, also when it
// is the only one. MeshCore's task has its own front end.
enum { FRONT, MC, SECOND, TASKS };
static const BaseType_t CORE[TASKS] = {[FRONT] = 1, [MC] = 0, [SECOND] = 0};
static const char *const NAME[TASKS] = {"modem_mt", "modem_mc", "modem_mt2"};

typedef struct {
    int task;
    int id;                         // the receiver it decodes for (mesh_rx_t), -1 none
    int want_id;
    lora_fe_t *fe;
    lora_rx_t *rx;                  // NULL: no decoder
    uint8_t rx_sf;                  // what rx has memory for
    lr_lora_cfg_t cfg;
    lr_lora_cfg_t want;
    volatile bool change;
    volatile bool ready;            // of FRONT: the ring fills, with or without a decoder there
    volatile bool busy;             // a packet of this network is on the air
    int ratio;                      // stream samples per channel sample
    uint64_t base;                  // stream sample of the channel's sample 0
    int64_t busy_us;                // since `since`, for the load
    int64_t since;
} chan_t;

static chan_t s_chan[TASKS] = {[FRONT] = {.task = FRONT, .id = -1, .want_id = -1},
                               [MC] = {.task = MC, .id = -1, .want_id = -1},
                               [SECOND] = {.task = SECOND, .id = -1, .want_id = -1}};
static TaskHandle_t s_task[TASKS];
static lr_lora_cfg_t s_profile[MESH_RXS];       // as set by the service (s_lock)

// Meshtastic's channel after the front end. FRONT fills this ring, both decoders read it.
static struct {
    lora_s8_t *buf;
    volatile uint32_t size;         // samples, a power of two
    volatile uint32_t refused;      // a size there was no memory for
    uint64_t head;                  // written so far (s_lock)
    uint64_t base;                  // stream sample of sample 0 (s_lock)
    uint32_t gen;                   // goes up with every jump and every new ring (s_lock)
    SemaphoreHandle_t in_use;       // held by SECOND while it reads, by FRONT to change buf
} s_wide;
static mesh_modem_cb s_cb;
// The decoder's tables are fast only in internal RAM; this much of it stays free for the others.
static volatile size_t s_reserve = 132000;
static volatile bool s_yield;       // SECOND gives its memory back: FRONT needs another decoder
static volatile bool s_settled;     // Wi-Fi and the pages have what they need (mesh_modem_reserve)
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static EXT_RAM_BSS_ATTR mesh_modem_stat_t s_stat;

// The latest good packets, to find two that were on the air at the same time.
#define HEARD_KEEP 8
static EXT_RAM_BSS_ATTR struct {
    uint64_t from, to;              // stream samples
    uint8_t rx;
} s_heard[HEARD_KEEP];
static unsigned s_heard_next;

static void *alloc(size_t bytes)
{
    const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    void *p = NULL;
    const size_t keep = s_reserve + (xTaskGetCurrentTaskHandle() == s_task[SECOND] && s_chan[FRONT].want_id >= 0 ? SECOND_KEEP : 0);
    if (bytes < BIG && heap_caps_get_free_size(internal) > bytes + keep) {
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
            mixed = mixed || (s_heard[i].rx == MESH_RX_MC) != (c->id == MESH_RX_MC);
        }
    }
    s_heard[s_heard_next % HEARD_KEEP].from = from;
    s_heard[s_heard_next % HEARD_KEEP].to = to;
    s_heard[s_heard_next++ % HEARD_KEEP].rx = (uint8_t)c->id;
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
        s_cb((mesh_rx_t)c->id, c->cfg.sf, p, mesh_radio_rssi(from, to));
    }
}

// Samples the decoder keeps: enough for the longest preamble it waits through.
static uint32_t ring_of(uint8_t sf)
{
    return sf <= 8 ? 1u << 14 : 1u << (6 + sf);
}

// What the ring has to hold for both decoders; SECOND may also be SECOND_LATE behind.
static uint32_t wide_need(void)
{
    const uint8_t second = s_chan[SECOND].want.sf;
    uint32_t need = ring_of(s_chan[FRONT].want.sf);
    while (second != 0 && need < lora_rx_depth(second) + SECOND_LATE) {
        need *= 2;
    }
    return need;
}

// Makes the ring longer when it has to be. It never gets shorter: after a while the PSRAM has no free
// piece of this size any more. Short of memory the old length comes back. True when it is another ring now.
static bool wide_ring(void)
{
    const uint32_t need = wide_need();
    if (need <= s_wide.size || need == s_wide.refused) {
        return false;
    }
    xSemaphoreTake(s_wide.in_use, portMAX_DELAY);
    heap_caps_free(s_wide.buf);
    uint32_t size = need;
    s_wide.buf = heap_caps_aligned_alloc(64, size * sizeof(*s_wide.buf), MALLOC_CAP_SPIRAM);
    s_wide.refused = 0;
    if (s_wide.buf == NULL && s_wide.size != 0) {
        ESP_LOGE(TAG, "no memory for %u samples", (unsigned)need);
        s_wide.refused = need;
        size = s_wide.size;
        s_wide.buf = heap_caps_aligned_alloc(64, size * sizeof(*s_wide.buf), MALLOC_CAP_SPIRAM);
    }
    s_wide.size = s_wide.buf != NULL ? size : 0;
    portENTER_CRITICAL(&s_lock);
    s_wide.gen++;
    portEXIT_CRITICAL(&s_lock);
    xSemaphoreGive(s_wide.in_use);
    return true;
}

// The front end's output goes to the ring of both profiles.
static void wide_put(const lora_s16_t *v, size_t n)
{
    lora_ring_put(s_wide.buf, s_wide.size, s_wide.head, v, n);
    portENTER_CRITICAL(&s_lock);
    s_wide.head += n;
    portEXIT_CRITICAL(&s_lock);
}

// Samples were lost or the ring is new: it goes on with stream sample `at`.
static void wide_jump(chan_t *c, uint64_t at)
{
    if (c->rx != NULL) {
        lora_rx_share(c->rx, s_wide.buf, s_wide.size);
        lora_rx_take(c->rx, s_wide.head);
        lora_rx_reset(c->rx);
    }
    c->base = at - s_wide.head;
    portENTER_CRITICAL(&s_lock);
    s_wide.base = c->base;
    s_wide.gen++;
    portEXIT_CRITICAL(&s_lock);
}

static bool front_end(chan_t *c, const lr_lora_cfg_t *channel)
{
    if (channel->sf == 0) {
        return false;               // the service has not set the profiles yet
    }
    if (c->fe == NULL) {
        c->fe = alloc(sizeof(*c->fe));
    }
    if (c->fe == NULL || !lora_fe_init(c->fe, MESH_IQ_RATE, (int32_t)channel->freq_hz - CENTRE_HZ, channel->bw_hz)) {
        ESP_LOGE(TAG, "no front end for %s", NAME[c->task]);
        return false;
    }
    c->ratio = (int)(MESH_IQ_RATE / (channel->bw_hz * LORA_OS));
    return true;
}

static void apply(chan_t *c, uint64_t at)
{
    portENTER_CRITICAL(&s_lock);
    c->cfg = c->want;
    c->id = c->want_id;
    c->change = false;
    const lr_lora_cfg_t channel = s_profile[c->task == MC ? MESH_RX_MC : MESH_RX_MT];       // both profiles use one
    portEXIT_CRITICAL(&s_lock);
    const lora_rx_cfg_t cfg = {
        .sf = c->cfg.sf,
        .bw_hz = c->cfg.bw_hz,
        .freq_hz = c->cfg.freq_hz,
        .sync_word = c->cfg.sync_word,
        .clock_ppm = (float)mesh_radio_crystal_ppb() / 1000.0f,
        .max_preamble = (uint16_t)(c->cfg.preamble + 16),
        .ring = ring_of(c->cfg.sf),
        .shared = c->task != MC,
    };
    c->ready = false;
    // Without a long enough ring SECOND stays off: its tables would be taken for nothing.
    const bool want = cfg.sf != 0 && !(c->task == SECOND && s_wide.size < lora_rx_depth(cfg.sf) + SECOND_LATE);
    // Another spreading factor gets a decoder of its own size, so a fast profile fits internal RAM.
    if (c->rx != NULL && (!want || c->rx_sf != cfg.sf)) {
        lora_rx_delete(c->rx, heap_caps_free);
        c->rx = NULL;
    }
    c->ratio = 1;
    if (c->task != SECOND && !front_end(c, &channel)) {
        return;
    }
    if (want && c->rx == NULL) {
        c->rx = lora_rx_new(&cfg, alloc, heap_caps_free);
        c->rx_sf = cfg.sf;
        if (c->rx == NULL) {
            ESP_LOGE(TAG, "no decoder for receiver %d", c->id);
        }
    }
    if (c->rx != NULL) {
        lora_rx_config(c->rx, &cfg);
    }
    if (c->task == FRONT) {
        c->ready = s_wide.buf != NULL;
        if (c->ready) {
            wide_jump(c, at);
        }
    } else {
        c->ready = c->rx != NULL;
        if (c->ready && c->task == MC) {
            c->base = at - lora_rx_position(c->rx) * (unsigned)c->ratio;
        }
    }
}

static void load_now(chan_t *c, int64_t busy_us)
{
    c->busy_us += busy_us;
    const int64_t now = esp_timer_get_time();
    if (now - c->since > 2000000) {
        if (c->id >= 0) {
            s_stat.load[c->id] = (float)c->busy_us / (float)(now - c->since);
        }
        c->busy_us = 0;
        c->since = now;
    }
}

static void lag_now(const chan_t *c, uint32_t ms)
{
    if (c->id >= 0) {
        s_stat.lag_ms[c->id] = ms;
        s_stat.max_lag_ms[c->id] = ms > s_stat.max_lag_ms[c->id] ? ms : s_stat.max_lag_ms[c->id];
    }
}

static void decode(chan_t *c)
{
    lora_rx_run(c->rx, on_packet, c);
    c->busy = lora_rx_busy(c->rx);
    s_stat.rx[c->id] = *lora_rx_stat(c->rx);
}

static void skipped(uint64_t pairs)
{
    portENTER_CRITICAL(&s_lock);
    s_stat.skipped_ms += (uint32_t)(pairs * 1000 / MESH_IQ_RATE);
    portEXIT_CRITICAL(&s_lock);
}

// Reads what FRONT left in the ring.
static void second_task(void *arg)
{
    chan_t *c = arg;
    uint32_t gen = 0;
    if (s_chan[FRONT].want_id >= 0) {
        // The fast memory goes to the first decoder and to MeshCore; this one takes what they leave.
        // Wi-Fi uses much more of it while it starts than afterwards.
        while (!s_settled || !s_chan[FRONT].ready || !s_chan[MC].ready) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        vTaskDelay(pdMS_TO_TICKS(START_MS));
    }
    while (true) {
        if (s_yield || (c->change && s_chan[FRONT].change)) {
            c->ready = false;
            lora_rx_delete(c->rx, heap_caps_free);
            c->rx = NULL;
            while (s_yield || s_chan[FRONT].change) {
                vTaskDelay(pdMS_TO_TICKS(5));
            }
            c->change = true;
        }
        if (c->change) {
            // The ring needs the largest piece of memory: it goes first.
            for (int i = 0; i < 40 && s_wide.size < wide_need() && s_wide.refused != wide_need(); i++) {
                vTaskDelay(pdMS_TO_TICKS(50));
            }
            apply(c, 0);
            gen = 0;
        }
        if (!c->ready) {
            c->busy = false;
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        bool more = false;
        xSemaphoreTake(s_wide.in_use, portMAX_DELAY);
        portENTER_CRITICAL(&s_lock);
        const uint64_t head = s_wide.head;
        const uint64_t base = s_wide.base;
        const uint32_t now_gen = s_wide.gen;
        portEXIT_CRITICAL(&s_lock);
        if (s_wide.buf != NULL) {
            uint64_t at = lora_rx_position(c->rx);
            const bool late = now_gen == gen && head - at > s_wide.size - lora_rx_depth(c->cfg.sf);
            if (late) {
                skipped(head - at);
            }
            if (now_gen != gen || late) {
                lora_rx_share(c->rx, s_wide.buf, s_wide.size);
                lora_rx_take(c->rx, head);
                lora_rx_reset(c->rx);
                c->base = base;
                gen = now_gen;
                at = head;
            }
            lag_now(c, (uint32_t)((head - at) * 1000 / MESH_IQ_RATE));
            if (head - at >= ROUND * BLOCK) {
                const int64_t t0 = esp_timer_get_time();
                lora_rx_take(c->rx, at + ROUND * BLOCK);
                decode(c);
                more = head - at >= 2 * ROUND * BLOCK;
                load_now(c, esp_timer_get_time() - t0);
            }
        }
        xSemaphoreGive(s_wide.in_use);
        if (!more) {
            vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));
        }
    }
}

// FRONT and MC: the radio's stream through a front end.
static void modem_task(void *arg)
{
    chan_t *c = arg;
    const bool front = c->task == FRONT;
    int8_t *block = heap_caps_aligned_alloc(16, 2 * BLOCK, MALLOC_CAP_INTERNAL);
    lora_s16_t *out = heap_caps_aligned_alloc(16, LORA_FE_BLOCK * sizeof(*out), MALLOC_CAP_INTERNAL);
    uint64_t tail = mesh_radio_head();
    uint32_t epoch = mesh_radio_epoch();
    c->since = esp_timer_get_time();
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
            if (front) {
                s_stat.resets++;
            }
        } else if (head - tail > GIVE_UP) {
            skipped(head - tail);
            tail = head;
            fresh = true;
        }
        if (front) {
            fresh = wide_ring() || fresh;
        }
        if (c->change) {
            // Making the tables of a slow profile takes longer than the ring holds: start at the end.
            // FRONT's comes first: it has the busier core, so the fast memory has to be free for it.
            if (front) {
                s_yield = c->want.sf != 0 && (c->rx == NULL || c->rx_sf != c->want.sf);
                for (int i = 0; i < 100 && s_yield && s_chan[SECOND].rx != NULL; i++) {
                    vTaskDelay(pdMS_TO_TICKS(5));
                }
            }
            apply(c, tail);
            if (front) {
                s_yield = false;
            }
            mesh_radio_where(&head, &epoch);
            tail = head;
            fresh = true;
        }
        if (fresh && c->ready && front) {
            wide_jump(c, tail);
        } else if (fresh && c->ready) {
            lora_rx_reset(c->rx);
            c->base = tail - lora_rx_position(c->rx) * (unsigned)c->ratio;
        }
        lag_now(c, (uint32_t)((head - tail) * 1000 / MESH_IQ_RATE));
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
                const size_t k = lora_fe_run(c->fe, block, n, out);
                if (front) {
                    wide_put(out, k);
                }
                if (front && c->rx != NULL) {
                    lora_rx_take(c->rx, s_wide.head);
                } else if (!front) {
                    lora_rx_put(c->rx, out, k);
                }
                if (c->rx != NULL) {
                    decode(c);
                }
            }
            tail += n;
        }
        c->busy = c->busy && c->ready && c->rx != NULL;
        load_now(c, esp_timer_get_time() - t0);
    }
}

void mesh_modem_reserve(size_t bytes)
{
    s_reserve = bytes;
    s_settled = true;
}

static bool start(int task)
{
    if (xTaskCreatePinnedToCore(task == SECOND ? second_task : modem_task, NAME[task], 5120, &s_chan[task], MODEM_PRIO, &s_task[task],
                                CORE[task]) != pdPASS) {
        s_task[task] = NULL;
        ESP_LOGE(TAG, "no memory for a task");
        return false;
    }
    return true;
}

// Receiver rx (-1 none) is decoded by this task from now on. Under s_lock.
static void assign(int task, int rx)
{
    static const lr_lora_cfg_t none;
    chan_t *c = &s_chan[task];
    const lr_lora_cfg_t *cfg = rx >= 0 ? &s_profile[rx] : &none;
    c->change = c->change || c->want_id != rx || memcmp(&c->want, cfg, sizeof(*cfg)) != 0;
    c->want = *cfg;
    c->want_id = rx;
}

void mesh_modem_set(mesh_rx_t rx, const lr_lora_cfg_t *cfg)
{
    portENTER_CRITICAL(&s_lock);
    s_profile[rx] = *cfg;
    if (rx == MESH_RX_MC) {
        assign(MC, MESH_RX_MC);
    } else {
        const bool both = s_profile[MESH_RX_MT].sf != 0 && s_profile[MESH_RX_MT2].sf != 0;
        const int slow = s_profile[MESH_RX_MT2].sf > s_profile[MESH_RX_MT].sf ? MESH_RX_MT2 : MESH_RX_MT;
        const bool apart = both || s_profile[slow].sf >= SLOW_SF;
        const bool idle = s_chan[FRONT].want_id < 0 && !s_chan[FRONT].change;
        assign(FRONT, both ? (slow == MESH_RX_MT ? MESH_RX_MT2 : MESH_RX_MT) : apart ? -1 : slow);
        assign(SECOND, apart ? slow : -1);
        s_chan[FRONT].change = s_chan[FRONT].change || (idle && !s_chan[FRONT].ready);      // its front end is needed all the same
        s_stat.load[MESH_RX_MT2] = 0;
        s_stat.lag_ms[MESH_RX_MT2] = 0;
    }
    portEXIT_CRITICAL(&s_lock);
    // This task takes internal RAM, so it exists only once it has something to do.
    if (s_chan[SECOND].want_id >= 0 && s_task[SECOND] == NULL) {
        start(SECOND);
    }
}

void mesh_modem_get(mesh_rx_t rx, lr_lora_cfg_t *cfg)
{
    portENTER_CRITICAL(&s_lock);
    *cfg = s_profile[rx];
    portEXIT_CRITICAL(&s_lock);
}

bool mesh_modem_busy(void)
{
    return s_chan[FRONT].busy || s_chan[MC].busy || s_chan[SECOND].busy;
}

void mesh_modem_stat(mesh_modem_stat_t *out, bool reset_peaks)
{
    *out = s_stat;
    for (int i = 0; i < MESH_RXS; i++) {
        out->ready[i] = false;
        for (int k = 0; k < TASKS; k++) {
            out->ready[i] = out->ready[i] || (s_chan[k].id == i && s_chan[k].ready && s_chan[k].rx != NULL);
        }
        if (reset_peaks) {
            s_stat.max_lag_ms[i] = 0;
        }
    }
}

bool mesh_modem_start(mesh_modem_cb cb)
{
    s_cb = cb;
    s_wide.in_use = xSemaphoreCreateMutex();
    if (s_wide.in_use == NULL) {
        return false;
    }
    return start(FRONT) && start(MC);
}
