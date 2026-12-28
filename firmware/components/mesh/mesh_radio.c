#include "mesh_radio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gptimer.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define RADIO_CORE       1
#define RADIO_PRIO       23
// Bytes per visit; the radio's FIFO holds about 1000. Less than half of it, so that a read the
// radio ignores (its samples stay in the FIFO) can be read again before the FIFO overflows.
#define READ_TARGET      320
#define READ_MARGIN      16         // bytes left in it, so that a read never outruns the radio
#define LEVEL_EVERY      8          // visits between two looks at the real FIFO level
#define FLAG_EVERY       8          // and at its loss flags: samples reach the decoders only after a good look
#define CENTRE_HZ        869525000
#define QUICK_STARTS 30          // failed starts of the stream tried again at once
#define BUS_RETRY_US     (5 * 1000000LL)    // a bus that did not open is tried again this often

static const char *TAG = "mesh_radio";

static TaskHandle_t s_task;
static gptimer_handle_t s_timer;
static uint8_t *s_ring;                         // MESH_RING_PAIRS pairs of int8 I, Q
static uint64_t s_write;                         // pairs put into the ring (radio task only)
// Pairs the decoders may use: what was in the ring at the last look at the FIFO's loss flags that
// found none. Written under s_lock (a 64-bit store is two on this core), read with it.
static uint64_t s_head;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static EXT_RAM_BSS_ATTR mesh_radio_stat_t s_stat;
static lr_iq_cfg_t s_iq = {.freq_hz = CENTRE_HZ, .rate_hz = MESH_IQ_RATE, .input_code = 17, .gain_step = 0, .boost = 4};
static int s_spi_hz = 16000000;
// Error of the module's crystal that is left with its load capacitors at their smallest. Measured
// on two modules: 2.3 and 6.9 ppm slow at 0. mesh_svc.c refines it
// from the carriers of the packets it hears.
static int32_t s_ppb = -6900;

// Gaps in the samples, by cause, in buckets of one second over the last minute. Written by the
// radio task only (under s_lock), read for the reception status.
#define GAP_SECONDS  60
#define STALL_US     200000     // samples this late with the stream running count as a gap too
typedef struct {
    uint32_t sec;               // second of uptime the bucket holds
    uint32_t us[MESH_GAP_CAUSES];
} gap_bucket_t;
static EXT_RAM_BSS_ATTR struct {
    gap_bucket_t bucket[GAP_SECONDS];
    int cause;                  // of the gap going on, -1 none
    int64_t from;               // its start
    int64_t begin_us;           // start of the radio task: no window starts earlier
    int64_t confirm_us;         // samples last vouched for
    int64_t stream_us;          // start of the running stream
    uint32_t tx_gap_ms;
} s_gap;

// Signal level over time, for the RSSI of packets that are decoded later.
#define RSSI_EVERY   32         // visits, about 16 ms
#define RSSI_POINTS  128
typedef struct {
    uint64_t at;
    int16_t half_dbm;
} rssi_point_t;
static EXT_RAM_BSS_ATTR rssi_point_t s_rssi[RSSI_POINTS];
static unsigned s_rssi_next;
static bool s_want_stream = true;

