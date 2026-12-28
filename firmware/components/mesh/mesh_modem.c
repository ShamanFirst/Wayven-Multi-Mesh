#include "mesh_modem.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lora_limit.h"
#include "mesh_plan.h"
#include "mesh_radio.h"

#define MODEM_PRIO  5
#define CENTRE_HZ   869525000
#define PERIOD_MS   4
#define BLOCK       256             // pairs per step of the front ends
#define ROUND       8               // steps before the lag is looked at again
#define GIVE_UP     (MESH_RING_PAIRS - 12288)   // this far behind, the samples are about to be overwritten
#define START_MS    8000
#define WORK_US     50000           // SECOND works at most this long without a pause for the pages
#define SECOND_KEEP 12000           // internal RAM SECOND leaves on top of the others' share
#define BIG         16384           // sample rings and the sums of slow profiles go to PSRAM

static const char *TAG = "mesh_modem";

// Three tasks. FRONT and SECOND receive Meshtastic as mesh_plan.c shares it out; MC has MeshCore's
// channel and decoder and nothing to do with the plan. FRONT is on the core of the radio's own task.
enum { FRONT = PLAN_FRONT, SECOND = PLAN_SECOND, MC, TASKS };
_Static_assert(TASKS == MESH_WORKERS, "one number for each task");
static const BaseType_t CORE[TASKS] = {[FRONT] = 1, [MC] = 0, [SECOND] = 0};
static const char *const NAME[TASKS] = {[FRONT] = "modem_mt", [MC] = "modem_mc", [SECOND] = "modem_mt2"};

// A channel after its front end. The task of the front end fills the ring; decoders of either task read it.
typedef struct {
    volatile bool on;
    uint8_t task;
    bool limits;                    // chirps of the wide channel run through this one
    lora_fe_t *fe;
    lora_limit_t limit;
    int ratio;                      // stream samples per channel sample
    float off_hz;                   // the front end is tuned this far below the channel
    int payer;                      // the decoder whose load includes the front end, -1 none
    lora_s8_t *buf;
    uint32_t size;                  // samples, a power of two
    uint64_t head;                  // written so far (s_lock)
    uint64_t base;                  // stream sample of the channel's sample 0 (s_lock)
    uint32_t gen;                   // goes up with every jump (s_lock)
} lane_t;

typedef struct {
    int task;
    int id;                         // the receiver it decodes for (mesh_rx_t)
    int lane;
    lora_rx_t *rx;                  // NULL: no decoder
    uint8_t rx_sf;                  // what rx has memory for
    lr_lora_cfg_t cfg;
    volatile bool used;             // the plan has it
    volatile bool ready;
    volatile bool busy;             // a packet of this network is on the air
    bool coarse;
    uint8_t rx_coarse;              // what rx has memory for, too
    uint64_t base;                  // stream sample of the channel's sample 0
    uint32_t gen;                   // of the lane, when it reads the other task's ring
    int64_t spent_us;               // since `since`, for the load
    int64_t since;
} dec_t;

#define MC_LANE PLAN_LANES
#define MC_DEC  PLAN_DECS
#define LANES   (PLAN_LANES + 1)
#define DECS    (PLAN_DECS + 1)
static lane_t s_lane[LANES];
// The rings of Meshtastic's channels are taken once, at the start: after a while the PSRAM has no free
// piece of their size any more.
static lora_s8_t *s_ring_long;
static lora_s8_t *s_ring_short;
static dec_t s_dec[DECS];
static TaskHandle_t s_task[TASKS];

// What the service wants (s_lock).
static lr_lora_cfg_t s_profile[MESH_RXS];
static lr_lora_cfg_t s_scan[PLAN_DECS];
static volatile int s_scan_n;
static mesh_plan_t s_plan;
static volatile uint32_t s_plan_no;             // goes up with every change of the plan
static volatile bool s_mc_change;
static volatile bool s_again;                   // the new plan is the old one: only the memory is to be shared anew

// A new plan is put to work by FRONT, while SECOND stands still and has given its memory back: FRONT asks
// for that with a number, SECOND answers with it and goes on when the third one follows.
static atomic_uint s_stop_no;
static atomic_uint s_stopped_no;
static atomic_uint s_go_no;

