#include "ble.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "api.h"
#include "dev_cfg.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "lz.h"
#include "mesh_modem.h"
#include "mesh_store.h"
#include "mesh_svc.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "ota.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

// Both ways are a stream of bytes, cut into writes and notifications. Little endian.
//   phone:  u8 1, u8 id, u16 head length, u32 body length, head, body
//           head: "GET /api/state?x=1" or "POST /api/send", "\n", PIN token
//   device: u8 kind (1 answer, 2 news), u8 id, u16 status, u8 coding (0 as it is, 2 one LZ4 block), 3 x 0,
//           u32 length as sent, u32 length unpacked, data
// One request at a time: the next one is sent after the whole answer.
#define ASK_HEAD   8
#define HEAD_MAX   1024
#define BODY_MAX   8192
#define ASK_MAX    (ASK_HEAD + HEAD_MAX + BODY_MAX)
#define PACK_FROM  200              // shorter answers go out as they are

enum { KIND_ANSWER = 1, KIND_NEWS = 2 };
enum { PLAIN, LZ4 = 2 };

#define OPEN_S      120             // for pairing
#define SECURE_S    40              // a phone that has not paired by then is sent away
#define STUCK_S     15              // a stack not ready for so long does not count as running
#define NEWS_MS     500
#define LIVE_MS     2000
#define NAME_FIT    22              // with our flags the scan response is full

static const char *TAG = "ble";

// 5a0a....-a94e-4269-b9f9-2daa4701c815
#define UUID(n) BLE_UUID128_INIT(0x15, 0xc8, 0x01, 0x47, 0xaa, 0x2d, 0xf9, 0xb9, 0x69, 0x42, 0x4e, 0xa9, n, 0x00, 0x0a, 0x5a)
static const ble_uuid128_t U_SERVICE = UUID(1);
static const ble_uuid128_t U_ASK = UUID(2);
static const ble_uuid128_t U_ANSWER = UUID(3);

static TaskHandle_t s_task;
static SemaphoreHandle_t s_started;
static SemaphoreHandle_t s_stopped;
static uint8_t s_addr_type;
static uint16_t s_answer_handle;
static volatile bool s_runs;            // the stack was started
static volatile bool s_synced;          // it is ready and may advertise
static volatile int64_t s_unsynced_us;  // since when it is not
static volatile uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile uint32_t s_gen;         // counts connections: an answer belongs to one
static volatile bool s_trusted;         // encrypted, with a paired phone
static volatile bool s_listens;         // it subscribed to the answers
static volatile bool s_live;            // the app is on the screen: it wants to know of nodes too
static volatile int64_t s_since_us;     // of the connection
static volatile int64_t s_open_until;   // for pairing
static volatile bool s_apply, s_forget;
static int s_adv_open = -1;             // what the advertisement says about pairing; -1: not on the air

// The request being collected. The Bluetooth task fills it, then the server owns it until busy is off.
static struct {
    uint8_t *buf;
    size_t have;
    size_t need;                        // 0: the first bytes are not all here
    volatile bool busy;
} s_ask;

static bool window_open(void)
{
    if (esp_timer_get_time() < s_open_until) {
        return true;
    }
    static bool s_done;                 // once set up it stays so until a restart
    if (!s_done) {
        dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
        if (d != NULL) {
            dev_cfg_get(d);
            s_done = d->setup_done;
            free(d);
        }
    }
    return !s_done;                     // a new device is open, as its Wi-Fi is
}

static bool wanted(void)
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    bool on = false;
    if (d != NULL) {
        dev_cfg_get(d);
        on = !d->bt_off;
        free(d);
    }
    return on;
}

// --- Bluetooth task ---