// Why samples were lost, for telling a radio that was read too late from bus frames that came back
// wrong ("lr dbg"). Written by the radio task; the console copies it without a lock (a torn line
// in a diagnostic print is acceptable).
#define LOSS_LOG     16
#define STATUS_KINDS 8
typedef struct {
    uint32_t ms;                // uptime
    uint8_t kind;               // 0 level read at or above the FIFO size, 1 loss flag, 2 bus, 3 bad read had taken samples
    uint8_t flags, flags2;      // FIFO flags, and read again at once (0xFF: not read)
    int16_t level, level2;      // level read, and read again at once (-1: not read)
    int16_t est;                // level reckoned for that moment
    int16_t prev_level;         // the level read at the look before
    int16_t prev_err;           // and how far it was from the reckoning
    uint16_t status;            // status bytes of the last FIFO read
    uint16_t visits;            // since the stream started
    uint16_t gap_us;            // since the visit before
} loss_rec_t;
static EXT_RAM_BSS_ATTR struct {
    loss_rec_t loss[LOSS_LOG];
    uint32_t loss_n;
    uint32_t looks;             // real level reads compared with the reckoning
    int err_min, err_max;       // read minus reckoned, bytes
    uint32_t err_big;           // |error| above 96 bytes
    uint32_t level_wrong;       // a level at/above the FIFO size that the second read did not confirm
    uint32_t flags_wrong;       // a loss flag that the second read did not confirm
    uint16_t status_val[STATUS_KINDS];
    uint32_t status_cnt[STATUS_KINDS];
    uint32_t status_other;
    uint32_t read_us_max;       // longest FIFO read (opcode and data)
    uint32_t look_us_max;       // longest level read
    uint32_t refused;           // FIFO reads the radio reported as refused
    uint32_t nomem_skips;       // looks at the level or flags left for later: no internal DMA memory
    uint32_t read_bad;          // FIFO reads the radio reported as refused, or that brought one byte repeated
    uint32_t read_saved;        // of those, settled by reading again at once: samples kept in order
    uint32_t read_kept;         // the read again was refused too: the samples still wait in the radio
    uint32_t read_lost;         // could not be settled: counted as a loss
} s_dbg;
// Each FIFO read is checked (GetStatus after it, and the data must not be one byte repeated); a bad
// one is settled at once, see radio_task().
static bool s_verify = true;
static EXT_RAM_BSS_ATTR uint8_t s_hold[LR_READ_MAX];    // a doubtful read, until settled
static uint16_t s_read_status;                          // GetStatus after the last checked read

static void dbg_reset(void)
{
    lr_bus_stat_t bus;
    lr2021_bus_stat(&bus, true);
    memset(&s_dbg, 0, sizeof(s_dbg));
    s_dbg.err_min = 1 << 30;
    s_dbg.err_max = -(1 << 30);
}

static bool status_refused(int st)
{
    return st < 0 || ((st >> 9) & 7) < 2;
}

// Status the radio gave for a FIFO read (GetStatus right after it).
static void status_note(uint16_t st)
{
    if (status_refused(st)) {
        s_dbg.refused++;
    }
    for (int i = 0; i < STATUS_KINDS; i++) {
        if (s_dbg.status_cnt[i] != 0 && s_dbg.status_val[i] == st) {
            s_dbg.status_cnt[i]++;
            return;
        }
        if (s_dbg.status_cnt[i] == 0) {
            s_dbg.status_val[i] = st;
            s_dbg.status_cnt[i] = 1;
            return;
        }
    }
    s_dbg.status_other++;
}

// What a FIFO read looked like. refused: the radio said it did not run it (GetStatus right after;
// unknown when there was no memory to ask). same: one byte over the first cache line, which noise
// never gives.
typedef struct {
    bool refused;
    bool same;
} read_check_t;

static read_check_t check_read(const uint8_t *data)
{
    read_check_t c = {.same = true};
    lr2021_take_error();
    const int st = lr2021_get_status();
    if (st >= 0) {
        s_read_status = (uint16_t)st;
        status_note((uint16_t)st);
        c.refused = status_refused(st);
    } else if (lr2021_take_error() != ESP_ERR_NO_MEM) {
        c.refused = true;
    } else {
        s_dbg.nomem_skips++;
    }
    for (int i = 1; i < 64 && c.same; i++) {
        c.same = data[i] == data[0];
    }
    return c;
}

// Requests from other tasks, run in the radio task.
typedef void (*radio_fn_t)(void *arg);
static SemaphoreHandle_t s_call_lock;
static SemaphoreHandle_t s_call_done;
static volatile radio_fn_t s_call_fn;
static void *s_call_arg;

static bool IRAM_ATTR timer_isr(gptimer_handle_t timer, const gptimer_alarm_event_data_t *e, void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);
    return woken == pdTRUE;
}

static void sleep_us(uint32_t us)
{
    uint64_t now = 0;
    gptimer_get_raw_count(s_timer, &now);
    const gptimer_alarm_config_t alarm = {.alarm_count = now + us};
    gptimer_set_alarm_action(s_timer, &alarm);
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
}

static void call_in_radio(radio_fn_t fn, void *arg)
{
    xSemaphoreTake(s_call_lock, portMAX_DELAY);
    s_call_arg = arg;
    s_call_fn = fn;
    xTaskNotifyGive(s_task);
    xSemaphoreTake(s_call_done, portMAX_DELAY);
    xSemaphoreGive(s_call_lock);
}