static mesh_modem_cb s_cb;
// The decoder's tables are fast only in internal RAM; this much of it stays free for the others.
#define COMING      70000           // Wi-Fi and the pages take this much after the first decoders
static volatile size_t s_reserve = 62000;
static volatile bool s_settled;     // Wi-Fi and the pages have what they need
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static EXT_RAM_BSS_ATTR mesh_modem_stat_t s_stat;

// The latest good packets, to find two that were on the air at the same time.
#define HEARD_KEEP 8
static EXT_RAM_BSS_ATTR struct {
    uint64_t from, to;              // stream samples
    uint8_t rx;
} s_heard[HEARD_KEEP];
static unsigned s_heard_next;

static bool front_decodes(void)
{
    bool any = false;
    for (int i = 0; i < PLAN_DECS; i++) {
        any = any || (s_dec[i].used && s_dec[i].task == FRONT);
    }
    return any;
}

static void *alloc(size_t bytes)
{
    const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    void *p = NULL;
    const size_t keep = s_reserve + (s_settled ? 0 : COMING) + (xTaskGetCurrentTaskHandle() == s_task[SECOND] && front_decodes() ? SECOND_KEEP : 0);
    if (bytes < BIG && heap_caps_get_free_size(internal) > bytes + keep) {
        p = heap_caps_aligned_alloc(64, bytes, internal);
    }
    return p != NULL ? p : heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM);
}

static void pair_check(const dec_t *d, uint64_t from, uint64_t to)
{
    bool pair = false;
    bool mixed = false;
    portENTER_CRITICAL(&s_lock);
    for (int i = 0; i < HEARD_KEEP; i++) {
        if (s_heard[i].to != 0 && from < s_heard[i].to && s_heard[i].from < to) {
            pair = true;
            mixed = mixed || (s_heard[i].rx == MESH_RX_MC) != (d->id == MESH_RX_MC);
        }
    }
    s_heard[s_heard_next % HEARD_KEEP].from = from;
    s_heard[s_heard_next % HEARD_KEEP].to = to;
    s_heard[s_heard_next++ % HEARD_KEEP].rx = (uint8_t)d->id;
    if (pair) {
        s_stat.pairs++;
        s_stat.pairs_mixed += mixed;
        s_stat.pair_us = esp_timer_get_time();
    }
    portEXIT_CRITICAL(&s_lock);
}

static void on_packet(const lora_packet_t *p, void *ctx)
{
    const dec_t *d = ctx;
    const unsigned ratio = (unsigned)s_lane[d->lane].ratio;
    const uint64_t from = d->base + p->start * ratio;
    const uint64_t to = d->base + p->end * ratio;
    if (p->crc_ok) {
        pair_check(d, from, to);
    }
    if (s_cb != NULL) {
        s_cb(d->task, (mesh_rx_t)d->id, &d->cfg, p, mesh_radio_rssi(from, to));
    }
}

// --- Channels ---

static lora_s8_t *ring(uint32_t samples)
{
    lora_s8_t *buf = heap_caps_aligned_alloc(64, samples * sizeof(*buf), MALLOC_CAP_SPIRAM);
    if (buf == NULL) {
        ESP_LOGE(TAG, "no memory for %u samples", (unsigned)samples);
    }
    return buf;
}

// Gives channel i of the plan its ring.
static void lane_ring(const mesh_plan_t *p, int i)
{
    const uint32_t need = p->lane[i].ring;
    const uint32_t other = p->lanes > 1 ? p->lane[1 - i].ring : 0;
    const bool longer = need > other || (need == other && i == 0);
    s_lane[i].buf = longer ? s_ring_long : s_ring_short;
    s_lane[i].size = s_lane[i].buf == NULL ? 0 : longer ? PLAN_RING_LONG : PLAN_RING_SHORT;
}