static void drop(uint16_t conn)
{
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

static int on_ask(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *c, void *arg)
{
    if (c->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (!s_trusted || conn != s_conn) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    }
    const size_t n = OS_MBUF_PKTLEN(c->om);
    if (s_ask.busy || s_ask.have + n > ASK_MAX) {
        drop(conn);
        return BLE_ATT_ERR_UNLIKELY;
    }
    os_mbuf_copydata(c->om, 0, (int)n, s_ask.buf + s_ask.have);
    s_ask.have += n;
    if (s_ask.need == 0 && s_ask.have >= ASK_HEAD) {
        uint16_t head;
        uint32_t body;
        memcpy(&head, s_ask.buf + 2, sizeof(head));
        memcpy(&body, s_ask.buf + 4, sizeof(body));
        s_ask.need = ASK_HEAD + (size_t)head + body;
        if (s_ask.buf[0] != 1 || head == 0 || head > HEAD_MAX || body > BODY_MAX) {
            drop(conn);
            return BLE_ATT_ERR_UNLIKELY;
        }
    }
    if (s_ask.need != 0 && s_ask.have >= s_ask.need) {
        if (s_ask.have > s_ask.need) {
            drop(conn);
            return BLE_ATT_ERR_UNLIKELY;
        }
        s_ask.busy = true;
        xTaskNotifyGive(s_task);
    }
    return 0;
}

static int on_answer(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *c, void *arg)
{
    return BLE_ATT_ERR_READ_NOT_PERMITTED;      // it only notifies
}

static const struct ble_gatt_svc_def SERVICES[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = &U_SERVICE.u,
     .characteristics =
         (struct ble_gatt_chr_def[]){
             {.uuid = &U_ASK.u, .access_cb = on_ask, .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC},
             {.uuid = &U_ANSWER.u, .access_cb = on_answer, .val_handle = &s_answer_handle,
              .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC},
             {0},
         }},
    {0},
};

static bool paired(const ble_addr_t *peer)
{
    struct ble_store_key_sec k = {.peer_addr = *peer};
    struct ble_store_value_sec v;
    return ble_store_read_peer_sec(&k, &v) == 0 && v.ltk_present;
}

static void gone(void)
{
    s_trusted = false;
    s_listens = false;
    s_live = false;
    s_conn = BLE_HS_CONN_HANDLE_NONE;
    s_gen++;
    s_adv_open = -1;
    if (!s_ask.busy) {
        s_ask.have = 0;
        s_ask.need = 0;
    }
    xTaskNotifyGive(s_task);            // back on the air
}

static int on_gap(struct ble_gap_event *e, void *arg)
{
    struct ble_gap_conn_desc d;
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        s_adv_open = -1;
        if (e->connect.status != 0 || ble_gap_conn_find(e->connect.conn_handle, &d) != 0) {
            gone();
            return 0;
        }
        s_since_us = esp_timer_get_time();
        s_conn = e->connect.conn_handle;
        // Strangers do not even get to try, and a request of the connection before must be finished.
        if ((!paired(&d.peer_id_addr) && !window_open()) || s_ask.busy) {
            drop(e->connect.conn_handle);
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "phone gone, reason 0x%x", e->disconnect.reason);
        gone();
        return 0;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (e->enc_change.status == 0 && ble_gap_conn_find(e->enc_change.conn_handle, &d) == 0 && d.sec_state.encrypted && d.sec_state.bonded &&
            d.sec_state.key_size == 16) {
            s_trusted = true;
            s_open_until = 0;           // one permission, one phone
            ble_gap_set_data_len(e->enc_change.conn_handle, 251, 2120);
            ble_gap_set_prefered_le_phy(e->enc_change.conn_handle, BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK, 0);
        } else {
            drop(e->enc_change.conn_handle);
        }
        return 0;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        // The phone forgot us. It gets here only while pairing is allowed (sm_sec_lvl).
        if (window_open() && ble_gap_conn_find(e->repeat_pairing.conn_handle, &d) == 0) {
            ble_store_util_delete_peer(&d.peer_id_addr);
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (e->subscribe.attr_handle == s_answer_handle) {
            s_listens = e->subscribe.cur_notify;
        }
        return 0;
    }
    return 0;
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) == 0 && ble_hs_id_infer_auto(0, &s_addr_type) == 0) {
        s_synced = true;
        s_adv_open = -1;
        xTaskNotifyGive(s_task);
    }
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "the stack starts again, reason %d", reason);
    if (s_synced) {
        s_unsynced_us = esp_timer_get_time();
    }
    s_synced = false;
}

