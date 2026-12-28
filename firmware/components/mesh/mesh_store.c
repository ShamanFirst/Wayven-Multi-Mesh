#include "mesh_store.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "flog.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#define NAMESPACE  "mesh"
#define INDEX_MAX  7000             // messages the index can hold; the log holds about as many short ones
#define CONVS_MAX  160
#define MARKS_MAX  1000             // deletions that are kept when the log goes round

enum { REC_MSG = 1, REC_READ, REC_DEL_CONV, REC_DEL_MSG, REC_AIR, REC_NODE, REC_NODE_GONE, REC_SPAM };

static const char *TAG = "mesh_store";

// --- Work on a stack in internal RAM ---

static TaskHandle_t s_worker;
static SemaphoreHandle_t s_run_lock;
static SemaphoreHandle_t s_run_done;
static void (*s_fn)(void *);
static void *s_arg;

static void worker(void *arg)
{
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        s_fn(s_arg);
        xSemaphoreGive(s_run_done);
    }
}

void mesh_store_run(void (*fn)(void *), void *arg)
{
    if (s_worker == NULL || xTaskGetCurrentTaskHandle() == s_worker) {
        fn(arg);
        return;
    }
    xSemaphoreTake(s_run_lock, portMAX_DELAY);
    s_fn = fn;
    s_arg = arg;
    xTaskNotifyGive(s_worker);
    xSemaphoreTake(s_run_done, portMAX_DELAY);
    xSemaphoreGive(s_run_lock);
}

// --- NVS ---

typedef struct {
    const char *key;
    const void *data;
    size_t len;
    bool ok;
} nvs_job_t;