static void lane_open(lane_t *l, const plan_lane_t *want)
{
    l->task = want->task;
    if (l->fe == NULL) {
        l->fe = alloc(sizeof(*l->fe));
    }
    const int32_t offset = (int32_t)want->freq_hz - CENTRE_HZ;
    if (l->buf == NULL || l->fe == NULL || !lora_fe_init(l->fe, MESH_IQ_RATE, offset, want->bw_hz)) {
        ESP_LOGE(TAG, "no front end for %u Hz", (unsigned)want->freq_hz);
        return;
    }
    l->off_hz = (float)(offset - lora_fe_shift(MESH_IQ_RATE, offset));
    l->ratio = (int)(MESH_IQ_RATE / (want->bw_hz * LORA_OS));
    l->limits = l->ratio == 4;
    memset(&l->limit, 0, sizeof(l->limit));
    l->on = true;
}

static void lane_close(lane_t *l)
{
    l->on = false;
    heap_caps_free(l->fe);
    l->fe = NULL;
}

// Samples were lost, or the decoders are new: the channel goes on with stream sample `at`.
static void lane_jump(int lane, uint64_t at)
{
    lane_t *l = &s_lane[lane];
    portENTER_CRITICAL(&s_lock);
    l->base = at - l->head * (unsigned)l->ratio;
    l->gen++;
    portEXIT_CRITICAL(&s_lock);
    for (int i = 0; i < DECS; i++) {
        dec_t *d = &s_dec[i];
        if (d->ready && d->lane == lane && d->task == l->task) {
            lora_rx_share(d->rx, l->buf, l->size);
            lora_rx_take(d->rx, l->head);
            lora_rx_reset(d->rx);
            d->base = l->base;
        }
    }
}

// --- Decoders ---

static void dec_close(dec_t *d)
{
    d->ready = false;
    d->busy = false;
    lora_rx_delete(d->rx, heap_caps_free);
    d->rx = NULL;
}

static void dec_open(dec_t *d)
{
    const lane_t *l = &s_lane[d->lane];
    d->ready = false;
    d->busy = false;
    // Without a long enough ring its tables would be taken for nothing. Another spreading factor gets a
    // decoder of its own size, so a fast profile fits internal RAM.
    const bool fits = l->on && l->size >= mesh_plan_ring(d->cfg.sf, d->task != l->task);
    if (!fits || (d->rx != NULL && (d->rx_sf != d->cfg.sf || d->rx_coarse != d->coarse))) {
        dec_close(d);
    }
    if (!fits) {
        return;
    }
    const lora_rx_cfg_t cfg = {
        .sf = d->cfg.sf,
        .bw_hz = d->cfg.bw_hz,
        .freq_hz = d->cfg.freq_hz,
        .sync_word = d->cfg.sync_word,
        .clock_ppm = (float)mesh_radio_crystal_ppb() / 1000.0f,
        .off_hz = l->off_hz,
        .max_preamble = (uint16_t)(d->cfg.preamble + 16),
        .ring = l->size,
        .coarse = d->coarse,
        .shared = true,
    };
    if (d->rx != NULL) {
        lora_rx_config(d->rx, &cfg);
    } else {
        d->rx = lora_rx_new(&cfg, alloc, heap_caps_free);
        d->rx_sf = cfg.sf;
        d->rx_coarse = cfg.coarse;
    }
    if (d->rx == NULL) {
        ESP_LOGE(TAG, "no memory for a decoder of SF%u", cfg.sf);
        return;
    }
    d->gen = l->gen - 1;            // of the other task's ring: it starts with the newest sample
    d->spent_us = 0;
    d->since = esp_timer_get_time();
    d->ready = true;
}

static void load_now(dec_t *d)
{
    const int64_t now = esp_timer_get_time();
    if (now - d->since > 2000000) {
        if (d->id < MESH_RXS) {
            s_stat.load[d->id] = (float)d->spent_us / (float)(now - d->since);
        }
        d->spent_us = 0;
        d->since = now;
    }
}

static void lag_now(const dec_t *d, uint32_t ms)
{
    if (d->id < MESH_RXS) {
        s_stat.lag_ms[d->id] = ms;
        s_stat.max_lag_ms[d->id] = ms > s_stat.max_lag_ms[d->id] ? ms : s_stat.max_lag_ms[d->id];
    }
}