static void host_task(void *arg)
{
    nimble_port_run();                  // until nimble_port_stop()
    xSemaphoreGive(s_stopped);
    nimble_port_freertos_deinit();
}

static void forget_event(struct ble_npl_event *e)
{
    ble_addr_t a[CONFIG_BT_NIMBLE_MAX_BONDS];
    int n = 0;
    if (ble_store_util_bonded_peers(a, &n, CONFIG_BT_NIMBLE_MAX_BONDS) == 0) {
        for (int i = 0; i < n; i++) {
            ble_gap_unpair(&a[i]);
        }
    }
    s_forget = false;
}

// --- Sending ---

typedef struct {
    uint32_t gen;
    size_t cap;                         // of one notification
    size_t have;
    uint8_t buf[512];
} tx_t;

static bool flush(tx_t *t)
{
    const int64_t until = esp_timer_get_time() + 8000000;
    while (t->have > 0) {
        if (t->gen != s_gen || !s_listens || esp_timer_get_time() > until) {
            return false;
        }
        struct os_mbuf *m = ble_hs_mbuf_from_flat(t->buf, (uint16_t)t->have);
        const int rc = m != NULL ? ble_gatts_notify_custom(s_conn, s_answer_handle, m) : BLE_HS_ENOMEM;
        if (rc == 0) {
            t->have = 0;
        } else if (rc == BLE_HS_ENOMEM || rc == BLE_HS_EBUSY) {
            vTaskDelay(pdMS_TO_TICKS(6));       // the radio has enough to do
        } else {
            return false;
        }
    }
    return true;
}

static bool put(tx_t *t, const void *data, size_t n)
{
    for (const uint8_t *p = data; n > 0;) {
        const size_t k = t->cap - t->have < n ? t->cap - t->have : n;
        memcpy(t->buf + t->have, p, k);
        t->have += k;
        p += k;
        n -= k;
        if (t->have == t->cap && !flush(t)) {
            return false;
        }
    }
    return true;
}

static void send(uint32_t gen, uint8_t kind, uint8_t id, int status, int coding, const void *data, size_t n, size_t raw)
{
    static EXT_RAM_BSS_ATTR tx_t t;             // only the server sends
    const uint16_t mtu = ble_att_mtu(s_conn);
    t.gen = gen;
    t.have = 0;
    t.cap = mtu < 23 ? 20 : mtu - 3 < 495 ? mtu - 3 : 495;      // 495 fill two radio packets
    uint8_t h[16] = {kind, id, (uint8_t)status, (uint8_t)(status >> 8), (uint8_t)coding};
    const uint32_t len[2] = {(uint32_t)n, (uint32_t)raw};
    memcpy(h + 8, len, sizeof(len));
    if (!(put(&t, h, sizeof(h)) && put(&t, data, n) && flush(&t)) && gen == s_gen) {
        // Part of it may be out: the phone would take what comes next for the rest. A new connection starts clean.
        drop(s_conn);
    }
}

// --- Requests ---

static int say(sbuf_t *out, int status, const char *error)
{
    out->len = 0;
    sb_add(out, "{\"error\":");
    sb_str(out, error);
    sb_add(out, "}");
    return status;
}