// --- Gaps (radio task) ---

// Adds a stretch without samples to the buckets it covers; what is older than the last minute is
// left out. Under s_lock.
static void gap_add(int cause, int64_t from, int64_t to)
{
    const int64_t now = esp_timer_get_time();
    const int64_t oldest = (now / 1000000 - (GAP_SECONDS - 1)) * 1000000;
    from = from > oldest ? from : oldest;
    while (from < to) {
        const uint32_t sec = (uint32_t)(from / 1000000);
        int64_t end = (int64_t)(sec + 1) * 1000000;
        end = end < to ? end : to;
        gap_bucket_t *b = &s_gap.bucket[sec % GAP_SECONDS];
        if (b->sec != sec) {
            memset(b, 0, sizeof(*b));
            b->sec = sec;
        }
        b->us[cause] += (uint32_t)(end - from);
        from = end;
    }
}

// Ends the part of the gap that had its cause at the given time. Under s_lock.
static void gap_end(int64_t to)
{
    to = to > s_gap.from ? to : s_gap.from;
    gap_add(s_gap.cause, s_gap.from, to);
    if (s_gap.cause == MESH_GAP_TX) {
        s_gap.tx_gap_ms = (uint32_t)((to - s_gap.from) / 1000);
    }
}

// A gap starts at the samples last vouched for, unless one runs already: the first cause stays.
static void gap_open(mesh_gap_t cause)
{
    portENTER_CRITICAL(&s_lock);
    if (s_gap.cause < 0) {
        s_gap.cause = cause;
        s_gap.from = s_gap.confirm_us;
    }
    portEXIT_CRITICAL(&s_lock);
}

// The gap goes on for another reason from now (a transmission ended, but the radio does not start).
static void gap_retag(mesh_gap_t cause)
{
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_lock);
    if (s_gap.cause >= 0 && s_gap.cause != (int)cause) {
        gap_end(now);
        s_gap.cause = cause;
        s_gap.from = now;
    }
    portEXIT_CRITICAL(&s_lock);
}

static void set_error(const char *text)
{
    portENTER_CRITICAL(&s_lock);
    strlcpy(s_stat.error, text, sizeof(s_stat.error));
    portEXIT_CRITICAL(&s_lock);
}