static void decode(dec_t *d)
{
    const int64_t t0 = esp_timer_get_time();
    lora_rx_run(d->rx, on_packet, d);
    d->busy = lora_rx_busy(d->rx);
    if (d->id < MESH_RXS) {
        s_stat.rx[d->id] = *lora_rx_stat(d->rx);
    }
    d->spent_us += esp_timer_get_time() - t0;
}

static void skipped(uint64_t pairs)
{
    portENTER_CRITICAL(&s_lock);
    s_stat.skipped_ms += (uint32_t)(pairs * 1000 / MESH_IQ_RATE);
    portEXIT_CRITICAL(&s_lock);
}

// --- Work of a task ---

typedef struct {
    int task;
    uint64_t tail;                  // next stream sample of its front ends
    uint32_t epoch;
    int8_t *block;
    lora_s16_t *out;
} worker_t;

// All channels of this task go on with the newest sample.
static void start_over(worker_t *w)
{
    mesh_radio_where(&w->tail, &w->epoch);
    for (int i = 0; i < LANES; i++) {
        if (s_lane[i].on && s_lane[i].task == w->task) {
            lane_jump(i, w->tail);
        }
    }
}

// The stream through the front ends of this task, and to the decoders it has for them.
static void feed(worker_t *w, uint64_t head)
{
    for (int i = 0; i < ROUND && w->tail + BLOCK <= head; i++) {
        size_t n = 0;
        const int8_t *iq = mesh_radio_samples(w->tail, &n);
        n = n > BLOCK ? BLOCK : n & ~(size_t)15;
        if (iq == NULL || n == 0) {
            break;
        }
        memcpy(w->block, iq, 2 * n);        // the vector code wants it aligned, and PSRAM is slow
        for (int k = 0; k < LANES; k++) {
            lane_t *l = &s_lane[k];
            if (!l->on || l->task != w->task) {
                continue;
            }
            const int64_t t0 = esp_timer_get_time();
            size_t m = lora_fe_run(l->fe, w->block, n, w->out);
            if (l->limits) {
                m = lora_limit(&l->limit, w->out, m, w->out);
            }
            lora_ring_put(l->buf, l->size, l->head, w->out, m);
            portENTER_CRITICAL(&s_lock);
            l->head += m;
            portEXIT_CRITICAL(&s_lock);
            if (l->payer >= 0) {
                s_dec[l->payer].spent_us += esp_timer_get_time() - t0;
            }
            for (int j = 0; j < DECS; j++) {
                dec_t *d = &s_dec[j];
                if (d->ready && d->lane == k && d->task == w->task) {
                    lora_rx_take(d->rx, l->head);
                    decode(d);
                }
            }
        }
        w->tail += n;
    }
}

// Reads what the other task left in its ring. True when there is more.
static bool follow(dec_t *d)
{
    const lane_t *l = &s_lane[d->lane];
    portENTER_CRITICAL(&s_lock);
    const uint64_t head = l->head;
    const uint64_t base = l->base;
    const uint32_t gen = l->gen;
    portEXIT_CRITICAL(&s_lock);
    uint64_t at = lora_rx_position(d->rx);
    const bool late = gen == d->gen && head - at > l->size - lora_rx_depth(d->cfg.sf);
    if (late) {
        skipped((head - at) * (unsigned)l->ratio);
    }
    if (gen != d->gen || late) {
        lora_rx_share(d->rx, l->buf, l->size);
        lora_rx_take(d->rx, head);
        lora_rx_reset(d->rx);
        d->base = base;
        d->gen = gen;
        at = head;
    }
    lag_now(d, (uint32_t)((head - at) * (unsigned)l->ratio * 1000 / MESH_IQ_RATE));
    if (head - at < ROUND * BLOCK) {
        return false;
    }
    lora_rx_take(d->rx, at + ROUND * BLOCK);
    decode(d);
    return head - at >= 2 * ROUND * BLOCK;
}