// The new firmware comes as begin, any number of data and end: the phone waits for each answer, so
// nothing piles up while flash is written.
static int update(const char *what, const char *body, size_t len, sbuf_t *out)
{
    if (api_pin_missing()) {
        return say(out, 403, "Najpierw ustaw PIN panelu, aby zaktualizować firmware.");
    }
    const char *bad = strcmp(what, "begin") == 0 ? ota_begin((size_t)strtoul(body, NULL, 10))
                      : strcmp(what, "data") == 0 ? ota_write(body, len)
                      : strcmp(what, "end") == 0  ? ota_end()
                                                  : "Nie ma takiej funkcji";
    if (bad != NULL) {
        ESP_LOGW(TAG, "update refused: %s", bad);
        ota_abort();
        return say(out, 400, bad);
    }
    if (strcmp(what, "end") == 0) {
        const api_req_t a = {.path = "restart", .query = "", .body = "{}"};
        return api_handle(&a, out);
    }
    sb_add(out, "{\"ok\":true}");
    return 200;
}

static int run(const char *path, bool post, const char *token, char *body, size_t len, sbuf_t *out)
{
    char *query = strchr(path, '?');
    if (query != NULL) {
        *query++ = '\0';
    }
    if (api_pin_set() && !api_token_ok(token) && strcmp(path, "login") != 0) {
        return say(out, 401, "Podaj PIN");
    }
    if (post && strncmp(path, "update/", 7) == 0) {
        return update(path + 7, body, len, out);
    }
    if (strcmp(path, "sync") == 0) {
        s_live = query != NULL && strstr(query, "live=1") != NULL;
    }
    const api_req_t a = {.path = path, .query = query != NULL ? query : "", .body = post ? body : NULL};
    return api_handle(&a, out);
}

static void answer(uint32_t gen)
{
    uint16_t head;
    memcpy(&head, s_ask.buf + 2, sizeof(head));
    const uint8_t id = s_ask.buf[1];
    const size_t len = s_ask.need - ASK_HEAD - head;
    // The body moves one byte on: that place ends the head, and the byte after the body ends it.
    char *what = (char *)s_ask.buf + ASK_HEAD;
    char *body = what + head + 1;
    memmove(body, body - 1, len);
    body[-1] = '\0';
    body[len] = '\0';
    char *token = strchr(what, '\n');
    if (token != NULL) {
        *token++ = '\0';
    }
    const bool post = strncmp(what, "POST ", 5) == 0;
    char *path = strchr(what, ' ');
    sbuf_t out = {0};
    int status;
    if (token == NULL || path == NULL) {
        status = say(&out, 400, "Złe zapytanie");
    } else if (strncmp(++path, "/api/", 5) == 0) {
        status = run(path + 5, post, token, body, len, &out);
    } else {
        status = say(&out, 404, "Nie ma takiej funkcji");
    }
    s_ask.have = s_ask.need = 0;
    s_ask.busy = false;                         // from here on nothing of the request is used
    if (out.p == NULL || out.bad) {
        sb_free(&out);
        send(gen, KIND_ANSWER, id, 503, PLAIN, "{}", 2, 2);
        return;
    }
    uint8_t *small = NULL;
    uint32_t *table = NULL;
    size_t n = 0;
    if (out.len >= PACK_FROM) {
        const size_t cap = out.len - out.len / 8;
        small = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
        table = heap_caps_malloc(LZ_TABLE * sizeof(*table), MALLOC_CAP_SPIRAM);
        n = small != NULL && table != NULL ? lz_pack((const uint8_t *)out.p, out.len, small, cap, table) : 0;
        free(table);
    }
    send(gen, KIND_ANSWER, id, status, n > 0 ? LZ4 : PLAIN, n > 0 ? small : (const uint8_t *)out.p, n > 0 ? n : out.len, out.len);
    free(small);
    sb_free(&out);
}

// --- The server's task: requests, news, the advertisement, on and off ---

static void name_of(char out[NAME_FIT + 1])
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    strlcpy(out, "Wayven Multi Mesh", NAME_FIT + 1);
    if (d != NULL) {
        dev_cfg_get(d);
        size_t n = strlen(d->ap_ssid);
        n = n > NAME_FIT ? NAME_FIT : n;
        while (n > 0 && ((uint8_t)d->ap_ssid[n] & 0xC0) == 0x80) {
            n--;                                // not in the middle of a letter
        }
        if (n > 0) {
            memcpy(out, d->ap_ssid, n);
            out[n] = '\0';
        }
        free(d);
    }
}