static void nvs_job(void *arg)
{
    nvs_job_t *j = arg;
    nvs_handle_t h;
    if (nvs_open(NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    esp_err_t err = j->len > 0 ? nvs_set_blob(h, j->key, j->data, j->len) : nvs_erase_key(h, j->key);
    err = err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
    j->ok = err == ESP_OK && nvs_commit(h) == ESP_OK;
    if (!j->ok) {
        ESP_LOGE(TAG, "record %s: %s", j->key, esp_err_to_name(err));
    }
    nvs_close(h);
}

bool mesh_store_write(const char *key, const void *data, size_t len)
{
    nvs_job_t j = {.key = key, .data = data, .len = len};
    mesh_store_run(nvs_job, &j);
    return j.ok;
}

// Reading stops the cache for a moment as well, so it needs the same stack.
typedef struct {
    const char *key;
    void *buf;
    size_t len;
    bool missing;
} nvs_read_t;

static void nvs_read_job(void *arg)
{
    nvs_read_t *j = arg;
    nvs_handle_t h;
    const size_t cap = j->len;
    j->len = 0;
    esp_err_t err = nvs_open(NAMESPACE, NVS_READONLY, &h);
    if (err == ESP_OK) {
        size_t len = 0;
        err = nvs_get_blob(h, j->key, NULL, &len);
        if (err == ESP_OK && j->buf != NULL) {
            // A newer program may have stored more: what this one knows is at the beginning.
            uint8_t *all = len > cap ? heap_caps_malloc(len, MALLOC_CAP_SPIRAM) : j->buf;
            err = all == NULL ? ESP_ERR_NO_MEM : nvs_get_blob(h, j->key, all, &len);
            j->len = err != ESP_OK ? 0 : len < cap ? len : cap;
            if (all != j->buf) {
                memcpy(j->buf, all, j->len);
                free(all);
            }
        }
        nvs_close(h);
    }
    j->missing = err == ESP_ERR_NVS_NOT_FOUND;
}

size_t mesh_store_read(const char *key, void *buf, size_t cap)
{
    nvs_read_t j = {.key = key, .buf = buf, .len = cap};
    mesh_store_run(nvs_read_job, &j);
    return j.len;
}

bool mesh_store_missing(const char *key)
{
    nvs_read_t j = {.key = key};
    mesh_store_run(nvs_read_job, &j);
    return j.missing;
}

// --- Logs ---

static flog_t s_msgs;
static flog_t s_nodes;

typedef struct {
    flog_t *log;
    uint8_t type;
    const void *data;
    size_t len;
    uint32_t pos;
} append_job_t;

static void append_job(void *arg)
{
    append_job_t *j = arg;
    j->pos = flog_append(j->log, j->type, j->data, j->len);
}

static uint32_t append(flog_t *log, uint8_t type, const void *data, size_t len)
{
    append_job_t j = {.log = log, .type = type, .data = data, .len = len, .pos = FLOG_NONE};
    mesh_store_run(append_job, &j);
    return j.pos;
}

// --- Messages ---

// A message in the log: this, then the sender's name and the text, without their ends.
typedef struct __attribute__((packed)) {
    uint8_t net;
    uint8_t status;
    uint8_t flags;
    uint8_t bits;                   // 1 private, 2 unread when stored
    uint32_t uid;
    uint32_t time;
    uint32_t peer;
    uint32_t packet;
    uint32_t mc_time;
    uint32_t reply;
    uint32_t conv;
    int16_t rssi;
    int8_t snr;
    uint8_t hops;
    uint8_t chan;
    uint8_t who_len;
    uint8_t text_len;
} msg_rec_t;

typedef struct __attribute__((packed)) {
    uint8_t net;
    uint8_t direct;                 // REC_SPAM: what was found
    uint32_t conv;
    uint32_t uid;                   // read or deleted up to this one
} mark_rec_t;

typedef struct {
    uint32_t uid;
    uint32_t conv;
    uint32_t pos;                   // in the log, FLOG_NONE: deleted
    uint8_t net;
    uint8_t direct;
    uint8_t counts;                 // a received message that can be unread
    uint8_t marks;                  // SPAM_*
} index_t;

typedef struct {
    uint32_t key;
    uint32_t last_uid;
    uint32_t show_uid;              // the newest one that is not hidden
    uint32_t read_uid;
    uint32_t gone_uid;              // deleted up to here
    int32_t count;
    int32_t unread;
    uint8_t net;
    uint8_t direct;
    uint8_t used;
} conv_rec_t;

static index_t *s_index;            // in the order of arrival, round and round
static uint32_t s_first, s_count;
static conv_rec_t *s_convs;
static uint32_t s_uid[MESH_NETS];
static SemaphoreHandle_t s_lock;    // index and conversations
static volatile uint32_t s_version;
static int s_marks;                 // deletions in the log
static bool s_done, s_good;
static uint8_t s_air[16];
static size_t s_air_len;
static spam_list_t *s_list;         // the owner's list, never NULL once the store runs

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static index_t *entry(uint32_t i)
{
    return &s_index[(s_first + i) % INDEX_MAX];
}

// Place of a message in the index. Uids of a network only grow, so the newest are looked at first.
static index_t *find(mesh_net_t net, uint32_t uid)
{
    for (uint32_t i = s_count; i-- > 0;) {
        index_t *e = entry(i);
        if (e->net == net) {
            if (e->uid == uid) {
                return e;
            }
            if (e->uid < uid) {
                return NULL;
            }
        }
    }
    return NULL;
}

static conv_rec_t *conv_get(mesh_net_t net, bool direct, uint32_t key, bool make)
{
    conv_rec_t *pick = NULL;
    for (int i = 0; i < CONVS_MAX; i++) {
        conv_rec_t *c = &s_convs[i];
        if (c->used && c->net == net && c->direct == direct && c->key == key) {
            return c;
        }
        // A free place, else the conversation that is empty or quiet for longest.
        if (pick == NULL || (pick->used && (!c->used || (pick->count > 0 && c->count == 0) ||
                                           ((pick->count > 0) == (c->count > 0) && c->last_uid < pick->last_uid)))) {
            pick = c;
        }
    }
    if (!make) {
        return NULL;
    }
    *pick = (conv_rec_t){.key = key, .net = (uint8_t)net, .direct = direct, .used = 1};
    return pick;
}

static bool hidden(const index_t *e)
{
    return spam_hides(&s_list->cfg, e->marks);
}

// The newest message of a conversation that is to be seen.
static uint32_t newest_shown(const conv_rec_t *c)
{
    for (uint32_t i = s_count; i-- > 0;) {
        const index_t *e = entry(i);
        if (e->net == c->net && e->direct == c->direct && e->conv == c->key && e->pos != FLOG_NONE && !hidden(e)) {
            return e->uid;
        }
    }
    return 0;
}

static void set_marks(index_t *e, uint8_t marks)
{
    const bool was = hidden(e);
    e->marks = marks;
    const bool is = hidden(e);
    conv_rec_t *c = was != is && e->pos != FLOG_NONE ? conv_get((mesh_net_t)e->net, e->direct, e->conv, false) : NULL;
    if (c == NULL) {
        return;
    }
    if (e->counts && e->uid > c->read_uid) {
        c->unread += is ? -1 : 1;
    }
    if (!is) {
        c->show_uid = e->uid > c->show_uid ? e->uid : c->show_uid;
    } else if (e->uid == c->show_uid) {
        c->show_uid = newest_shown(c);
    }
}

// Counts everything again, after a change of the settings that may show or hide any message.
static void recount(void)
{
    for (int i = 0; i < CONVS_MAX; i++) {
        s_convs[i].unread = 0;
        s_convs[i].show_uid = 0;
    }
    for (uint32_t i = 0; i < s_count; i++) {
        const index_t *e = entry(i);
        conv_rec_t *c = e->pos != FLOG_NONE && !hidden(e) ? conv_get((mesh_net_t)e->net, e->direct, e->conv, false) : NULL;
        if (c != NULL) {
            c->unread += e->counts && e->uid > c->read_uid;
            c->show_uid = e->uid > c->show_uid ? e->uid : c->show_uid;
        }
    }
}

static void forget(index_t *e)
{
    if (e->pos == FLOG_NONE) {
        return;
    }
    conv_rec_t *c = conv_get((mesh_net_t)e->net, e->direct, e->conv, false);
    if (c != NULL) {
        c->count--;
        if (e->counts && e->uid > c->read_uid && !hidden(e)) {
            c->unread--;
        }
    }
    e->pos = FLOG_NONE;
}

static void drop_first(void)
{
    forget(entry(0));
    s_first = (s_first + 1) % INDEX_MAX;
    s_count--;
}

// What the owner's list says about a stored message; `words` is what follows the record: the name, then the text.
static uint8_t listed(const msg_rec_t *r, const uint8_t *words)
{
    if (r->status != MESH_ST_RECEIVED || s_list->cfg.count == 0) {
        return 0;
    }
    char who[34];
    char text[MESH_TEXT_MAX];
    const size_t n = r->who_len < sizeof(who) ? r->who_len : sizeof(who) - 1;
    const size_t k = r->text_len < sizeof(text) ? r->text_len : sizeof(text) - 1;
    memcpy(who, words, n);
    who[n] = '\0';
    memcpy(text, words + r->who_len, k);
    text[k] = '\0';
    const spam_msg_t m = {.net = r->net, .direct = r->bits & 1, .peer = r->peer, .who = who, .text = text};
    return spam_listed(s_list, &m);
}

static void index_add(uint32_t pos, const msg_rec_t *r, const uint8_t *words)
{
    index_t *e = find((mesh_net_t)r->net, r->uid);
    if (e != NULL) {
        if (e->pos != FLOG_NONE) {
            e->pos = pos;                       // a newer copy of the same message
        }
        return;
    }
    conv_rec_t *c = conv_get((mesh_net_t)r->net, r->bits & 1, r->conv, true);
    if (r->uid <= c->gone_uid) {
        return;
    }
    if (s_count == INDEX_MAX) {
        drop_first();
    }
    const index_t add = {.uid = r->uid, .conv = r->conv, .pos = pos, .net = r->net, .direct = r->bits & 1,
                         .counts = (r->bits & 2) != 0, .marks = listed(r, words)};
    // Uids of a network stay in order, also after a start that found only the later copy of a message.
    index_t *at = entry(s_count++);
    for (uint32_t i = s_count - 1; i-- > 0;) {
        index_t *e2 = entry(i);
        if (e2->net == r->net) {
            if (e2->uid < r->uid) {
                break;
            }
            *at = *e2;
            at = e2;
        }
    }
    *at = add;
    c->count++;
    c->last_uid = r->uid > c->last_uid ? r->uid : c->last_uid;
    if (!hidden(&add)) {
        c->unread += (r->bits & 2) && r->uid > c->read_uid;
        c->show_uid = r->uid > c->show_uid ? r->uid : c->show_uid;
    }
    s_uid[r->net] = r->uid > s_uid[r->net] ? r->uid : s_uid[r->net];
}

static void mark_read(const mark_rec_t *r)
{
    conv_rec_t *c = conv_get((mesh_net_t)r->net, r->direct, r->conv, true);
    c->read_uid = r->uid > c->read_uid ? r->uid : c->read_uid;
    c->unread = 0;
    for (uint32_t i = s_count; i-- > 0;) {
        const index_t *e = entry(i);
        if (e->net == r->net && e->uid <= c->read_uid) {
            break;
        }
        c->unread += e->net == r->net && e->direct == r->direct && e->conv == r->conv && e->counts && e->pos != FLOG_NONE && !hidden(e);
    }
}

static void delete_conv(const mark_rec_t *r)
{
    for (uint32_t i = 0; i < s_count; i++) {
        index_t *e = entry(i);
        if (e->net == r->net && e->direct == r->direct && e->conv == r->conv && e->uid <= r->uid) {
            forget(e);
        }
    }
    conv_rec_t *c = conv_get((mesh_net_t)r->net, r->direct, r->conv, true);
    c->gone_uid = r->uid > c->gone_uid ? r->uid : c->gone_uid;
    s_uid[r->net] = r->uid > s_uid[r->net] ? r->uid : s_uid[r->net];
}

static void on_record(void *ctx, uint32_t pos, uint8_t type, const void *data, size_t len)
{
    mark_rec_t m;
    if (type == REC_MSG && len >= sizeof(msg_rec_t)) {
        msg_rec_t r;
        memcpy(&r, data, sizeof(r));
        if (r.net < MESH_NETS && sizeof(r) + r.who_len + r.text_len == len) {
            index_add(pos, &r, (const uint8_t *)data + sizeof(r));
        }
    } else if (type == REC_AIR && len <= sizeof(s_air)) {
        memcpy(s_air, data, len);
        s_air_len = len;
    } else if (len == sizeof(m)) {
        memcpy(&m, data, sizeof(m));
        if (m.net >= MESH_NETS) {
            return;
        }
        s_marks += type == REC_DEL_CONV || type == REC_DEL_MSG;
        if (type == REC_READ) {
            mark_read(&m);
        } else if (type == REC_DEL_CONV) {
            delete_conv(&m);
        } else if (type == REC_DEL_MSG) {
            index_t *e = find((mesh_net_t)m.net, m.uid);
            if (e != NULL) {
                forget(e);
            }
        } else if (type == REC_SPAM) {
            index_t *e = find((mesh_net_t)m.net, m.uid);
            if (e != NULL) {
                set_marks(e, (uint8_t)((e->marks & ~SPAM_AUTO) | (m.direct & SPAM_AUTO)));
            }
        }
    }
}

uint32_t mesh_store_chan_key(uint8_t hash, const char *name, uint8_t flags)
{
    uint32_t h = 2166136261u;
    for (const char *p = name; *p != '\0'; p++) {
        h = (h ^ (uint8_t)*p) * 16777619u;
    }
    if (flags & MESH_MSG_SECOND) {
        h = (h ^ (0x100u | MESH_MSG_PRESET(flags))) * 16777619u;
    }
    return (h & 0xFFFFFF00u) | hash;
}

uint32_t mesh_store_conv(const mesh_msg_t *m)
{
    return m->direct ? m->peer : mesh_store_chan_key(m->chan, m->chan_name, m->flags);
}

uint32_t mesh_store_last_uid(mesh_net_t net)
{
    return s_uid[net];
}

uint32_t mesh_store_version(void)
{
    return s_version;
}

static bool put_mark(uint8_t type, mesh_net_t net, uint8_t direct, uint32_t key, uint32_t uid);

bool mesh_store_put(mesh_net_t net, const mesh_msg_t *m)
{
    uint8_t buf[sizeof(msg_rec_t) + sizeof(m->who) + sizeof(m->text)];
    const size_t who = strnlen(m->who, sizeof(m->who));
    const size_t text = strnlen(m->text, sizeof(m->text));
    const msg_rec_t r = {
        .net = (uint8_t)net, .status = m->status, .flags = m->flags,
        .bits = (uint8_t)((m->direct ? 1 : 0) | (m->status == MESH_ST_RECEIVED && !(m->flags & MESH_MSG_REACTION) ? 2 : 0)),
        .uid = m->uid, .time = m->time, .peer = m->peer, .packet = m->packet, .mc_time = m->mc_time, .reply = m->reply,
        .conv = mesh_store_conv(m), .rssi = m->rssi, .snr = m->snr, .hops = m->hops, .chan = m->chan,
        .who_len = (uint8_t)who, .text_len = (uint8_t)text,
    };
    memcpy(buf, &r, sizeof(r));
    memcpy(buf + sizeof(r), m->who, who);
    memcpy(buf + sizeof(r) + who, m->text, text);
    lock();
    const uint32_t pos = append(&s_msgs, REC_MSG, buf, sizeof(r) + who + text);
    if (pos != FLOG_NONE) {
        index_add(pos, &r, buf + sizeof(r));
        if (m->marks & SPAM_AUTO) {                 // right after it: nobody sees the message in between
            put_mark(REC_SPAM, net, m->marks & SPAM_AUTO, r.conv, m->uid);
        }
        s_version++;
    }
    unlock();
    return pos != FLOG_NONE;
}

static bool load(const index_t *e, mesh_msg_t *m)
{
    size_t len;
    const uint8_t *d = e->pos != FLOG_NONE ? flog_get(&s_msgs, e->pos, REC_MSG, &len) : NULL;
    msg_rec_t r;
    if (d == NULL || len < sizeof(r)) {
        return false;
    }
    memcpy(&r, d, sizeof(r));
    if (r.uid != e->uid || r.net != e->net || sizeof(r) + r.who_len + r.text_len != len || r.who_len >= sizeof(m->who) ||
        r.text_len >= sizeof(m->text)) {
        return false;
    }
    memset(m, 0, sizeof(*m));
    m->uid = r.uid;
    m->time = r.time;
    m->peer = r.peer;
    m->packet = r.packet;
    m->mc_time = r.mc_time;
    m->reply = r.reply;
    m->flags = r.flags;
    m->rssi = r.rssi;
    m->snr = r.snr;
    m->hops = r.hops;
    m->status = r.status;
    m->direct = r.bits & 1;
    m->marks = e->marks;
    m->chan = r.chan;
    memcpy(m->who, d + sizeof(r), r.who_len);
    memcpy(m->text, d + sizeof(r) + r.who_len, r.text_len);
    return true;
}

bool mesh_store_msg(mesh_net_t net, uint32_t uid, mesh_msg_t *out)
{
    lock();
    const index_t *e = find(net, uid);
    const bool ok = e != NULL && load(e, out);
    unlock();
    return ok;
}

int mesh_store_convs(mesh_net_t net, mesh_conv_t *out, int max)
{
    int n = 0;
    lock();
    for (int i = 0; i < CONVS_MAX; i++) {
        const conv_rec_t *c = &s_convs[i];
        if (!c->used || c->net != net || c->count <= 0 || (n == max && out[n - 1].last_uid >= c->last_uid)) {
            continue;
        }
        int at = n < max ? n++ : n - 1;
        for (; at > 0 && out[at - 1].last_uid < c->last_uid; at--) {
            out[at] = out[at - 1];
        }
        out[at] = (mesh_conv_t){.direct = c->direct, .key = c->key, .last_uid = c->last_uid, .show_uid = c->show_uid, .read_uid = c->read_uid,
                                .count = c->count, .unread = c->unread};
    }
    unlock();
    return n;
}

int mesh_store_page(mesh_net_t net, bool direct, uint32_t key, uint32_t before, uint32_t *uids, int max)
{
    int n = 0;
    lock();
    for (uint32_t i = s_count; i-- > 0 && n < max;) {
        const index_t *e = entry(i);
        if (e->net == net && e->direct == direct && e->conv == key && e->pos != FLOG_NONE && (before == 0 || e->uid < before)) {
            uids[n++] = e->uid;
        }
    }
    unlock();
    return n;
}

static bool contains(const uint8_t *hay, size_t len, const char *needle, size_t n)
{
    for (size_t i = 0; i + n <= len; i++) {
        size_t k = 0;
        while (k < n && tolower(hay[i + k]) == tolower((unsigned char)needle[k])) {
            k++;
        }
        if (k == n) {
            return true;
        }
    }
    return false;
}

int mesh_store_search(mesh_net_t net, const char *text, uint32_t before, uint32_t *uids, int max)
{
    const size_t want = strlen(text);
    int n = 0;
    uint32_t i = s_count;
    while (n < max) {
        // In pieces, so that a message that comes in meanwhile does not wait for the whole log.
        lock();
        i = i < s_count ? i : s_count;
        for (int k = 0; k < 200 && i > 0 && n < max; k++) {
            const index_t *e = entry(--i);
            size_t len;
            const uint8_t *d;
            if (e->net == net && e->pos != FLOG_NONE && (before == 0 || e->uid < before) &&
                (want == 0 || ((d = flog_get(&s_msgs, e->pos, REC_MSG, &len)) != NULL && len > sizeof(msg_rec_t) &&
                contains(d + sizeof(msg_rec_t), len - sizeof(msg_rec_t), text, want)))) {
                uids[n++] = e->uid;
            }
        }
        unlock();
        if (i == 0) {
            break;
        }
        vTaskDelay(1);
    }
    return n;
}

static bool put_mark(uint8_t type, mesh_net_t net, uint8_t direct, uint32_t key, uint32_t uid)
{
    const mark_rec_t r = {.net = (uint8_t)net, .direct = direct, .conv = key, .uid = uid};
    const uint32_t pos = append(&s_msgs, type, &r, sizeof(r));
    if (pos != FLOG_NONE) {
        on_record(NULL, pos, type, &r, sizeof(r));
        s_version++;
    }
    return pos != FLOG_NONE;
}

bool mesh_store_read_mark(mesh_net_t net, bool direct, uint32_t key)
{
    lock();
    const conv_rec_t *c = conv_get(net, direct, key, false);
    const bool ok = c == NULL || c->unread == 0 || put_mark(REC_READ, net, direct, key, c->last_uid);
    unlock();
    return ok;
}

bool mesh_store_delete_conv(mesh_net_t net, bool direct, uint32_t key, uint32_t upto)
{
    lock();
    const uint32_t uid = upto != 0 && upto < s_uid[net] ? upto : s_uid[net];
    const conv_rec_t *c = conv_get(net, direct, key, false);
    const bool ok = uid == 0 || (c != NULL && c->gone_uid >= uid) || put_mark(REC_DEL_CONV, net, direct, key, uid);
    unlock();
    return ok;
}

bool mesh_store_delete_msg(mesh_net_t net, uint32_t uid)
{
    lock();
    const index_t *e = find(net, uid);
    const bool ok = uid != 0 && uid <= s_uid[net] && put_mark(REC_DEL_MSG, net, e != NULL && e->direct, e != NULL ? e->conv : 0, uid);
    unlock();
    return ok;
}

typedef struct {
    mark_rec_t *rec;
    uint8_t *type;
    int n;
    int max;
    bool spam;                      // these too
} marks_t;

static void on_mark(void *ctx, uint32_t pos, uint8_t type, const void *data, size_t len)
{
    marks_t *l = ctx;
    if ((type == REC_DEL_CONV || type == REC_DEL_MSG || (type == REC_SPAM && l->spam)) && len == sizeof(mark_rec_t) && l->n < l->max) {
        memcpy(&l->rec[l->n], data, len);
        l->type[l->n++] = type;
    }
}

int mesh_store_gone(uint32_t *since, mesh_gone_t *out, int max, bool *more)
{
    int n = 0;
    *more = true;
    marks_t l = {.max = MESH_GONE_SECTOR, .spam = true};
    l.rec = heap_caps_malloc(MESH_GONE_SECTOR * (sizeof(*l.rec) + 1), MALLOC_CAP_SPIRAM);
    l.type = l.rec != NULL ? (uint8_t *)(l.rec + MESH_GONE_SECTOR) : NULL;
    while (l.rec != NULL && *more && n + MESH_GONE_SECTOR <= max) {
        l.n = 0;
        lock();                         // sector by sector: a message that comes in meanwhile does not wait long
        *more = flog_walk(&s_msgs, since, on_mark, &l);
        unlock();
        for (int i = 0; i < l.n; i++) {
            const mark_rec_t *r = &l.rec[i];
            if (r->net < MESH_NETS) {
                const bool spam = l.type[i] == REC_SPAM;
                out[n++] = (mesh_gone_t){.uid = r->uid, .key = r->conv, .net = r->net, .conv = l.type[i] == REC_DEL_CONV, .direct = !spam && r->direct != 0,
                                         .spam = spam, .found = spam ? r->direct : 0};
            }
        }
    }
    *more = *more && l.rec != NULL;
    free(l.rec);
    return n;
}

static void prepare_job(void *arg)
{
    flog_prepare(arg);
}

// The oldest sector goes. A phone that was away for long has yet to hear what was deleted, and a deleted message
// that was stored twice must not come back: so deletions move to the front of the log.
static void prepare_msgs(void)
{
    marks_t l = {.max = MESH_GONE_SECTOR};
    l.rec = s_msgs.seq >= s_msgs.sectors ? heap_caps_malloc(MESH_GONE_SECTOR * (sizeof(*l.rec) + 1), MALLOC_CAP_SPIRAM) : NULL;
    if (l.rec != NULL) {
        l.type = (uint8_t *)(l.rec + MESH_GONE_SECTOR);
        uint32_t at = (s_msgs.seq + 1 - s_msgs.sectors) * FLOG_SECTOR;
        flog_walk(&s_msgs, &at, on_mark, &l);
    }
    mesh_store_run(prepare_job, &s_msgs);
    s_marks -= l.n;
    for (int i = s_marks + l.n > MARKS_MAX ? s_marks + l.n - MARKS_MAX : 0; i < l.n; i++) {
        const mark_rec_t *r = &l.rec[i];
        const conv_rec_t *c = r->net < MESH_NETS ? conv_get((mesh_net_t)r->net, r->direct, r->conv, false) : NULL;
        // Not when the conversation was deleted later on, with this in it.
        if (c != NULL && (l.type[i] == REC_DEL_CONV ? r->uid < c->gone_uid : r->uid <= c->gone_uid)) {
            continue;
        }
        s_marks += append(&s_msgs, l.type[i], r, sizeof(*r)) != FLOG_NONE;
    }
    free(l.rec);
}

// --- Spam ---

void mesh_store_spam_get(spam_cfg_t *out)
{
    lock();
    *out = s_list->cfg;
    unlock();
}

void mesh_store_spam_mode(bool *on, uint8_t *find, int *level)
{
    lock();
    *on = s_list->cfg.on;
    *find = s_list->cfg.find;
    *level = s_list->cfg.level;
    unlock();
}

uint32_t mesh_store_spam_crc(void)
{
    lock();
    const uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)&s_list->cfg, SPAM_CFG_SIZE(s_list->cfg.count));
    unlock();
    return crc;
}