// One turn of a task. True when there is more to do at once.
static bool work(worker_t *w)
{
    uint64_t head;
    uint32_t e;
    mesh_radio_where(&head, &e);
    bool feeds = false;
    for (int i = 0; i < LANES; i++) {
        feeds = feeds || (s_lane[i].on && s_lane[i].task == w->task);
    }
    bool more = false;
    if (e != w->epoch) {
        if (w->task == FRONT) {
            s_stat.resets++;
        }
        start_over(w);
    } else if (feeds && head - w->tail > GIVE_UP) {
        skipped(head - w->tail);
        start_over(w);
    } else if (feeds) {
        const uint32_t ms = (uint32_t)((head - w->tail) * 1000 / MESH_IQ_RATE);
        if (head - w->tail >= ROUND * BLOCK) {
            feed(w, head);
            more = head - w->tail >= ROUND * BLOCK;
        }
        for (int i = 0; i < DECS; i++) {
            if (s_dec[i].ready && s_dec[i].task == w->task && s_lane[s_dec[i].lane].task == w->task) {
                lag_now(&s_dec[i], ms);
            }
        }
    } else {
        w->tail = head;
    }
    for (int i = 0; i < DECS; i++) {
        dec_t *d = &s_dec[i];
        if (d->ready && d->task == w->task) {
            if (s_lane[d->lane].task != w->task) {
                more = follow(d) || more;
            }
            load_now(d);
        }
    }
    return more;
}

static bool start(int task);

// FRONT: the plan has changed.
static void take_plan(void)
{
    const unsigned stop = atomic_load(&s_stop_no) + 1;
    atomic_store(&s_stop_no, stop);
    while (s_task[SECOND] != NULL && atomic_load(&s_stopped_no) != stop) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    static mesh_plan_t p;
    portENTER_CRITICAL(&s_lock);
    p = s_plan;
    portEXIT_CRITICAL(&s_lock);
    const bool again = s_again;
    s_again = false;
    // First everything goes that is not needed any more, to leave room for what comes.
    for (int i = 0; i < PLAN_DECS; i++) {
        dec_t *d = &s_dec[i];
        d->ready = false;
        d->busy = false;
        d->used = i < p.decs;
        if (again || !d->used || p.dec[i].task != FRONT || d->rx_sf != p.dec[i].cfg.sf || d->rx_coarse != p.dec[i].coarse) {
            dec_close(d);
        }
        if (d->used) {
            d->cfg = p.dec[i].cfg;
            d->id = p.dec[i].id;
            d->lane = p.dec[i].lane;
            d->task = p.dec[i].task;
            d->coarse = p.dec[i].coarse;
        }
    }
    for (int i = p.lanes; i < PLAN_LANES; i++) {
        lane_close(&s_lane[i]);
    }
    for (int i = 0; i < p.lanes; i++) {
        s_lane[i].on = false;
        lane_ring(&p, i);
        lane_open(&s_lane[i], &p.lane[i]);
        s_lane[i].payer = -1;
        for (int k = p.decs - 1; k >= 0; k--) {
            s_lane[i].payer = p.dec[k].lane == i && p.dec[k].task == p.lane[i].task ? k : s_lane[i].payer;
        }
    }
    portENTER_CRITICAL(&s_lock);
    s_stat.load[MESH_RX_MT] = s_stat.load[MESH_RX_MT2] = 0;
    s_stat.lag_ms[MESH_RX_MT] = s_stat.lag_ms[MESH_RX_MT2] = 0;
    portEXIT_CRITICAL(&s_lock);
    bool second = false;
    for (int i = 0; i < p.decs; i++) {
        if (s_dec[i].task == FRONT) {
            dec_open(&s_dec[i]);
        }
        second = second || s_dec[i].task == SECOND;
    }
    // This task takes internal RAM, so it exists only once it has something to do.
    if (second && s_task[SECOND] == NULL) {
        start(SECOND);
    }
    atomic_store(&s_go_no, stop);
}