static void advertise(bool open)
{
    ble_gap_adv_stop();
    ble_hs_cfg.sm_sec_lvl = open ? 0 : 1;       // 1: the stack refuses every new pairing by itself
    char name[NAME_FIT + 1];
    name_of(name);
    ble_svc_gap_device_name_set(name);
    const struct ble_hs_adv_fields a = {.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP, .uuids128 = &U_SERVICE, .num_uuids128 = 1,
                                        .uuids128_is_complete = 1};
    const uint8_t ours[] = {0xFF, 0xFF, open};  // 0xFFFF: no company
    const struct ble_hs_adv_fields r = {.name = (const uint8_t *)name, .name_len = (uint8_t)strlen(name), .name_is_complete = 1,
                                        .mfg_data = ours, .mfg_data_len = sizeof(ours)};
    const struct ble_gap_adv_params p = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                         .itvl_min = BLE_GAP_ADV_ITVL_MS(open ? 100 : 300), .itvl_max = BLE_GAP_ADV_ITVL_MS(open ? 150 : 400)};
    if (ble_gap_adv_set_fields(&a) == 0 && ble_gap_adv_rsp_set_fields(&r) == 0 &&
        ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &p, on_gap, NULL) == 0) {
        s_adv_open = open;
    }
}

void ble_store_config_init(void);

static bool raise_stack(void)
{
    if (nimble_port_init() != ESP_OK) {
        ESP_LOGE(TAG, "no memory for Bluetooth");
        return false;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    // Pairing without LE Secure Connections is not compiled in (CONFIG_BT_NIMBLE_SM_LEGACY). sm_sc_only
    // would also ask for a number shown on a screen, and refuse every phone.
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(SERVICES) != 0 || ble_gatts_add_svcs(SERVICES) != 0) {
        nimble_port_deinit();
        return false;
    }
    ble_att_set_preferred_mtu(517);
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    return true;
}

// The controller reads and writes its calibration in flash: not from this task, its stack is in PSRAM.
static void start_job(void *arg)
{
    *(bool *)arg = raise_stack();
}

static bool stack_start(void)
{
    bool ok = false;
    s_unsynced_us = esp_timer_get_time();
    mesh_store_run(start_job, &ok);
    s_runs = ok;
    return ok;
}

static void deinit_job(void *arg)
{
    nimble_port_deinit();
}