static esp_err_t start_stream(void)
{
    lr_info_t info;
    lr2021_take_error();
    esp_err_t err = lr2021_setup(&info);
    const bool no_mem = err != ESP_OK && lr2021_take_error() == ESP_ERR_NO_MEM;
    portENTER_CRITICAL(&s_lock);
    s_stat.info = info;
    s_stat.present = err == ESP_OK || no_mem;
    portEXIT_CRITICAL(&s_lock);
    if (no_mem) {
        set_error("no internal DMA memory for the bus");
        return ESP_ERR_NO_MEM;
    }
    if (err != ESP_OK) {
        set_error(err == ESP_ERR_INVALID_VERSION ? "unknown radio ROM" : "radio does not answer");
        return err;
    }
    if (info.errors != 0) {
        // Kept in the stats ("lr" shows them); which bits make the receiver unusable is not known
        // yet, so the stream still starts.
        ESP_LOGW(TAG, "calibration errors %04x", info.errors);
    }
    lr_iq_cfg_t iq = s_iq;
    iq.freq_hz = lr2021_correct_hz(iq.freq_hz, s_ppb);
    err = lr2021_iq_start(&iq);
    if (err != ESP_OK && lr2021_take_error() == ESP_ERR_NO_MEM) {
        set_error("no internal DMA memory for the bus");
        return ESP_ERR_NO_MEM;
    }
    if (err != ESP_OK) {
        set_error("sample stream did not start");
        return err;
    }
    portENTER_CRITICAL(&s_lock);
    s_stat.streaming = true;
    s_stat.epoch++;
    s_stat.error[0] = '\0';
    s_gap.stream_us = esp_timer_get_time();
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

// A caller that knows why opens the gap first; any other stop is counted as "other".
static void stop_stream(void)
{
    gap_open(MESH_GAP_OTHER);
    portENTER_CRITICAL(&s_lock);
    s_stat.streaming = false;
    portEXIT_CRITICAL(&s_lock);
}

static void ring_put(const uint8_t *data, size_t bytes)
{
    size_t at = (size_t)(s_write & (MESH_RING_PAIRS - 1)) * 2;
    size_t first = MESH_RING_PAIRS * 2 - at;
    first = first < bytes ? first : bytes;
    memcpy(s_ring + at, data, first);
    if (first < bytes) {
        memcpy(s_ring, data + first, bytes - first);
    }
    s_write += bytes / 2;
}

static void take(const uint8_t *data, size_t bytes)
{
    ring_put(data, bytes);
    s_stat.pairs += bytes / 2;
}

// What the FIFO's flags vouch for goes to the decoders.
static void ring_confirm(void)
{
    portENTER_CRITICAL(&s_lock);
    s_head = s_write;
    const int64_t now = esp_timer_get_time();
    if (s_gap.cause >= 0) {
        // The gap ends where the stream that brought these samples began.
        gap_end(s_gap.stream_us);
        s_gap.cause = -1;
    } else if (now - s_gap.confirm_us > STALL_US) {
        // The stream ran, but nothing was vouched for meanwhile (the task did not get the core).
        gap_add(MESH_GAP_OTHER, s_gap.confirm_us, now);
    }
    s_gap.confirm_us = now;
    portEXIT_CRITICAL(&s_lock);
}

static void radio_task(void *arg)
{
    const gptimer_config_t tc = {.clk_src = GPTIMER_CLK_SRC_DEFAULT, .direction = GPTIMER_COUNT_UP, .resolution_hz = 1000000};
    const gptimer_event_callbacks_t cb = {.on_alarm = timer_isr};
    ESP_ERROR_CHECK(gptimer_new_timer(&tc, &s_timer));
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(s_timer, &cb, NULL));
    ESP_ERROR_CHECK(gptimer_enable(s_timer));
    ESP_ERROR_CHECK(gptimer_start(s_timer));
    esp_err_t err = lr2021_bus_init(s_spi_hz);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus: %s", esp_err_to_name(err));
        set_error(err == ESP_ERR_NO_MEM ? "no internal DMA memory for the bus" : "SPI bus");
    }
    bool bus = err == ESP_OK;
    int64_t bus_retry_at = esp_timer_get_time() + BUS_RETRY_US;
    int64_t last_visit = 0;
    int64_t retry_at = 0;
    int failed = 0;                             // starts in a row
    unsigned visit = 0;
    int64_t mark_us = 0;                        // when the level was read
    int level_at_mark = 0;                      // that level less what was taken out since
    int look_level = -1;                        // diagnostics: the latest look at the level,
    int look_err = 0;                           // its distance from the reckoning,
    int prev_level = -1;                        // and the look before it
    int prev_err = 0;
    unsigned stream_visits = 0;
    bool relook = false;                        // the last look found no memory: look again
    esp_task_wdt_add(NULL);
    while (true) {
        if (s_call_fn != NULL) {
            s_call_fn(s_call_arg);
            s_call_fn = NULL;
            xSemaphoreGive(s_call_done);
            last_visit = 0;
            retry_at = 0;
        }
        if (!bus && esp_timer_get_time() >= bus_retry_at) {
            // A start that failed (DMA RAM short at boot) is tried again rather than left for good.
            bus = lr2021_bus_init(s_spi_hz) == ESP_OK;
            bus_retry_at = esp_timer_get_time() + BUS_RETRY_US;
            if (bus) {
                ESP_LOGI(TAG, "SPI bus open after a retry");
                set_error("");
            }
        }
        if (!bus || !s_want_stream) {
            esp_task_wdt_reset();
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
            continue;
        }
        if (!s_stat.streaming) {
            esp_task_wdt_reset();
            if (esp_timer_get_time() < retry_at) {
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
                continue;
            }
            err = start_stream();
            // Short of memory the radio itself is fine, and a strong sender close by upsets its calibration
            // only as long as he is on the air: try again soon. A radio that stays silent is asked rarely.
            failed = err == ESP_OK ? 0 : failed + 1;
            retry_at = esp_timer_get_time() + (err == ESP_ERR_NO_MEM ? 200000LL : failed <= QUICK_STARTS ? 60000LL : 10 * 1000000LL);
            last_visit = 0;
            if (err != ESP_OK) {
                gap_retag(MESH_GAP_OTHER);
                continue;
            }
        }
        // The radio fills its FIFO at an exact pace, so between two looks at the real level the
        // time since the last one tells how much is in it.
        const int64_t now = esp_timer_get_time();
        int level = level_at_mark + (int)((now - mark_us) * 2 * s_iq.rate_hz / 1000000);
        if (last_visit != 0 && level < READ_TARGET + READ_MARGIN) {
            sleep_us((uint32_t)(READ_TARGET + READ_MARGIN - level) / 2 * 1000000u / s_iq.rate_hz + 1);
            continue;
        }
        const uint32_t gap_us = last_visit != 0 ? (uint32_t)(now - last_visit) : 0;
        if (gap_us > s_stat.max_gap_us) {
            s_stat.max_gap_us = gap_us;
        }
        bool lost = false;
        bool bus = false;                       // the cause was the SPI or BUSY, not the FIFO
        bool under = false;
        int est = last_visit != 0 ? level : -1;
        int level2 = -1;
        int flags = -1;
        int flags2 = -1;
        bool dropped = false;                   // a bad read had taken samples out after all
        stream_visits = last_visit == 0 ? 0 : stream_visits + 1;
        const bool looked = last_visit == 0 || visit % LEVEL_EVERY == 0 || relook;
        relook = false;
        if (looked) {
            esp_task_wdt_reset();               // not on every visit: there are 3000 a second
            mark_us = esp_timer_get_time();
            lr2021_take_error();
            level = lr2021_fifo_level();
            if (level < 0 && lr2021_take_error() == ESP_ERR_NO_MEM) {
                // The frame never went out: go on by the reckoning and look again next time.
                s_dbg.nomem_skips++;
                relook = true;
                level = est >= 0 ? est : 0;
            }
            const uint32_t look_us = (uint32_t)(esp_timer_get_time() - mark_us);
            s_dbg.look_us_max = look_us > s_dbg.look_us_max ? look_us : s_dbg.look_us_max;
            const int off = est >= 0 && level >= 0 ? level - est : 0;
            if (level >= LR_FIFO_SIZE || (s_verify && (off > 200 || off < -200))) {
                // Read again at once: a real overflow stays, a frame that came back wrong does not.
                const int64_t again_us = esp_timer_get_time();
                level2 = lr2021_fifo_level();
                const int est2 = est >= 0 ? est + (int)((again_us - mark_us) * 2 * s_iq.rate_hz / 1000000) : -1;
                const bool better = level2 >= 0 && level2 < LR_FIFO_SIZE &&
                                    (level >= LR_FIFO_SIZE || abs(level2 - est2) + 64 < abs(level - est));
                if (better) {
                    s_dbg.level_wrong++;
                    if (s_verify) {
                        level = level2;
                        mark_us = again_us;
                        est = est2;
                    }
                }
            }
            prev_level = look_level;
            prev_err = look_err;
            look_level = level;
            look_err = 0;
            if (est >= 0 && level >= 0) {
                const int err = level - est;
                s_dbg.looks++;
                s_dbg.err_min = err < s_dbg.err_min ? err : s_dbg.err_min;
                s_dbg.err_max = err > s_dbg.err_max ? err : s_dbg.err_max;
                s_dbg.err_big += err > 96 || err < -96;
                look_err = err;
            }
            level_at_mark = level;
            lost = level < 0 || level >= LR_FIFO_SIZE;
            bus = level < 0;
            if (!lost) {
                portENTER_CRITICAL(&s_lock);
                s_stat.mark_pairs = s_stat.pairs + (uint64_t)level / 2;
                s_stat.mark_us = mark_us;
                portEXIT_CRITICAL(&s_lock);
            }
            if (level > s_stat.max_level) {
                s_stat.max_level = level;               // measured
            }
        } else if (level > s_stat.max_level_est) {
            s_stat.max_level_est = level;               // reckoned from the time since
        }
        last_visit = now;
        visit++;
        if (!lost && level >= READ_MARGIN + 64) {
            size_t n = (size_t)(level - READ_MARGIN) & ~63u;
            n = n > LR_READ_MAX ? LR_READ_MAX : n;
            const int64_t r0 = esp_timer_get_time();
            const uint8_t *data = lr2021_fifo_read(n);
            const uint32_t read_us = (uint32_t)(esp_timer_get_time() - r0);
            s_dbg.read_us_max = read_us > s_dbg.read_us_max ? read_us : s_dbg.read_us_max;
            read_check_t c1 = {0};
            if (data != NULL && s_verify) {
                c1 = check_read(data);
            }
            if (data == NULL) {
                lost = true;
                bus = true;
            } else if (!c1.refused && !c1.same) {
                take(data, n);
                level_at_mark -= (int)n;
            } else {
                // Settled now, before the FIFO fills up: read the same amount again at once, then
                // tell from the level how many of the two reads took samples out. Usually the
                // radio ignored the first one (its status says so) and the second brings those
                // samples; sometimes the radio ran it and only the status frame came back wrong.
                // Either way the samples reach the decoders in order and nothing is lost.
                s_dbg.read_bad++;
                memcpy(s_hold, data, n);
                const uint8_t *data2 = lr2021_fifo_read(n);
                read_check_t c2 = {.refused = true, .same = true};
                if (data2 != NULL) {
                    c2 = check_read(data2);
                }
                const int64_t t = esp_timer_get_time();
                int lv = data2 != NULL ? lr2021_fifo_level() : -1;
                if (lv >= LR_FIFO_SIZE) {
                    lv = lr2021_fifo_level();       // one more look at a doubtful answer
                }
                const int none = level_at_mark + (int)((t - mark_us) * 2 * s_iq.rate_hz / 1000000);
                const int k = lv < 0 ? -1 : (none - lv + (int)n / 2) / (int)n;     // reads that took samples
                level = lv;
                if (lv < 0) {
                    lost = true;
                    bus = true;
                } else if (k == 0) {
                    s_dbg.read_kept++;              // both ignored: the samples still wait in the radio
                } else if (k == 1 && c1.refused && !c2.refused && !c2.same) {
                    take(data2, n);
                    s_dbg.read_saved++;
                } else if (k == 2 && !c1.same && !c2.same) {
                    take(s_hold, n);
                    take(data2, n);
                    s_dbg.read_saved++;
                } else {
                    s_dbg.read_lost++;
                    lost = true;
                    dropped = true;
                }
                if (!lost) {
                    mark_us = t;
                    level_at_mark = lv;
                    lost = lv >= LR_FIFO_SIZE;
                }
            }
            if (!lost && visit % FLAG_EVERY == 0) {
                lr2021_take_error();
                flags = lr2021_fifo_flags();
                // Not read for want of memory: the samples are vouched for at the next look.
                const bool skipped = flags < 0 && lr2021_take_error() == ESP_ERR_NO_MEM;
                s_dbg.nomem_skips += skipped;
                if (flags >= 0 && (flags & 0x30) != 0) {
                    // The flags are sticky until cleared: a second read shows a real loss again.
                    flags2 = lr2021_fifo_flags();
                    if (flags2 >= 0 && (flags2 & 0x30) == 0) {
                        s_dbg.flags_wrong++;
                        if (s_verify) {
                            flags = flags2;
                        }
                    }
                }
                lost = !skipped && (flags < 0 || (flags & 0x30) != 0);
                bus = !skipped && flags < 0;
                under = flags >= 0 && (flags & 0x20) != 0;
                if (!lost && !skipped) {
                    ring_confirm();
                }
            }
            if (!lost && visit % RSSI_EVERY == 1) {
                int half_db = 0;
                uint8_t step = 0;
                if (lr2021_gain(&step, &half_db) == ESP_OK) {
                    portENTER_CRITICAL(&s_lock);
                    s_rssi[s_rssi_next++ % RSSI_POINTS] = (rssi_point_t){s_write, (int16_t)half_db};
                    portEXIT_CRITICAL(&s_lock);
                }
            }
        }
        if (lost) {
            loss_rec_t *r = &s_dbg.loss[s_dbg.loss_n++ % LOSS_LOG];
            *r = (loss_rec_t){
                .ms = (uint32_t)(esp_timer_get_time() / 1000),
                .kind = (uint8_t)(bus ? 2 : dropped ? 3 : (flags >= 0 && (flags & 0x30) != 0) ? 1 : 0),
                .flags = (uint8_t)(flags < 0 ? 0xFF : flags),
                .flags2 = (uint8_t)(flags2 < 0 ? 0xFF : flags2),
                .level = (int16_t)level,
                .level2 = (int16_t)level2,
                .est = (int16_t)est,
                .prev_level = (int16_t)(looked ? prev_level : look_level),
                .prev_err = (int16_t)(looked ? prev_err : look_err),
                .status = s_read_status,
                .visits = (uint16_t)(stream_visits > 0xFFFF ? 0xFFFF : stream_visits),
                .gap_us = (uint16_t)(gap_us > 0xFFFF ? 0xFFFF : gap_us),
            };
            // What came since the last good look may hold the gap: it never reaches the decoders,
            // and the restarted stream goes on from the last confirmed pair in a new epoch.
            s_write = mesh_radio_head();
            gap_open(bus ? MESH_GAP_SPI : MESH_GAP_FIFO);
            portENTER_CRITICAL(&s_lock);
            if (bus) {
                s_stat.bus_errors++;
            } else if (under) {
                s_stat.underruns++;
            } else {
                s_stat.losses++;
            }
            s_stat.restarts++;
            portEXIT_CRITICAL(&s_lock);
            stop_stream();
            retry_at = 0;
        }
    }
}