uint8_t mesh_store_listed(const spam_msg_t *m)
{
    lock();
    const uint8_t marks = spam_listed(s_list, m);
    unlock();
    return marks;
}

uint8_t mesh_store_why(uint8_t marks)
{
    lock();
    const uint8_t why = spam_why(&s_list->cfg, marks);
    unlock();
    return why;
}

bool mesh_store_hides(uint8_t marks)
{
    return mesh_store_why(marks) != 0;
}

uint8_t mesh_store_marks(mesh_net_t net, uint32_t uid)
{
    lock();
    const index_t *e = find(net, uid);
    const uint8_t marks = e != NULL ? e->marks : 0;
    unlock();
    return marks;
}

bool mesh_store_spam_set(const spam_cfg_t *c)
{
    spam_list_t *l = heap_caps_malloc(sizeof(*l), MALLOC_CAP_SPIRAM);
    if (l == NULL || !spam_cfg_ok(c, sizeof(*c))) {
        free(l);
        return false;
    }
    spam_list_make(l, c);
    if (!mesh_store_write("spam", c, SPAM_CFG_SIZE(c->count))) {
        free(l);
        return false;
    }
    lock();
    spam_list_t *old = s_list;
    s_list = l;
    recount();
    s_version++;
    uint32_t i = s_count;
    unlock();
    free(old);
    // From the newest one down, in pieces, so that a message that comes in meanwhile does not wait: it is judged
    // with the new list already, and places only move down when the oldest go.
    while (i > 0) {
        lock();
        i = i < s_count ? i : s_count;
        for (int k = 0; k < 100 && i > 0; k++) {
            index_t *e = entry(--i);
            size_t len;
            const uint8_t *d = e->pos != FLOG_NONE ? flog_get(&s_msgs, e->pos, REC_MSG, &len) : NULL;
            msg_rec_t r;
            if (d != NULL && len >= sizeof(r)) {
                memcpy(&r, d, sizeof(r));
                if (sizeof(r) + r.who_len + r.text_len == len) {
                    set_marks(e, (uint8_t)((e->marks & SPAM_AUTO) | listed(&r, d + sizeof(r))));
                }
            }
        }
        s_version++;
        unlock();
        vTaskDelay(1);
    }
    return true;
}