// SECOND: gives its memory back and waits for the next plan, then makes its decoders.
static void next_plan(worker_t *w)
{
    static bool settled;
    unsigned no;
    do {
        no = atomic_load(&s_stop_no);
        for (int i = 0; i < PLAN_DECS; i++) {
            if (s_dec[i].used && s_dec[i].task == SECOND) {
                dec_close(&s_dec[i]);
            }
        }
        atomic_store(&s_stopped_no, no);
        while (atomic_load(&s_go_no) != no && atomic_load(&s_stop_no) == no) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
    } while (atomic_load(&s_stop_no) != no);
    if (!settled && front_decodes()) {
        // The fast memory goes to the first decoder and to MeshCore; this one takes what they leave.
        // Wi-Fi uses much more of it while it starts than afterwards.
        int left = START_MS;
        while (left > 0) {
            if (atomic_load(&s_stop_no) != no) {
                return;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            esp_task_wdt_reset();
            left -= s_settled && s_dec[MC_DEC].ready ? 20 : 0;
        }
    }
    settled = true;
    for (int i = 0; i < PLAN_DECS && atomic_load(&s_stop_no) == no; i++) {
        if (s_dec[i].used && s_dec[i].task == SECOND) {
            dec_open(&s_dec[i]);
        }
    }
    start_over(w);
}

static void modem_task(void *arg)
{
    worker_t w = {.task = (int)(intptr_t)arg};
    w.block = heap_caps_aligned_alloc(16, 2 * BLOCK, MALLOC_CAP_INTERNAL);
    w.out = heap_caps_aligned_alloc(16, LORA_FE_BLOCK * sizeof(*w.out), MALLOC_CAP_INTERNAL);
    uint32_t plan_no = 0;
    int64_t slept = esp_timer_get_time();
    esp_task_wdt_add(NULL);
    if (w.task == SECOND) {
        next_plan(&w);
    }
    start_over(&w);
    while (true) {
        esp_task_wdt_reset();
        // Making the tables of a slow profile takes longer than the radio's ring holds: after that each
        // channel starts at the end.
        if (w.task == FRONT && s_plan_no != plan_no) {
            plan_no = s_plan_no;
            take_plan();
            start_over(&w);
        } else if (w.task == SECOND && atomic_load(&s_stop_no) != atomic_load(&s_stopped_no)) {
            next_plan(&w);
        } else if (w.task == MC && s_mc_change) {
            s_mc_change = false;
            dec_t *d = &s_dec[MC_DEC];
            mesh_modem_get(MESH_RX_MC, &d->cfg);
            const plan_lane_t lane = {.freq_hz = d->cfg.freq_hz, .bw_hz = d->cfg.bw_hz, .ring = mesh_plan_ring(d->cfg.sf, false), .task = MC};
            lane_t *l = &s_lane[MC_LANE];
            l->on = false;
            if (l->size < lane.ring) {
                heap_caps_free(l->buf);
                l->buf = ring(lane.ring);
                l->size = l->buf != NULL ? lane.ring : 0;
            }
            lane_open(l, &lane);
            s_lane[MC_LANE].payer = MC_DEC;
            dec_open(d);
            start_over(&w);
        }
        const bool more = work(&w);
        const int64_t now = esp_timer_get_time();
        if (!more || (w.task == SECOND && now - slept > WORK_US)) {
            vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));
            slept = esp_timer_get_time();
        }
    }
}

void mesh_modem_reserve(size_t bytes)
{
    const bool change = s_settled && bytes != s_reserve;
    s_reserve = bytes;
    if (change) {
        portENTER_CRITICAL(&s_lock);
        s_again = true;
        s_plan_no++;
        portEXIT_CRITICAL(&s_lock);
    }
}

void mesh_modem_settled(void)
{
    s_settled = true;
}

static bool start(int task)
{
    if (xTaskCreatePinnedToCore(modem_task, NAME[task], 5120, (void *)(intptr_t)task, MODEM_PRIO, &s_task[task], CORE[task]) != pdPASS) {
        s_task[task] = NULL;
        ESP_LOGE(TAG, "no memory for a task");
        return false;
    }
    return true;
}

static bool same(const lr_lora_cfg_t *a, const lr_lora_cfg_t *b)
{
    return a->sf == b->sf && a->bw_hz == b->bw_hz && a->freq_hz == b->freq_hz;
}