void mesh_radio_get(mesh_radio_stat_t *out, bool reset_peaks)
{
    portENTER_CRITICAL(&s_lock);
    *out = s_stat;
    if (reset_peaks) {
        s_stat.max_level = 0;
        s_stat.max_level_est = 0;
        s_stat.max_gap_us = 0;
    }
    portEXIT_CRITICAL(&s_lock);
}

void mesh_radio_gaps(mesh_radio_gaps_t *out)
{
    memset(out, 0, sizeof(*out));
    const int64_t now = esp_timer_get_time();
    const int64_t now_sec = now / 1000000;
    int64_t from = (now_sec - (GAP_SECONDS - 1)) * 1000000;
    uint64_t us[MESH_GAP_CAUSES] = {0};
    portENTER_CRITICAL(&s_lock);
    from = from > s_gap.begin_us ? from : s_gap.begin_us;
    for (int i = 0; i < GAP_SECONDS; i++) {
        const gap_bucket_t *b = &s_gap.bucket[i];
        if ((int64_t)b->sec > now_sec - GAP_SECONDS && (int64_t)b->sec <= now_sec) {
            for (int c = 0; c < MESH_GAP_CAUSES; c++) {
                us[c] += b->us[c];
            }
        }
    }
    out->open = s_gap.cause;
    if (s_gap.cause >= 0) {
        us[s_gap.cause] += (uint64_t)(now - (s_gap.from > from ? s_gap.from : from));
    } else if (now - s_gap.confirm_us > STALL_US) {
        out->open = MESH_GAP_OTHER;
        us[MESH_GAP_OTHER] += (uint64_t)(now - (s_gap.confirm_us > from ? s_gap.confirm_us : from));
    }
    out->tx_gap_ms = s_gap.tx_gap_ms;
    out->sample_age_ms = (uint32_t)((now - s_gap.confirm_us) / 1000);
    portEXIT_CRITICAL(&s_lock);
    out->window_ms = (uint32_t)((now - from) / 1000);
    for (int c = 0; c < MESH_GAP_CAUSES; c++) {
        const uint32_t ms = (uint32_t)(us[c] / 1000);
        out->gap_ms[c] = ms < out->window_ms ? ms : out->window_ms;
    }
}