bool mesh_store_mark(mesh_net_t net, uint32_t uid, uint8_t found)
{
    lock();
    const index_t *e = find(net, uid);
    const bool ok = e != NULL && e->pos != FLOG_NONE && ((e->marks & SPAM_AUTO) == found || put_mark(REC_SPAM, net, found, e->conv, uid));
    unlock();
    return ok;
}

bool mesh_store_next(uint32_t *at, mesh_net_t *net, mesh_msg_t *out)
{
    bool ok = false;
    lock();
    while (*at < s_count && !ok) {
        const index_t *e = entry((*at)++);
        ok = e->pos != FLOG_NONE && load(e, out);
        *net = (mesh_net_t)e->net;
    }
    unlock();
    return ok;
}

int mesh_store_caught(mesh_caught_t *out, int max, int *messages)
{
    int n = 0;
    *messages = 0;
    mesh_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    lock();
    uint32_t i = m != NULL ? s_count : 0;
    unlock();
    while (i > 0) {
        lock();
        i = i < s_count ? i : s_count;
        for (int k = 0; k < 200 && i > 0; k++) {
            const index_t *e = entry(--i);
            if (e->pos == FLOG_NONE || !hidden(e) || !load(e, m)) {
                continue;
            }
            (*messages)++;
            int g = 0;
            while (g < n && (out[g].net != e->net || (m->peer != 0 ? out[g].id != m->peer : out[g].id != 0 || strcmp(out[g].who, m->who) != 0))) {
                g++;
            }
            if (g == max) {
                continue;
            }
            mesh_caught_t *c = &out[g];
            if (g == n) {
                n++;
                *c = (mesh_caught_t){.net = e->net, .direct = e->direct, .id = m->peer, .uid = e->uid, .time = m->time != 0 ? m->time : m->mc_time,
                                     .via = e->net == MESH_MC && !e->direct ? m->packet : 0};
                strlcpy(c->who, m->who, sizeof(c->who));
                const size_t len = strnlen(m->text, sizeof(c->text) - 1);
                memcpy(c->text, m->text, len);
                c->text[mesh_text_cut(c->text, len)] = '\0';
            }
            c->count++;
            c->marks |= spam_why(&s_list->cfg, e->marks);
        }
        unlock();
        vTaskDelay(1);
    }
    free(m);
    return n;
}