static void stack_stop(void)
{
    s_runs = false;                     // first: Wi-Fi comes back when it was off
    s_synced = false;
    ble_gap_adv_stop();
    if (s_conn != BLE_HS_CONN_HANDLE_NONE) {
        drop(s_conn);
        for (int i = 0; i < 40 && s_conn != BLE_HS_CONN_HANDLE_NONE; i++) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
    if (nimble_port_stop() == 0) {
        xSemaphoreTake(s_stopped, portMAX_DELAY);
        mesh_store_run(deinit_job, NULL);
    }
    s_adv_open = -1;
}

// Something changed: the app then asks for it with "sync". Messages at once; nodes only when somebody
// looks at them, and not too often, as each one wakes the phone.
static void news(void)
{
    static uint32_t msgs;
    static uint32_t all;
    static uint32_t gen;
    static int64_t at;
    const uint32_t m = mesh_svc_msg_version() + mesh_store_version();
    const uint32_t a = mesh_svc_version();
    const int64_t now = esp_timer_get_time();
    if (!s_trusted || !s_listens || (gen == s_gen && msgs == m && !(s_live && all != a && now - at > LIVE_MS * 1000LL))) {
        return;
    }
    gen = s_gen;
    msgs = m;
    all = a;
    at = now;
    char t[32];
    const int n = snprintf(t, sizeof(t), "{\"m\":%u,\"v\":%u}", (unsigned)m, (unsigned)a);
    send(s_gen, KIND_NEWS, 0, 200, PLAIN, t, (size_t)n, (size_t)n);
}

// Bluetooth takes 33 kB of internal RAM. The tables of two slow profiles need what is left, or their
// decoders fall behind: they may take more of it then. 32 kB of what stays free are for DMA only.
static void share_ram(bool runs)
{
    mesh_modem_reserve(runs ? 36000 : 62000);
}

static void server_task(void *arg)
{
    s_task = xTaskGetCurrentTaskHandle();       // the stack calls before the creator of this task goes on
    bool runs = wanted() && stack_start();
    share_ram(runs);
    xSemaphoreGive(s_started);
    while (true) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(NEWS_MS));
        if (s_ask.busy) {
            answer(s_gen);
        }
        if (s_apply) {
            s_apply = false;
            const bool want = wanted();
            if (want != runs) {
                vTaskDelay(pdMS_TO_TICKS(700));         // the answer to the page goes out first
                if (runs) {
                    stack_stop();
                    runs = false;
                } else {
                    runs = stack_start();
                }
                share_ram(runs);
            }
            s_adv_open = -1;                            // the name may be another one
        }
        if (!runs || !s_synced) {
            s_forget = s_forget && runs;
            continue;
        }
        if (s_forget) {
            static struct ble_npl_event ev;
            ble_npl_event_init(&ev, forget_event, NULL);
            ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &ev);     // writes flash: in the stack's own task
            for (int i = 0; i < 40 && s_forget; i++) {
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
        const uint16_t conn = s_conn;
        if (conn == BLE_HS_CONN_HANDLE_NONE) {
            const bool open = window_open();
            if (s_adv_open != open) {
                advertise(open);
            }
        } else if (!s_trusted && esp_timer_get_time() - s_since_us > SECURE_S * 1000000LL) {
            drop(conn);
        } else {
            news();
        }
    }
}

// --- For the others ---

void ble_start(void)
{
    s_stopped = xSemaphoreCreateBinary();
    s_started = xSemaphoreCreateBinary();
    s_ask.buf = heap_caps_malloc(ASK_MAX + 2, MALLOC_CAP_SPIRAM);
    if (s_stopped == NULL || s_started == NULL || s_ask.buf == NULL ||
        xTaskCreatePinnedToCoreWithCaps(server_task, "ble_page", 9216, NULL, 2, &s_task, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "no memory for the server");
        s_task = NULL;
        share_ram(false);
        return;
    }
    xSemaphoreTake(s_started, pdMS_TO_TICKS(3000));
}

void ble_apply(void)
{
    s_apply = true;
    if (s_task != NULL) {
        xTaskNotifyGive(s_task);
    }
}

bool ble_runs(void)
{
    return s_runs && (s_synced || esp_timer_get_time() - s_unsynced_us < STUCK_S * 1000000LL);
}

void ble_pair_open(void)
{
    s_open_until = esp_timer_get_time() + OPEN_S * 1000000LL;
    if (s_task != NULL) {
        xTaskNotifyGive(s_task);
    }
}

void ble_forget(void)
{
    s_forget = true;
    if (s_task != NULL) {
        xTaskNotifyGive(s_task);
    }
}

void ble_forget_now(void)
{
    ble_forget();
    for (int i = 0; i < 60 && s_forget && s_task != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void ble_json(sbuf_t *b)
{
    int phones = 0;
    if (s_synced) {
        ble_store_util_count(BLE_STORE_OBJ_TYPE_PEER_SEC, &phones);
    }
    const int64_t left = s_open_until - esp_timer_get_time();
    sb_addf(b, "\"bt\":{\"on\":%s,\"linked\":%s,\"phones\":%d,\"open_s\":%d}", wanted() ? "true" : "false", s_trusted ? "true" : "false", phones,
            left > 0 ? (int)(left / 1000000) + 1 : 0);
}