// Works out what is to be received now. Under s_lock.
static bool replan(void)
{
    lr_lora_cfg_t cfg[PLAN_DECS];
    uint8_t id[PLAN_DECS];
    int n = 0;
    for (int i = 0; i < s_scan_n; i++) {
        cfg[n] = s_scan[i];
        id[n++] = same(&s_scan[i], &s_profile[MESH_RX_MT]) ? MESH_RX_MT : same(&s_scan[i], &s_profile[MESH_RX_MT2]) ? MESH_RX_MT2 : MESH_RX_SCAN;
    }
    if (s_scan_n == 0) {
        for (int rx = 0; rx < MESH_RXS; rx++) {
            if (rx != MESH_RX_MC && s_profile[rx].sf != 0) {
                cfg[n] = s_profile[rx];
                id[n++] = (uint8_t)rx;
            }
        }
    }
    for (int i = 0; i < n; i++) {
        cfg[i].power_dbm = 0;       // for sending only: no reason to start over
    }
    mesh_plan_t p;
    if (!mesh_plan(cfg, id, n, &p)) {
        return false;
    }
    if (memcmp(&p, &s_plan, sizeof(p)) != 0) {
        s_plan = p;
        s_plan_no++;
    }
    return true;
}

void mesh_modem_set_mt(const lr_lora_cfg_t *first, const lr_lora_cfg_t *second)
{
    portENTER_CRITICAL(&s_lock);
    s_profile[MESH_RX_MT] = *first;
    s_profile[MESH_RX_MT2] = *second;
    replan();
    portEXIT_CRITICAL(&s_lock);
}

void mesh_modem_set_mc(const lr_lora_cfg_t *cfg)
{
    portENTER_CRITICAL(&s_lock);
    s_mc_change = !same(cfg, &s_profile[MESH_RX_MC]) || s_mc_change;
    s_profile[MESH_RX_MC] = *cfg;
    portEXIT_CRITICAL(&s_lock);
}

bool mesh_modem_scan(const lr_lora_cfg_t *cfg, int n)
{
    if (n < 0 || n > PLAN_DECS) {
        return false;
    }
    portENTER_CRITICAL(&s_lock);
    for (int i = 0; i < n; i++) {
        s_scan[i] = cfg[i];
    }
    s_scan_n = n;
    const bool ok = replan();
    if (!ok) {
        s_scan_n = 0;
        replan();
    }
    portEXIT_CRITICAL(&s_lock);
    return ok;
}

bool mesh_modem_hears(const lr_lora_cfg_t *cfg)
{
    for (int i = 0; i < PLAN_DECS; i++) {
        if (s_dec[i].ready && same(&s_dec[i].cfg, cfg)) {
            return true;
        }
    }
    return false;
}

void mesh_modem_get(mesh_rx_t rx, lr_lora_cfg_t *cfg)
{
    portENTER_CRITICAL(&s_lock);
    *cfg = s_profile[rx];
    portEXIT_CRITICAL(&s_lock);
}

bool mesh_modem_busy(void)
{
    bool busy = false;
    for (int i = 0; i < DECS; i++) {
        busy = busy || s_dec[i].busy;
    }
    return busy;
}

void mesh_modem_stat(mesh_modem_stat_t *out, bool reset_peaks)
{
    *out = s_stat;
    out->scan = s_scan_n > 0;
    for (int i = 0; i < MESH_RXS; i++) {
        out->ready[i] = false;
        for (int k = 0; k < DECS; k++) {
            out->ready[i] = out->ready[i] || (s_dec[k].ready && s_dec[k].id == i);
        }
        if (reset_peaks) {
            s_stat.max_lag_ms[i] = 0;
        }
    }
}

bool mesh_modem_start(mesh_modem_cb cb)
{
    s_cb = cb;
    s_ring_long = ring(PLAN_RING_LONG);
    s_ring_short = ring(PLAN_RING_SHORT);
    s_dec[MC_DEC] = (dec_t){.task = MC, .id = MESH_RX_MC, .lane = MC_LANE, .used = true};
    for (int i = 0; i < LANES; i++) {
        s_lane[i].payer = -1;
        s_lane[i].ratio = 1;
    }
    return start(FRONT) && start(MC);
}