bool mesh_store_air_put(const void *rec, size_t len)
{
    lock();
    const bool ok = len <= sizeof(s_air) && append(&s_msgs, REC_AIR, rec, len) != FLOG_NONE;
    unlock();
    return ok;
}

size_t mesh_store_air_get(void *rec, size_t cap)
{
    const size_t n = s_air_len < cap ? s_air_len : cap;
    memcpy(rec, s_air, n);
    return n;
}

// --- Nodes ---

#define PLACES (MESH_NETS * MESH_NODES_MAX)

typedef struct __attribute__((packed)) {
    uint16_t place;
    uint16_t size;                  // of the node: a longer one later starts alike
} node_rec_t;

static uint32_t *s_node_pos;        // where each place's node is stored, FLOG_NONE nowhere

static void on_node(void *ctx, uint32_t pos, uint8_t type, const void *data, size_t len)
{
    mesh_node_t *nodes = ctx;
    node_rec_t r;
    if (len < sizeof(r)) {
        return;
    }
    memcpy(&r, data, sizeof(r));
    if (r.place >= PLACES) {
        return;
    }
    memset(&nodes[r.place], 0, sizeof(mesh_node_t));
    s_node_pos[r.place] = FLOG_NONE;
    if (type == REC_NODE && sizeof(r) + r.size == len) {
        memcpy(&nodes[r.place], (const uint8_t *)data + sizeof(r), r.size < sizeof(mesh_node_t) ? r.size : sizeof(mesh_node_t));
        s_node_pos[r.place] = pos;
    }
}