uint64_t mesh_radio_head(void)
{
    portENTER_CRITICAL(&s_lock);
    const uint64_t h = s_head;
    portEXIT_CRITICAL(&s_lock);
    return h;
}

uint32_t mesh_radio_epoch(void)
{
    portENTER_CRITICAL(&s_lock);
    const uint32_t e = s_stat.epoch;
    portEXIT_CRITICAL(&s_lock);
    return e;
}

void mesh_radio_where(uint64_t *head, uint32_t *epoch)
{
    portENTER_CRITICAL(&s_lock);
    *head = s_head;
    *epoch = s_stat.epoch;
    portEXIT_CRITICAL(&s_lock);
}

const int8_t *mesh_radio_samples(uint64_t at, size_t *pairs)
{
    const uint64_t head = mesh_radio_head();
    if (at >= head || head - at > MESH_RING_PAIRS - 8192) {
        *pairs = 0;
        return NULL;
    }
    const size_t i = (size_t)(at & (MESH_RING_PAIRS - 1));
    const size_t whole = MESH_RING_PAIRS - i;
    *pairs = head - at < whole ? (size_t)(head - at) : whole;
    return (const int8_t *)s_ring + i * 2;
}

float mesh_radio_rssi(uint64_t from, uint64_t to)
{
    int best = -1000;
    portENTER_CRITICAL(&s_lock);
    for (int i = 0; i < RSSI_POINTS; i++) {
        if (s_rssi[i].at >= from && s_rssi[i].at <= to && s_rssi[i].half_dbm > best) {
            best = s_rssi[i].half_dbm;
        }
    }
    portEXIT_CRITICAL(&s_lock);
    return best > -1000 ? (float)best / 2.0f : 0;
}