void mesh_store_nodes_load(mesh_node_t *nodes)
{
    memset(nodes, 0, PLACES * sizeof(*nodes));
    flog_scan(&s_nodes, on_node, nodes);
}

bool mesh_store_node_put(int place, const mesh_node_t *n)
{
    uint8_t buf[sizeof(node_rec_t) + sizeof(*n)];
    const bool gone = n->id == 0;
    const node_rec_t r = {.place = (uint16_t)place, .size = gone ? 0 : sizeof(*n)};
    memcpy(buf, &r, sizeof(r));
    memcpy(buf + sizeof(r), n, r.size);
    const uint32_t pos = append(&s_nodes, gone ? REC_NODE_GONE : REC_NODE, buf, sizeof(r) + r.size);
    if (pos == FLOG_NONE) {
        return false;
    }
    s_node_pos[place] = gone ? FLOG_NONE : pos;
    return true;
}

bool mesh_store_prepare(const mesh_node_t *nodes)
{
    uint32_t from;
    uint32_t to;
    bool erased = false;
    if (!s_msgs.next_clean && s_msgs.map != NULL) {
        lock();
        flog_next(&s_msgs, &from, &to);
        for (uint32_t i = 0; i < s_count; i++) {
            index_t *e = entry(i);
            if (e->pos >= from && e->pos < to) {
                forget(e);
            }
        }
        while (s_count > 0 && entry(0)->pos == FLOG_NONE) {
            drop_first();
        }
        prepare_msgs();
        s_version++;
        unlock();
        erased = true;
    }
    if (!s_nodes.next_clean && s_nodes.map != NULL) {
        flog_next(&s_nodes, &from, &to);
        for (int i = 0; i < PLACES; i++) {
            if (s_node_pos[i] >= from && s_node_pos[i] < to && !mesh_store_node_put(i, &nodes[i])) {
                return erased;              // not written again: its old copy stays
            }
        }
        mesh_store_run(prepare_job, &s_nodes);
        erased = true;
    }
    return erased;
}

// --- Both ---

void mesh_store_stat(mesh_store_stat_t *out)
{
    memset(out, 0, sizeof(*out));
    lock();
    mesh_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    for (uint32_t i = 0; i < s_count; i++) {
        const index_t *e = entry(i);
        if (e->pos != FLOG_NONE) {
            out->messages++;
            if (out->oldest == 0 && m != NULL && load(e, m)) {
                out->oldest = m->time;
            }
        }
    }
    free(m);
    unlock();
    out->msg_fill = flog_fill(&s_msgs);
    out->node_fill = flog_fill(&s_nodes);
    out->msg_bytes = s_msgs.sectors * FLOG_SECTOR;
    out->erases = s_msgs.erases + s_nodes.erases;
    out->failed = s_msgs.failed + s_nodes.failed;
}

static void wipe_job(void *arg)
{
    flog_wipe(&s_msgs);
    flog_wipe(&s_nodes);
    nvs_handle_t h;
    if (nvs_open(NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
    // That only marks the records as deleted. Keys and passwords must not stay readable in a device that
    // goes to somebody else, so the whole partition is erased; the restart follows at once.
    nvs_flash_erase();
}

void mesh_store_wipe(void)
{
    mesh_store_run(wipe_job, NULL);
}

static void open_job(void *arg)
{
    *(bool *)arg = flog_open(&s_msgs, "msgs") && flog_open(&s_nodes, "nodes");
}

bool mesh_store_init(void)
{
    if (s_done) {
        return s_good;
    }
    s_done = true;
    s_lock = xSemaphoreCreateMutex();
    s_run_lock = xSemaphoreCreateMutex();
    s_run_done = xSemaphoreCreateBinary();
    s_index = heap_caps_calloc(INDEX_MAX, sizeof(*s_index), MALLOC_CAP_SPIRAM);
    s_convs = heap_caps_calloc(CONVS_MAX, sizeof(*s_convs), MALLOC_CAP_SPIRAM);
    s_node_pos = heap_caps_malloc(PLACES * sizeof(*s_node_pos), MALLOC_CAP_SPIRAM);
    if (s_lock == NULL || s_run_lock == NULL || s_run_done == NULL || s_index == NULL || s_convs == NULL || s_node_pos == NULL ||
        xTaskCreatePinnedToCore(worker, "store", 4608, NULL, 6, &s_worker, 0) != pdPASS) {
        ESP_LOGE(TAG, "no memory");
        return false;
    }
    memset(s_node_pos, 0xFF, PLACES * sizeof(*s_node_pos));
    s_first = s_count = 0;
    s_marks = 0;
    memset(s_uid, 0, sizeof(s_uid));
    // The list comes first: what it hides is not counted as unread. Settings that cannot be read hide nothing.
    s_list = heap_caps_calloc(1, sizeof(*s_list), MALLOC_CAP_SPIRAM);
    spam_cfg_t *c = heap_caps_calloc(1, sizeof(*c), MALLOC_CAP_SPIRAM);
    if (s_list == NULL || c == NULL) {
        ESP_LOGE(TAG, "no memory");
        free(c);
        return false;
    }
    if (!spam_cfg_ok(c, mesh_store_read("spam", c, sizeof(*c)))) {
        spam_defaults(c);
    }
    spam_list_make(s_list, c);
    free(c);
    bool ok = false;
    mesh_store_run(open_job, &ok);
    if (ok) {
        flog_scan(&s_msgs, on_record, NULL);
        ESP_LOGI(TAG, "%u messages in the log", (unsigned)s_count);
    }
    s_good = ok;
    return ok;
}