typedef struct {
    const lr_lora_cfg_t *cfg;
    const uint8_t *data;
    size_t len;
    uint32_t timeout_ms;
    esp_err_t err;
} send_job_t;

static void call_send(void *arg)
{
    send_job_t *j = arg;
    if (!s_stat.present) {
        j->err = ESP_ERR_NOT_FOUND;
        return;
    }
    gap_open(MESH_GAP_TX);
    stop_stream();
    lr2021_iq_stop();
    lr_lora_cfg_t cfg = *j->cfg;
    cfg.freq_hz = lr2021_correct_hz(cfg.freq_hz, s_ppb);
    j->err = lr2021_lora_send(&cfg, j->data, j->len, j->timeout_ms);
}

esp_err_t mesh_radio_send(const lr_lora_cfg_t *cfg, const uint8_t *data, size_t len, uint32_t timeout_ms)
{
    send_job_t j = {.cfg = cfg, .data = data, .len = len, .timeout_ms = timeout_ms, .err = ESP_FAIL};
    call_in_radio(call_send, &j);
    return j.err;
}

static void call_crystal(void *arg)
{
    const int32_t *v = arg;
    lr2021_set_xosc((int)v[0], (int)v[1]);
    s_ppb = v[2];
    stop_stream();
}

void mesh_radio_tune(int32_t ppb)
{
    if (s_task == NULL) {
        s_ppb = ppb;            // before the start: the first set-up uses it
        return;
    }
    mesh_radio_set_crystal(0, 0, ppb);
}

void mesh_radio_set_crystal(int xta, int xtb, int32_t ppb)
{
    int32_t v[3] = {xta, xtb, ppb};
    call_in_radio(call_crystal, v);
}

int32_t mesh_radio_crystal_ppb(void)
{
    return s_ppb;
}

// --- Level at the antenna now, for the diagnostics page ---

static void call_gain(void *arg)
{
    int half_db = 0;
    uint8_t step = 0;
    if (lr2021_gain(&step, &half_db) == ESP_OK) {
        s_stat.gain_step = step;
        s_stat.rssi_dbm = (float)half_db / 2.0f;
    }
}

void mesh_radio_measure(void)
{
    if (s_task != NULL && s_stat.streaming) {
        call_in_radio(call_gain, NULL);
    }
}

bool mesh_radio_start(void)
{
    lr2021_set_xosc(0, 0);
    s_ring = heap_caps_aligned_alloc(128, MESH_RING_PAIRS * 2, MALLOC_CAP_SPIRAM);
    s_call_lock = xSemaphoreCreateMutexWithCaps(MALLOC_CAP_SPIRAM);
    s_call_done = xSemaphoreCreateBinaryWithCaps(MALLOC_CAP_SPIRAM);
    if (s_ring == NULL || s_call_lock == NULL || s_call_done == NULL) {
        ESP_LOGE(TAG, "no memory");
        return false;
    }
    memset(s_ring, 0, MESH_RING_PAIRS * 2);
    dbg_reset();
    // No samples yet: the time until the first ones is a gap of its own.
    s_gap.begin_us = esp_timer_get_time();
    s_gap.confirm_us = s_gap.begin_us;
    s_gap.from = s_gap.begin_us;
    s_gap.cause = MESH_GAP_OTHER;
    if (xTaskCreatePinnedToCore(radio_task, "mesh_radio", 4096, NULL, RADIO_PRIO, &s_task, RADIO_CORE) != pdPASS) {
        ESP_LOGE(TAG, "no memory for the task");
        s_task = NULL;
        return false;
    }
    return true;
}
