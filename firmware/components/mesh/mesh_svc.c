#include "mesh_svc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_rom_crc.h"
#include "mbedtls/base64.h"
#include "mc_proto.h"
#include "mesh_crypto.h"
#include "mesh_radio.h"
#include "mesh_scan.h"
#include "mesh_store.h"
#include "mt_proto.h"

#define CLOCK_VALID      1750000000
#define SVC_CORE         0
#define SVC_PRIO         3
#define SEEN_MAX         192        // packets remembered, so a relayed copy is not taken as a new one
#define SENT_MAX         12
#define ACK_WAIT_US      (60 * 1000000LL)
#define SEND_TRIES       3          // times a private message goes out while nobody acknowledges it
#define ACKED_MAX        8
#define MEET_US          (4 * 1000000LL)        // for a node to store the key it just got
// Meshtastic's answers of a receiver that could not open a message.
#define MT_ERR_NO_CHANNEL 6
#define MT_ERR_PKI_FAILED 34
#define MT_ERR_PKI_UNKNOWN_KEY 35
#define QUIET_MAX_MS     15000      // longest wait for a free channel
#define AIR_MAX          200
#define AIR_WINDOW_US    (3600 * 1000000LL)
#define NODE_SOON_S      20         // a node's name, key or way changed: stored after this
#define NODE_LATER_S     600        // its position
#define NODE_IDLE_S      7200       // only times, levels and telemetry
#define CAL_MAX          16
#define CAL_STEP_HZ      700.0f
#define TEXT_MAX_MT      200
// The module has a plain crystal, and the power amplifier warms it: its frequency drifts while a packet
// is on the air. LongFast bears the least of it. Measured at 22 dBm, sent once: 21 of 25 texts of 110
// bytes arrived, 9 of 15 of 130 to 150 bytes, and after a pause none of 190.
#define TEXT_MAX_SF11    110
#define MT_HW_PRIVATE    255
#define MT_ROLE_MUTE     1          // a client that never relays
#define SLOT(chan)       ((chan) / MESH_CHANS_MAX)      // Meshtastic: place of the profile, 0 or 1
#define PLACE(chan)      ((chan) % MESH_CHANS_MAX)      // of the channel in the settings
#define CFG_FIRST        offsetof(mesh_net_cfg_t, preset2)      // stored in the old record

static const char *TAG = "mesh_svc";

// Meshtastic's profiles for 869.4-869.65 MHz, in the order their numbers are stored: new ones go to the
// end. LongMod is the name the network gives LongModerate's channel. Those without a frequency have as many
// places in the band as their bandwidth fits in, and the name of the main channel picks one.
static const struct {
    const char *name;
    uint8_t sf;
    uint8_t cr;
    uint32_t bw_hz;
    uint32_t freq_hz;
} s_presets[] = {{"ShortFast", 7, 1, 250000, 0},    {"ShortSlow", 8, 1, 250000, 0},  {"MediumFast", 9, 1, 250000, 0},
                 {"MediumSlow", 10, 1, 250000, 0},  {"LongFast", 11, 1, 250000, 0},  {"LongMod", 11, 4, 125000, 0},
                 {"LongSlow", 12, 4, 125000, 0},    {"NarrowFast", 7, 2, 62500, 869441650}, {"NarrowSlow", 8, 2, 62500, 869441650}};
#define PRESETS ((int)(sizeof(s_presets) / sizeof(s_presets[0])))
_Static_assert(sizeof(s_presets) / sizeof(s_presets[0]) == MESH_PRESETS, "mesh_svc.h names their number");
#define BAND_FROM_HZ 869400000u
#define BAND_HZ      250000u

// The public channel every MeshCore node knows.
static const uint8_t MC_PUBLIC_KEY[16] = {0x8b, 0x33, 0x87, 0xe9, 0xc5, 0xcd, 0xea, 0x6a,
                                          0xc9, 0xe5, 0xed, 0xba, 0xa1, 0x15, 0xcd, 0x72};

// --- State (s_lock) ---

typedef struct {
    mesh_net_cfg_t cfg[MESH_NETS];
    mesh_msg_t msg[MESH_NETS][MESH_KEEP_MAX];
    mesh_node_t node[MESH_NETS * MESH_NODES_MAX];
} state_t;

static state_t *s;                          // PSRAM
static SemaphoreHandle_t s_lock;
static uint32_t s_uid[MESH_NETS];           // newest message
static uint64_t s_dirty[MESH_NETS];         // slots to write
static bool s_dirty_cfg[MESH_NETS];
static volatile uint32_t s_version;
static volatile uint32_t s_msg_version;
static bool s_frozen;                       // wiped: nothing is stored any more
static EXT_RAM_BSS_ATTR mesh_msg_t s_news;
static mesh_net_t s_news_net;
static bool s_has_news;
static mesh_tx_t s_tx_error;
static uint32_t s_lost;

// What each place of the node lists looked like when it was stored, and when that was.
typedef struct {
    uint32_t main_crc;          // identity, name, key, way
    uint32_t pos_crc;
    uint32_t all_crc;
    uint32_t at_s;              // uptime
} node_saved_t;
static node_saved_t *s_saved;

// Packets as they came, and the day in steps.
static mesh_pk_t *s_pk;
static volatile uint32_t s_pk_seq;
static mesh_pk_t *s_pk_now;     // the one being worked on
static mesh_hist_t *s_hist;
static uint32_t s_hist_n;       // steps begun
static mesh_trace_t s_trace;
static uint32_t s_trace_id;
static int64_t s_trace_until;
static int64_t s_announced_us[MESH_NETS];

static EXT_RAM_BSS_ATTR struct {
    uint32_t mt_node;
    uint8_t mt_secret[32];
    uint8_t mt_public[32];
    uint8_t mc_seed[32];
    uint8_t mc_public[32];
} s_me;

static uint32_t s_packets[MESH_RXS];
static uint32_t s_dropped[MESH_RXS];       // good packets the full queue turned away
static uint32_t s_bad[MESH_RXS];
static uint32_t s_sent_count[MESH_NETS];
static int64_t s_heard_us[MESH_RXS];

// Shared secrets of the MeshCore nodes, made when first needed (10 ms each).
static uint8_t (*s_secret)[32];
static uint32_t *s_secret_id;

// --- Work for the service task ---

typedef enum { JOB_PACKET, JOB_TEXT, JOB_ANNOUNCE, JOB_ACK_MT, JOB_ACK_MC, JOB_ASK, JOB_TRACE_BACK, JOB_POSITION } job_kind_t;

typedef struct {
    job_kind_t kind;
    mesh_net_t net;
    lora_packet_t p;            // JOB_PACKET; JOB_ACK_MC: the payload to send
    float rssi;
    uint32_t time;
    uint32_t uid;               // JOB_TEXT
    uint32_t peer;              // JOB_ACK_*
    uint32_t packet;            // JOB_TEXT: sent this many times before
    uint8_t chan;               // JOB_PACKET: the receiver; JOB_ASK: the question
    lr_lora_cfg_t cfg;          // JOB_PACKET: what it was received with
    bool pki;
    bool local;                 // JOB_ANNOUNCE, JOB_ACK_MT: only to the nodes that hear us, not passed on
    bool fresh;                 // JOB_TEXT: as a new packet
} job_t;

// Long enough for a minute of packets while the task waits for the storage (at most 5 s
// a request) or sends a slow message: 40 x 348 bytes in PSRAM.
#define QUEUE_LEN 40
static QueueHandle_t s_queue;
static uint32_t s_queue_peak;               // most jobs waiting at once since start-up
static volatile bool s_sending;
// Records that did not reach the flash stay marked and are tried again, not before this.
#define STORE_RETRY_US (10 * 1000000LL)
static uint32_t s_store_failed;             // writes refused by NVS since start-up
static int64_t s_store_retry_us;
static TaskHandle_t s_svc_task;

typedef struct {
    mesh_net_t net;
    uint32_t uid;
    uint8_t hash[8];            // MeshCore: the packet, to notice relayed copies
    uint32_t ack;               // MeshCore: acknowledgement expected
    int64_t until;              // 0 = none expected any more
    int64_t again;              // sent once more at this time, 0 = not any more
    uint8_t tries;
    bool met;                   // we introduced ourselves to the receiver, who did not know our key
    bool fresh;                 // goes out as a new packet next time
} sent_t;
static EXT_RAM_BSS_ATTR sent_t s_sent[SENT_MAX];
static unsigned s_sent_next;

// Packets acknowledged last (Meshtastic): a sender that missed the answer repeats its packet and gets
// the answer again.
static EXT_RAM_BSS_ATTR job_t s_acked[ACKED_MAX];
static unsigned s_acked_next;

static EXT_RAM_BSS_ATTR uint64_t s_seen[SEEN_MAX];
static unsigned s_seen_next;

typedef struct {
    int64_t end_us;
    uint32_t ms;
} air_t;
static EXT_RAM_BSS_ATTR air_t s_air[AIR_MAX];
static unsigned s_air_next;

typedef struct {
    uint16_t who;
    float hz;
} cal_t;
static EXT_RAM_BSS_ATTR cal_t s_cal[CAL_MAX];
static int s_cal_count;
static int64_t s_cal_us;

// Reception status (mesh_svc_rx): who sent and what could be read. The senders and the counters
// are written by the service task, the carrier offsets by the modem task.
#define SENDERS_MAX      64
#define SENDERS_WINDOW_US (3600 * 1000000LL)
#define CFO_KEEP         8
typedef struct {
    uint32_t id;
    int64_t us;
} sender_t;
static EXT_RAM_BSS_ATTR struct {
    sender_t senders[MESH_RXS][SENDERS_MAX];
    uint32_t readable[MESH_RXS];
    uint32_t no_key[MESH_RXS];
    float cfo[MESH_RXS][CFO_KEEP];
    uint32_t cfo_n[MESH_RXS];
} s_rx;

static void lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}

static uint32_t now_utc(void)
{
    const time_t t = time(NULL);
    return t > CLOCK_VALID ? (uint32_t)t : 0;
}

static bool seen_before(uint64_t key)
{
    for (int i = 0; i < SEEN_MAX; i++) {
        if (s_seen[i] == key) {
            return true;
        }
    }
    s_seen[s_seen_next++ % SEEN_MAX] = key;
    return false;
}

// --- Messages ---

static void sender_heard(mesh_rx_t rx, uint32_t id)
{
    sender_t *t = s_rx.senders[rx];
    int slot = 0;
    for (int i = 0; i < SENDERS_MAX; i++) {
        if (t[i].us != 0 && t[i].id == id) {
            slot = i;
            break;
        }
        slot = t[i].us < t[slot].us ? i : slot;     // a free one, or the one heard longest ago
    }
    t[slot].id = id;
    t[slot].us = esp_timer_get_time();
}

static mesh_msg_t *msg_find(mesh_net_t net, uint32_t uid)
{
    mesh_msg_t *m = &s->msg[net][uid % MESH_KEEP_MAX];
    return uid != 0 && m->uid == uid ? m : NULL;
}

static void msg_changed(mesh_net_t net, const mesh_msg_t *m)
{
    s_dirty[net] |= 1ull << (m->uid % MESH_KEEP_MAX);
    s_msg_version++;
    s_version++;
}

static EXT_RAM_BSS_ATTR uint32_t s_came[MESH_NETS][MESH_KEEP_MAX];      // uptime in s when a message came

static mesh_msg_t *msg_new(mesh_net_t net)
{
    const uint32_t uid = ++s_uid[net];
    mesh_msg_t *m = &s->msg[net][uid % MESH_KEEP_MAX];
    if (m->uid != 0 && (s_dirty[net] & (1ull << (uid % MESH_KEEP_MAX)))) {
        s_lost++;                               // the log could not take it in time
    }
    memset(m, 0, sizeof(*m));
    m->uid = uid;
    m->time = now_utc();
    s_came[net][uid % MESH_KEEP_MAX] = (uint32_t)(esp_timer_get_time() / 1000000) + 1;
    m->hops = 255;
    return m;
}

static void set_status(mesh_net_t net, uint32_t uid, mesh_status_t status)
{
    lock();
    mesh_msg_t *m = msg_find(net, uid);
    if (m != NULL && m->status != status && m->status != MESH_ST_DELIVERED) {
        m->status = (uint8_t)status;
        msg_changed(net, m);
    }
    unlock();
}

// --- Spam ---

// The filter's memory of who is around and of the last ten minutes. Only the service task uses it.
static spam_state_t *s_spam;
static uint32_t s_spam_t;                   // its clock, which goes on when the time of day is not known
static int64_t s_spam_us;
static spam_hit_t *s_hits;                  // earlier messages that turned out to be spam, still to be noted
static int s_hits_n;
static volatile bool s_spam_again;          // go through all stored messages
static SemaphoreHandle_t s_spam_lock;       // one change of the settings at a time

// The filter's clock. A message that names no time comes right after the last one; a few minutes back, as when a
// sender's clock was ahead, do not turn it back.
static uint32_t spam_clock(uint32_t utc, uint32_t passed_s)
{
    const uint32_t on = s_spam_t + passed_s + (s_spam_t == 0);
    s_spam_t = utc == 0 || (utc < on && on - utc < SPAM_WINDOW_S) ? on : utc;
    s_spam_us = esp_timer_get_time();
    return s_spam_t;
}

// The owner's favourites are never taken for spam.
#define FAVOURITES 32
typedef struct {
    int n;
    uint32_t id[FAVOURITES];                // Meshtastic: the number, MeshCore: 0
    char name[FAVOURITES][34];
} favourites_t;

static void favourites_get(favourites_t *f)     // with the lock held
{
    f->n = 0;
    for (int i = 0; i < MESH_NETS * MESH_NODES_MAX && f->n < FAVOURITES; i++) {
        const mesh_node_t *n = &s->node[i];
        if ((n->user & MESH_USER_FAV) && n->id != 0) {
            f->id[f->n] = i < MESH_NODES_MAX ? n->id : 0;
            strlcpy(f->name[f->n++], n->name, sizeof(f->name[0]));
        }
    }
}

static bool favourite(const favourites_t *f, const mesh_msg_t *m)
{
    for (int i = 0; i < f->n; i++) {
        if (m->peer != 0 ? f->id[i] == m->peer : f->id[i] == 0 && m->who[0] != '\0' && strcmp(f->name[i], m->who) == 0) {
            return true;
        }
    }
    return false;
}

static spam_msg_t spam_of(mesh_net_t net, const mesh_msg_t *m, uint32_t t)
{
    return (spam_msg_t){.net = (uint8_t)net, .direct = m->direct, .conv = mesh_store_conv(m), .uid = m->uid, .t = t, .peer = m->peer, .who = m->who, .text = m->text};
}

// Judges a message that just came in; called with the lock held.
static void spam_judge(mesh_net_t net, mesh_msg_t *m)
{
    static EXT_RAM_BSS_ATTR favourites_t fav;
    bool on;
    uint8_t find;
    int level;
    mesh_store_spam_mode(&on, &find, &level);
    if (!on || m->direct || (m->flags & MESH_MSG_REACTION)) {
        return;
    }
    const spam_msg_t x = spam_of(net, m, spam_clock(m->time, (uint32_t)((esp_timer_get_time() - s_spam_us) / 1000000)));
    const uint8_t listed = mesh_store_listed(&x);
    if (!(listed & (SPAM_SENDER | SPAM_WORD))) {        // what is hidden anyway says nothing about the others
        favourites_get(&fav);
        m->marks = spam_check(s_spam, level, find, &x, (listed & SPAM_TRUST) || favourite(&fav, m), s_hits, &s_hits_n);
    }
}

// Notes what was found in earlier messages. Not under the lock: it writes to the flash.
static void spam_note(void)
{
    for (int i = 0; i < s_hits_n; i++) {
        const mesh_net_t net = (mesh_net_t)s_hits[i].net;
        lock();
        mesh_msg_t *m = msg_find(net, s_hits[i].uid);
        const bool waits = m != NULL && (s_dirty[net] & (1ull << (m->uid % MESH_KEEP_MAX)));
        if (m != NULL) {
            m->marks = s_hits[i].found;                 // one not stored yet takes it along
        }
        unlock();
        if (!waits) {
            mesh_store_mark(net, s_hits[i].uid, s_hits[i].found);
        }
    }
    s_hits_n = 0;
}

#define SPAM_JUMP_S (4 * 86400)             // a sender's clock further ahead than this is wrong

typedef struct {
    uint32_t uid;
    uint8_t net;
    uint8_t was;
    uint8_t found;
} judged_t;

// Goes through the stored messages: only to learn who is around, or to judge them all again.
static void spam_read(bool judge)
{
    s_spam_again = false;
    bool on;
    uint8_t find;
    int level;
    mesh_store_spam_mode(&on, &find, &level);
    spam_reset(s_spam);
    s_spam_t = 0;
    if (!on) {
        return;
    }
    static EXT_RAM_BSS_ATTR favourites_t fav;
    lock();
    favourites_get(&fav);
    unlock();
    mesh_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    judged_t *all = NULL;
    int n = 0;
    int room = 0;
    int changes = 0;
    uint32_t at = 0;
    mesh_net_t net;
    const uint32_t now = now_utc();
    for (int k = 1; m != NULL && mesh_store_next(&at, &net, m); k++) {
        if (k % 50 == 0) {
            vTaskDelay(1);                              // the decoders need the memory too
            if (judge) {                                // at the start nobody watches this task yet
                esp_task_wdt_reset();
            }
        }
        if (m->direct || m->status != MESH_ST_RECEIVED || (m->flags & MESH_MSG_REACTION)) {
            continue;
        }
        // Without a time a message cannot be compared with others. MeshCore's senders tell theirs.
        const bool told = m->mc_time > CLOCK_VALID && m->mc_time + SPAM_WINDOW_S > s_spam_t && (now != 0 ? m->mc_time <= now : s_spam_t == 0 || m->mc_time - s_spam_t < SPAM_JUMP_S);
        const uint32_t t = m->time != 0 ? m->time : told ? m->mc_time : 0;
        const spam_msg_t x = spam_of(net, m, spam_clock(t, 0));
        const uint8_t listed = mesh_store_listed(&x);
        if (listed & (SPAM_SENDER | SPAM_WORD)) {
            continue;
        }
        if (!judge || t == 0) {
            if (!mesh_store_hides(m->marks)) {
                spam_learn(s_spam, &x);
            }
            continue;
        }
        if (n == room) {
            judged_t *more = heap_caps_realloc(all, (size_t)(room + 1000) * sizeof(*all), MALLOC_CAP_SPIRAM);
            if (more == NULL) {
                break;
            }
            all = more;
            room += 1000;
        }
        int hits;
        const uint8_t found = spam_check(s_spam, level, find, &x, (listed & SPAM_TRUST) || favourite(&fav, m), s_hits, &hits);
        all[n++] = (judged_t){.uid = m->uid, .net = (uint8_t)net, .was = m->marks & SPAM_AUTO, .found = found};
        for (int i = 0; i < hits; i++) {
            for (int b = n - 1; b >= 0; b--) {
                if (all[b].uid == s_hits[i].uid && all[b].net == s_hits[i].net) {
                    all[b].found = s_hits[i].found;
                    break;
                }
            }
        }
    }
    for (int i = 0; i < n; i++) {
        if (all[i].was != all[i].found) {
            s_hits[0] = (spam_hit_t){.net = all[i].net, .uid = all[i].uid, .found = all[i].found};
            s_hits_n = 1;
            spam_note();
            if (++changes % 20 == 0) {
                vTaskDelay(1);
                esp_task_wdt_reset();
            }
        }
    }
    ESP_LOGI(TAG, "spam filter: %d messages judged, %d changed", n, changes);
    free(all);
    free(m);
}

bool mesh_svc_spam_change(bool (*fn)(spam_cfg_t *c, void *arg), void *arg)
{
    spam_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    if (c == NULL) {
        return false;
    }
    xSemaphoreTake(s_spam_lock, portMAX_DELAY);
    mesh_store_spam_get(c);
    const uint8_t was[3] = {c->on, c->find, c->level};
    bool ok = fn(c, arg);
    if (ok) {
        const bool again = c->on && (!was[0] || c->find != was[1] || c->level != was[2]);
        ok = mesh_store_spam_set(c);
        s_spam_again = s_spam_again || (ok && again);
        s_msg_version++;
        s_version++;
    }
    xSemaphoreGive(s_spam_lock);
    free(c);
    return ok;
}

static bool follow(spam_cfg_t *c, void *arg)
{
    const mesh_node_t *n = arg;
    return spam_follow(c, MESH_MT, n->id, n->mac, n->name);
}

static void news(mesh_net_t net, const mesh_msg_t *m)
{
    s_news = *m;
    s_news_net = net;
    s_has_news = true;
}

// --- Nodes ---

static mesh_node_t *nodes_of(mesh_net_t net)
{
    return s->node + net * MESH_NODES_MAX;
}

static mesh_node_t *node_find(mesh_net_t net, uint32_t id)
{
    mesh_node_t *n = nodes_of(net);
    for (int i = 0; i < MESH_NODES_MAX && id != 0; i++) {
        if (n[i].id == id) {
            return &n[i];
        }
    }
    return NULL;
}

static bool has_messages(mesh_net_t net, uint32_t id)
{
    for (int i = 0; i < MESH_KEEP_MAX; i++) {
        const mesh_msg_t *m = &s->msg[net][i];
        if (m->uid != 0 && m->direct && m->peer == id) {
            return true;
        }
    }
    return false;
}

// Uptime in s when a node was heard before the clock was set, 0 otherwise (late_clock).
static EXT_RAM_BSS_ATTR uint32_t s_node_came[MESH_NETS * MESH_NODES_MAX];

static mesh_node_t *node_get(mesh_net_t net, uint32_t id)
{
    mesh_node_t *n = node_find(net, id);
    if (n != NULL) {
        return n;
    }
    n = nodes_of(net);
    mesh_node_t *pick = NULL;
    uint32_t oldest = UINT32_MAX;
    for (int i = 0; i < MESH_NODES_MAX; i++) {
        if (n[i].id == 0) {
            pick = &n[i];
            break;
        }
        // Nodes without a name go first, those we talk to never.
        uint32_t age = n[i].heard / 2 + ((n[i].flags & MESH_NODE_NAMED) ? UINT32_MAX / 2 - UINT32_MAX / 8 : 0);
        if (age < oldest && !(n[i].user & MESH_USER_FAV) && !has_messages(net, n[i].id)) {
            oldest = age;
            pick = &n[i];
        }
    }
    if (pick == NULL) {
        return NULL;
    }
    memset(pick, 0, sizeof(*pick));
    s_node_came[pick - s->node] = 0;
    pick->id = id;
    pick->hops = 255;
    return pick;
}

static void node_heard(mesh_node_t *n, const job_t *j, int hops)
{
    if (j->time != 0) {
        n->heard = j->time;
    } else {
        s_node_came[n - s->node] = (uint32_t)(esp_timer_get_time() / 1000000) + 1;     // until then the old time stays
    }
    if (n->first == 0 && j->time != 0) {
        n->first = j->time;
    }
    n->packets += n->packets != UINT32_MAX;
    if (hops >= 0) {
        n->hops = (uint8_t)hops;
    }
    if (hops == 0) {
        n->rssi = (int16_t)j->rssi;
        n->snr = (int8_t)j->p.snr_db;
    }
    s_version++;
}

static const char *mt_name(uint32_t id, char *buf, size_t len)
{
    const mesh_node_t *n = node_find(MESH_MT, id);
    if (n != NULL && n->name[0] != '\0') {
        strlcpy(buf, n->name, len);
    } else {
        snprintf(buf, len, "!%08x", (unsigned)id);
    }
    return buf;
}

// --- Channels ---

// The place in the band goes by the name of the main channel, or by the profile's own where that has none.
static uint32_t preset_freq(int i, const char *name)
{
    const uint32_t bw = s_presets[i].bw_hz;
    uint32_t h = 5381;
    for (const char *p = name; *p != '\0'; p++) {
        h = h * 33 + (uint8_t)*p;
    }
    return s_presets[i].freq_hz != 0 ? s_presets[i].freq_hz : BAND_FROM_HZ + bw / 2 + h % (BAND_HZ / bw) * bw;
}

const char *mesh_svc_preset(int i, lr_lora_cfg_t *cfg)
{
    i = i < 0 || i >= PRESETS ? 1 : i;
    if (cfg != NULL) {
        *cfg = (lr_lora_cfg_t){.freq_hz = preset_freq(i, s_presets[i].name), .bw_hz = s_presets[i].bw_hz, .sf = s_presets[i].sf,
                               .cr = s_presets[i].cr, .sync_word = 0x2B, .preamble = 16, .power_dbm = 22};
    }
    return s_presets[i].name;
}

int mesh_svc_preset_of(const lr_lora_cfg_t *cfg)
{
    for (int i = 0; i < PRESETS && cfg->sync_word == 0x2B; i++) {
        if (s_presets[i].sf == cfg->sf && s_presets[i].bw_hz == cfg->bw_hz) {
            return i;
        }
    }
    return -1;
}

int mesh_svc_preset_count(void)
{
    return PRESETS;
}

int mesh_svc_slot_preset(int slot)
{
    const mesh_net_cfg_t *c = &s->cfg[MESH_MT];
    return slot == 0 ? (c->preset < PRESETS ? c->preset : 1) : slot == 1 ? c->preset2 - 1 : -1;
}

// Second profile when the node was heard with it last and it is still received, otherwise the first.
int mesh_svc_node_slot(const mesh_node_t *n)
{
    return n->preset != 0 && n->preset == s->cfg[MESH_MT].preset2 ? 1 : 0;
}

static bool chan_ok(mesh_net_t net, int chan)
{
    return chan >= 0 && PLACE(chan) < s->cfg[net].nchan && (SLOT(chan) == 0 || (net == MESH_MT && mesh_svc_slot_preset(SLOT(chan)) >= 0));
}

static mesh_rx_t rx_of(mesh_net_t net, int chan)
{
    return net == MESH_MC ? MESH_RX_MC : SLOT(chan) == 1 ? MESH_RX_MT2 : MESH_RX_MT;
}

const char *mesh_svc_chan_name(mesh_net_t net, int chan)
{
    if (!chan_ok(net, chan)) {
        return "";
    }
    const char *name = s->cfg[net].chan[PLACE(chan)].name;
    return name[0] != '\0' ? name : net == MESH_MT ? mesh_svc_preset(mesh_svc_slot_preset(SLOT(chan)), NULL) : "Public";
}

// What a message of this channel carries in its flags: the profile, and whether its conversation is
// one of its own. Channels without a name have the profile's, which keeps them apart already.
static uint8_t chan_flags(mesh_net_t net, int chan)
{
    if (net != MESH_MT || mesh_svc_slot_preset(SLOT(chan)) < 0) {
        return 0;
    }
    const bool named = chan_ok(net, chan) && s->cfg[net].chan[PLACE(chan)].name[0] != '\0';
    return (uint8_t)(MESH_MSG_PRESET_BITS(mesh_svc_slot_preset(SLOT(chan))) | (SLOT(chan) == 1 && named ? MESH_MSG_SECOND : 0));
}

uint8_t mesh_svc_chan_hash(mesh_net_t net, int chan)
{
    if (!chan_ok(net, chan)) {
        return 0;
    }
    const mesh_chan_t *ch = &s->cfg[net].chan[PLACE(chan)];
    if (net == MESH_MC) {
        return mc_group_hash(ch->key, ch->key_len);
    }
    uint8_t key[32];
    const size_t n = mt_expand_key(ch->key, ch->key_len, key);
    return mt_channel_hash(mesh_svc_chan_name(net, chan), key, n);
}

int mesh_svc_msg_chan(mesh_net_t net, const mesh_msg_t *m)
{
    int found = -1;
    int best = 0;
    for (int chan = 0; chan < 2 * MESH_CHANS_MAX && !m->direct; chan++) {
        if (!chan_ok(net, chan) || mesh_svc_chan_hash(net, chan) != m->chan) {
            continue;
        }
        const uint8_t f = chan_flags(net, chan);
        if ((f & MESH_MSG_SECOND) != (m->flags & MESH_MSG_SECOND) || ((f & MESH_MSG_SECOND) && MESH_MSG_PRESET(f) != MESH_MSG_PRESET(m->flags))) {
            continue;
        }
        // Two names may give the same hash: the right name counts most, then the profile.
        const int fit = 1 + 2 * (strcmp(mesh_svc_chan_name(net, chan), m->chan_name) == 0) + (MESH_MSG_PRESET(f) == MESH_MSG_PRESET(m->flags));
        if (fit > best) {
            best = fit;
            found = chan;
        }
    }
    return found;
}

// The message arrived, or is given up: it does not go out again.
static void sent_settled(mesh_net_t net, uint32_t uid)
{
    for (int i = 0; i < SENT_MAX; i++) {
        if (s_sent[i].net == net && s_sent[i].uid == uid) {
            s_sent[i].until = 0;
            s_sent[i].again = 0;
        }
    }
}

// --- Receiving: both networks ---

// A reaction (flags MESH_MSG_REACTION) is kept like a message but is not new mail: no unread mark,
// no note on screen. chan also tells the profile, for private messages too.
static mesh_msg_t *add_received(mesh_net_t net, const job_t *j, bool direct, uint32_t peer, const char *who, int chan,
                                const uint8_t *text, size_t len, int hops, uint32_t reply, uint8_t flags)
{
    const bool reaction = (flags & MESH_MSG_REACTION) != 0;
    mesh_msg_t *m = msg_new(net);
    m->time = j->time;
    m->peer = peer;
    m->direct = direct;
    m->reply = reply;
    m->flags = flags | (direct ? chan_flags(net, chan) & (uint8_t)~MESH_MSG_SECOND : chan_flags(net, chan));
    m->unread = !reaction;
    m->status = MESH_ST_RECEIVED;
    m->rssi = (int16_t)j->rssi;
    m->snr = (int8_t)j->p.snr_db;
    m->hops = (uint8_t)hops;
    if (!direct) {
        m->chan = mesh_svc_chan_hash(net, chan);
        strlcpy(m->chan_name, mesh_svc_chan_name(net, chan), sizeof(m->chan_name));
    }
    strlcpy(m->who, who, sizeof(m->who));
    len = len < sizeof(m->text) - 1 ? len : sizeof(m->text) - 1;
    memcpy(m->text, text, len);
    m->text[len] = '\0';
    m->text[mesh_text_cut(m->text, len)] = '\0';
    msg_changed(net, m);
    const mesh_node_t *from = direct ? node_find(net, peer) : NULL;
    spam_judge(net, m);
    const bool mute = direct ? from != NULL && (from->user & MESH_USER_MUTE)
                             : ((SLOT(chan) == 1 ? s->cfg[net].mute2 : s->cfg[net].mute) >> PLACE(chan)) & 1;
    if (!reaction && !mute && !mesh_store_hides(m->marks)) {
        news(net, m);
    }
    return m;
}

// Never waits: the modem's task must go on with the samples. False when the queue is full.
static bool queue_job(const job_t *j)
{
    if (xQueueSend(s_queue, j, 0) != pdTRUE) {
        return false;
    }
    const uint32_t n = (uint32_t)uxQueueMessagesWaiting(s_queue);
    s_queue_peak = n > s_queue_peak ? n : s_queue_peak;
    return true;
}

// --- Receiving: Meshtastic ---

static void node_telemetry(mesh_node_t *n, const mt_telemetry_t *t, uint32_t now)
{
    if (t->device) {
        n->battery = (uint8_t)(t->battery_level > 101 ? 101 : t->battery_level);
        n->volt_mv = (uint16_t)(t->voltage * 1000.0f + 0.5f);
        n->chan_util = (uint16_t)(t->channel_utilization * 10.0f + 0.5f);
        n->air_util = (uint16_t)(t->air_util_tx * 10.0f + 0.5f);
        n->uptime_s = t->uptime_s;
        n->info |= MESH_INFO_DEVICE;
    }
    if (t->has_temp) {
        n->temp_c10 = (int16_t)(t->temperature * 10.0f + (t->temperature < 0 ? -0.5f : 0.5f));
        n->info |= MESH_INFO_TEMP;
    }
    if (t->has_humid) {
        n->humid = (uint8_t)(t->humidity + 0.5f);
        n->info |= MESH_INFO_HUMID;
    }
    if (t->has_press) {
        n->press_hpa10 = (uint16_t)(t->pressure * 10.0f + 0.5f);
        n->info |= MESH_INFO_PRESS;
    }
    n->telem = now;
}

// What became of the packet being worked on, for the packet list.
static void packet_note(mesh_pk_state_t state, int port)
{
    if (s_pk_now != NULL) {
        s_pk_now->state = (uint8_t)state;
        s_pk_now->port = (int16_t)port;
    }
}

static void mt_data(const job_t *j, const mt_header_t *h, const mt_data_t *d, int chan, bool pki)
{
    static EXT_RAM_BSS_ATTR mesh_node_t met;                // a node whose chip's address is news
    met.id = 0;
    s_rx.readable[rx_of(MESH_MT, chan)]++;
    packet_note(MESH_PK_OPEN, (int)d->port);
    const int hops = h->hop_start >= h->hop_limit && h->hop_start > 0 ? h->hop_start - h->hop_limit : 255;
    const bool to_us = h->to == s_me.mt_node;
    char who[34];
    lock();
    mesh_node_t *n = node_get(MESH_MT, h->from);
    if (d->port == MT_PORT_TEXT && d->len > 0 && mesh_text_ok(d->payload, d->len) && (to_us || h->to == MT_BROADCAST)) {
        mt_name(h->from, who, sizeof(who));
        // A reaction without the message it belongs to would mean nothing: it is kept as text then.
        const uint8_t flags = d->emoji != 0 && d->reply_id != 0 ? MESH_MSG_REACTION : 0;
        mesh_msg_t *m = add_received(MESH_MT, j, to_us, h->from, who, chan, d->payload, d->len, hops, d->reply_id, flags);
        m->packet = h->id;
    } else if (d->port == MT_PORT_NODEINFO && n != NULL) {
        mt_user_t u;
        if (mt_parse_user(d->payload, d->len, &u)) {
            if (strncmp(n->name, u.long_name, sizeof(n->name) - 1) != 0 || (u.has_key && !(n->flags & MESH_NODE_KEY))) {
                // Without the key a restart loses the conversation's private messages until the
                // node announces itself again: a node we chat with is saved within minutes.
            }
            strlcpy(n->name, u.long_name, sizeof(n->name));
            n->name[mesh_text_cut(n->name, sizeof(n->name) - 1)] = '\0';
            strlcpy(n->short_name, u.short_name, sizeof(n->short_name));
            n->short_name[mesh_text_cut(n->short_name, sizeof(n->short_name) - 1)] = '\0';
            n->type = (uint8_t)u.role;
            n->hw = (uint16_t)u.hw_model;
            n->flags = (uint8_t)((n->flags & ~MESH_NODE_LICENSED) | MESH_NODE_NAMED | (u.licensed ? MESH_NODE_LICENSED : 0));
            static const uint8_t none[6];
            if (memcmp(n->mac, none, 6) == 0 && memcmp(u.mac, none, 6) != 0) {
                memcpy(n->mac, u.mac, 6);                   // the first one stays, like the key
                met = *n;
            }
            if (u.has_key && !(n->flags & MESH_NODE_KEY)) {
                memcpy(n->key, u.key, 32);
                n->flags |= MESH_NODE_KEY;
            } else if (u.has_key && memcmp(n->key, u.key, 32) != 0) {
                n->flags |= MESH_NODE_KEY_DIFF;
            }
        }
    } else if (d->port == MT_PORT_POSITION && n != NULL) {
        mt_position_t pos;
        if (mt_parse_position(d->payload, d->len, &pos) && pos.has_position) {
            n->lat_e7 = pos.lat_e7;
            n->lon_e7 = pos.lon_e7;
            n->flags |= MESH_NODE_POS;
            n->pos_bits = (uint8_t)(pos.precision_bits != 0 ? pos.precision_bits : 32);
            n->pos_time = j->time;
            if (pos.has_altitude && pos.altitude > -1000 && pos.altitude < 30000) {
                n->alt_m = (int16_t)pos.altitude;
                n->info |= MESH_INFO_ALT;
            } else {
                n->info &= (uint8_t)~MESH_INFO_ALT;
            }
        }
    } else if (d->port == MT_PORT_TELEMETRY && n != NULL) {
        mt_telemetry_t t;
        if (mt_parse_telemetry(d->payload, d->len, &t)) {
            node_telemetry(n, &t, j->time);
        }
    }
    if (n != NULL) {
        n->relay = h->relay;
        n->preset = MESH_MSG_PRESET(chan_flags(MESH_MT, chan));
        n->flags = (uint8_t)((n->flags & ~MESH_NODE_MQTT) | (h->via_mqtt ? MESH_NODE_MQTT : 0));
        node_heard(n, j, hops == 255 ? -1 : hops);
    }
    unlock();
    if (met.id != 0) {
        mesh_svc_spam_change(follow, &met);             // a blocked device under a new number
    }
    if (d->port == MT_PORT_ROUTING && to_us && d->request_id != 0) {
        const int err = mt_parse_routing(d->payload, d->len);
        for (int i = 0; i < SENT_MAX && err >= 0; i++) {
            if (s_sent[i].net == MESH_MT && s_sent[i].uid != 0 && s_sent[i].ack == d->request_id) {
                const bool stranger = err == MT_ERR_PKI_UNKNOWN_KEY || err == MT_ERR_PKI_FAILED || err == MT_ERR_NO_CHANNEL;
                if (stranger && !s_sent[i].met && s_sent[i].until != 0) {
                    // He does not know our key: he gets our name and key, then the message once more.
                    const job_t a = {.kind = JOB_ANNOUNCE, .net = MESH_MT, .peer = h->from, .chan = (uint8_t)chan};
                    s_sent[i].met = queue_job(&a);
                    s_sent[i].fresh = s_sent[i].met;
                    s_sent[i].again = s_sent[i].met ? esp_timer_get_time() + MEET_US : 0;
                    break;
                }
                set_status(MESH_MT, s_sent[i].uid, err == 0 ? MESH_ST_DELIVERED : MESH_ST_NO_ACK);
                sent_settled(MESH_MT, s_sent[i].uid);
            }
        }
    }
    if (to_us && d->port == MT_PORT_TRACE && d->request_id != 0) {
        lock();
        if (s_trace.waiting && d->request_id == s_trace_id && mt_parse_route(d->payload, d->len, &s_trace.route)) {
            s_trace.waiting = false;
            s_trace.done = true;
            s_trace.snr_db = j->p.snr_db;
            s_version++;
        }
        unlock();
    } else if (to_us && d->want_response && s->cfg[MESH_MT].answer) {
        // Asked about ourselves: the answer names the packet that asked, and goes where that came from.
        job_t a = {.kind = d->port == MT_PORT_TRACE ? JOB_TRACE_BACK : d->port == MT_PORT_NODEINFO ? JOB_ANNOUNCE : JOB_POSITION,
                   .net = MESH_MT, .peer = h->from, .packet = h->id, .chan = (uint8_t)chan};
        if (d->port == MT_PORT_TRACE && d->len < sizeof(a.p.data)) {
            memcpy(a.p.data, d->payload, d->len);
            a.p.len = (uint8_t)d->len;
            a.p.snr_db = j->p.snr_db;
        }
        if (d->port == MT_PORT_TRACE || d->port == MT_PORT_NODEINFO || (d->port == MT_PORT_POSITION && mesh_host_position_typed())) {
            queue_job(&a);
        }
    }
    // The answer to one of our packets may ask for an acknowledgement too. Its sender, when he is in
    // reach, only has to know that we heard it: nobody passes that on.
    const bool answer = d->port == MT_PORT_ROUTING || d->request_id != 0;
    const bool near = h->hop_start == h->hop_limit;
    if (to_us && h->want_ack && s->cfg[MESH_MT].ack && (!answer || near)) {
        job_t *a = &s_acked[s_acked_next++ % ACKED_MAX];
        *a = (job_t){.kind = JOB_ACK_MT, .net = MESH_MT, .peer = h->from, .packet = h->id, .chan = (uint8_t)chan, .pki = pki, .local = answer};
        if (!queue_job(a)) {
            ESP_LOGW(TAG, "queue full: no ack for %08x", (unsigned)h->from);
        }
    }
}

// A packet heard before. From its sender itself (no hop used up), and for us, it means that our
// acknowledgement did not arrive.
static void mt_repeated(const mt_header_t *h)
{
    for (int i = 0; i < ACKED_MAX && h->to == s_me.mt_node && h->want_ack && h->hop_limit == h->hop_start && s->cfg[MESH_MT].ack; i++) {
        if (s_acked[i].peer == h->from && s_acked[i].packet == h->id && h->id != 0) {
            queue_job(&s_acked[i]);
            return;
        }
    }
}

static void mt_packet(const job_t *j)
{
    mt_header_t h;
    if (!mt_parse_header(j->p.data, j->p.len, &h)) {
        return;
    }
    if (h.from == s_me.mt_node) {
        packet_note(MESH_PK_AGAIN, -1);
        // Our own packet, passed on by a node around.
        for (int i = 0; i < SENT_MAX; i++) {
            if (s_sent[i].net == MESH_MT && s_sent[i].uid != 0 && s_sent[i].ack == h.id) {
                lock();
                mesh_msg_t *m = msg_find(MESH_MT, s_sent[i].uid);
                if (m != NULL && m->status == MESH_ST_SENT) {
                    m->status = MESH_ST_RELAYED;
                    msg_changed(MESH_MT, m);
                }
                unlock();
            }
        }
        return;
    }
    if (seen_before(((uint64_t)h.from << 32) | h.id)) {
        packet_note(MESH_PK_AGAIN, -1);
        mt_repeated(&h);
        return;
    }
    // The channels of the profile it came with; that one may have been switched off meanwhile.
    const int preset = mesh_svc_preset_of(&j->cfg);
    const int first = preset == mesh_svc_slot_preset(0) ? 0 : MESH_CHANS_MAX;
    if (first != 0 && (preset < 0 || preset != mesh_svc_slot_preset(1))) {
        return;
    }
    const mesh_rx_t rx = rx_of(MESH_MT, first);
    sender_heard(rx, h.from);
    static EXT_RAM_BSS_ATTR uint8_t body[256];
    mt_data_t d;
    if (h.channel == 0 && h.to == s_me.mt_node) {
        mesh_node_t n;
        uint8_t shared[32];
        if (mesh_svc_node(MESH_MT, h.from, &n) && (n.flags & MESH_NODE_KEY) && h.body_len > MT_PKI_OVERHEAD &&
            mt_shared_key(shared, s_me.mt_secret, n.key) && mt_pki_open(shared, h.from, h.id, h.body, h.body_len, body) &&
            mt_parse_data(body, h.body_len - MT_PKI_OVERHEAD, &d)) {
            mt_data(j, &h, &d, first, true);
            return;
        }
        ESP_LOGI(TAG, "private message that cannot be read");
    }
    const int count = s->cfg[MESH_MT].nchan;
    for (int i = first; i < first + count; i++) {
        const mesh_chan_t *c = &s->cfg[MESH_MT].chan[PLACE(i)];
        uint8_t key[32];
        const size_t n = mt_expand_key(c->key, c->key_len, key);
        if (mesh_svc_chan_hash(MESH_MT, i) != h.channel) {
            continue;
        }
        memcpy(body, h.body, h.body_len);
        if (mt_channel_crypt(key, n, h.from, h.id, body, h.body_len) && mt_parse_data(body, h.body_len, &d)) {
            mt_data(j, &h, &d, i, false);
            return;
        }
    }
    // Private messages between two other nodes are not ours to read.
    if (h.channel != 0 || h.to == s_me.mt_node) {
        s_rx.no_key[rx]++;
        packet_note(MESH_PK_NO_KEY, -1);
    } else {
        packet_note(MESH_PK_OTHER, -1);
    }
}

// --- Receiving: MeshCore ---

static uint32_t mc_id(const uint8_t pub[32])
{
    return pub[0] | ((uint32_t)pub[1] << 8) | ((uint32_t)pub[2] << 16) | ((uint32_t)pub[3] << 24);
}

// Shared secret with a node of the list; i is its place there.
static const uint8_t *mc_secret(int i, const mesh_node_t *n)
{
    if (s_secret_id[i] != n->id) {
        if (!mc_ed25519_shared(s_secret[i], s_me.mc_seed, n->key)) {
            return NULL;
        }
        s_secret_id[i] = n->id;
    }
    return s_secret[i];
}

static void mc_got_ack(uint32_t code)
{
    for (int i = 0; i < SENT_MAX; i++) {
        if (s_sent[i].net == MESH_MC && s_sent[i].uid != 0 && s_sent[i].ack != 0 && s_sent[i].ack == code) {
            set_status(MESH_MC, s_sent[i].uid, MESH_ST_DELIVERED);
            sent_settled(MESH_MC, s_sent[i].uid);
        }
    }
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// The way back to us, with the acknowledgement: what a node answers to a message that came by flood.
static void mc_queue_ack(const mc_packet_t *p, const mesh_node_t *n, const uint8_t secret[32], uint32_t code)
{
    job_t a = {.kind = JOB_ACK_MC, .net = MESH_MC, .peer = n->id};
    const uint8_t ack[4] = {(uint8_t)code, (uint8_t)(code >> 8), (uint8_t)(code >> 16), (uint8_t)(code >> 24)};
    if (p->route == MC_ROUTE_DIRECT || p->route == MC_ROUTE_SCOPED_DIRECT) {
        memcpy(a.p.data, ack, 4);
        a.p.len = 4;
        a.chan = MC_TYPE_ACK;
    } else {
        uint8_t plain[MC_MAX_PATH + 8];
        size_t k = 0;
        const size_t path = mc_path_bytes(p->path_len);
        plain[k++] = p->path_len;
        memcpy(plain + k, p->path, path);
        k += path;
        plain[k++] = MC_TYPE_ACK;
        memcpy(plain + k, ack, 4);
        k += 4;
        a.p.data[0] = n->key[0];
        a.p.data[1] = s_me.mc_public[0];
        a.p.len = (uint8_t)(2 + mc_seal(secret, plain, k, a.p.data + 2));
        a.chan = MC_TYPE_PATH;
    }
    if (!queue_job(&a)) {
        ESP_LOGW(TAG, "queue full: no ack for %02x", n->key[0]);
    }
}

static void mc_private(const job_t *j, const mc_packet_t *p)
{
    if (p->len < 2 + 18 || p->payload[0] != s_me.mc_public[0]) {
        packet_note(MESH_PK_OTHER, -1);
        return;
    }
    uint8_t plain[MC_MAX_PAYLOAD + 1];
    for (int i = 0; i < MESH_NODES_MAX; i++) {
        const mesh_node_t n = nodes_of(MESH_MC)[i];
        if (n.id == 0 || n.key[0] != p->payload[1]) {
            continue;
        }
        const uint8_t *secret = mc_secret(i, &n);
        const size_t len = secret != NULL ? mc_open(secret, p->payload + 2, p->len - 2, plain) : 0;
        if (len == 0) {
            continue;
        }
        s_rx.readable[MESH_MC]++;
        plain[len] = 0;
        if (p->type == MC_TYPE_TEXT && len > 5 && (plain[4] >> 2) == 0) {
            const size_t text = strlen((char *)plain + 5);
            if (text == 0 || !mesh_text_ok(plain + 5, text)) {
                return;
            }
            lock();
            // The sender repeats a message with a new attempt number until it hears from us.
            bool again = false;
            for (int k = 0; k < MESH_KEEP_MAX; k++) {
                const mesh_msg_t *m = &s->msg[MESH_MC][k];
                again = again || (m->uid != 0 && m->direct && m->status == MESH_ST_RECEIVED && m->peer == n.id &&
                                  m->mc_time == le32(plain) && strcmp(m->text, (char *)plain + 5) == 0);
            }
            if (!again) {
                mesh_msg_t *m = add_received(MESH_MC, j, true, n.id, n.name, 0, plain + 5, text, mc_hops(p->path_len), 0, 0);
                m->mc_time = le32(plain);
            }
            mesh_node_t *live = node_find(MESH_MC, n.id);
            if (live != NULL) {
                live->heard = j->time != 0 ? j->time : live->heard;
            }
            unlock();
            if (s->cfg[MESH_MC].ack) {
                mc_queue_ack(p, &n, secret, mc_ack_code(plain, 5 + text, n.key));
            }
        } else if (p->type == MC_TYPE_PATH) {
            const uint8_t path_len = plain[0];
            const size_t path = mc_path_bytes(path_len);
            if ((path_len >> 6) == 3 || 1 + path + 1 > len) {
                return;
            }
            lock();
            mesh_node_t *live = node_find(MESH_MC, n.id);
            if (live != NULL && path <= sizeof(live->path)) {
                live->path_len = path_len;
                memcpy(live->path, plain + 1, path);
                live->flags |= MESH_NODE_PATH;
            }
            unlock();
            if ((plain[1 + path] & 15) == MC_TYPE_ACK && 1 + path + 1 + 4 <= len) {
                mc_got_ack(le32(plain + 2 + path));
            }
        }
        return;
    }
    s_rx.no_key[MESH_MC]++;
    packet_note(MESH_PK_NO_KEY, -1);
}

// A MeshCore sender by the first byte of its key, as direct packets name it.
static void mc_sender_byte(uint8_t b)
{
    sender_heard(MESH_MC, 0x100u | b);
}

// A group message names its sender only in the text: a node of the list with that name counts by
// its key, any other name by itself.
static void mc_group_sender(const char *name)
{
    if (name[0] == '\0') {
        return;
    }
    int key = -1;
    lock();
    for (int i = 0; i < MESH_NODES_MAX && key < 0; i++) {
        const mesh_node_t *n = &nodes_of(MESH_MC)[i];
        key = n->id != 0 && (n->flags & MESH_NODE_KEY) && strcmp(n->name, name) == 0 ? n->key[0] : -1;
    }
    unlock();
    if (key >= 0) {
        mc_sender_byte((uint8_t)key);
        return;
    }
    uint32_t h = 2166136261u;
    for (const char *c = name; *c != '\0'; c++) {
        h = (h ^ (uint8_t)*c) * 16777619u;
    }
    sender_heard(MESH_MC, 0x10000u | (h & 0xFFFF));
}

static void mc_packet(const job_t *j)
{
    mc_packet_t p;
    if (!mc_parse(j->p.data, j->p.len, &p)) {
        return;
    }
    uint8_t hash[8];
    mc_packet_hash(&p, hash);
    for (int i = 0; i < SENT_MAX; i++) {
        if (s_sent[i].net == MESH_MC && s_sent[i].uid != 0 && memcmp(s_sent[i].hash, hash, 8) == 0) {
            lock();
            mesh_msg_t *m = msg_find(MESH_MC, s_sent[i].uid);
            if (m != NULL && m->status == MESH_ST_SENT) {
                m->status = MESH_ST_RELAYED;
                msg_changed(MESH_MC, m);
            }
            unlock();
            packet_note(MESH_PK_AGAIN, -1);
            return;
        }
    }
    uint64_t key;
    memcpy(&key, hash, 8);
    if (seen_before(key)) {
        packet_note(MESH_PK_AGAIN, -1);
        return;
    }
    packet_note(MESH_PK_OPEN, -1);
    const int hops = mc_hops(p.path_len);
    if ((p.type == MC_TYPE_REQ || p.type == MC_TYPE_RESPONSE || p.type == MC_TYPE_TEXT || p.type == MC_TYPE_PATH ||
         p.type == MC_TYPE_ANON) && p.len >= 2) {
        mc_sender_byte(p.payload[1]);           // after the receiver's byte: the sender's, or its key
    }
    if (p.type == MC_TYPE_ADVERT) {
        mc_advert_t a;
        if (!mc_parse_advert(&p, &a) || memcmp(a.pub, s_me.mc_public, 32) == 0) {
            return;
        }
        s_rx.readable[MESH_MC]++;
        mc_sender_byte(a.pub[0]);
        lock();
        mesh_node_t *n = node_find(MESH_MC, mc_id(a.pub));
        // An old announcement played back, or another key that starts alike: not taken.
        if (n == NULL || (a.time > n->advert && memcmp(n->key, a.pub, 32) == 0)) {
            if (n == NULL || strcmp(n->name, a.name) != 0) {
            }
            n = node_get(MESH_MC, mc_id(a.pub));
        } else {
            n = NULL;
        }
        if (n != NULL) {
            memcpy(n->key, a.pub, 32);
            n->flags |= MESH_NODE_KEY;
            n->advert = a.time;
            n->type = a.type;
            if (a.name[0] != '\0') {
                strlcpy(n->name, a.name, sizeof(n->name));
                n->flags |= MESH_NODE_NAMED;
            }
            if (a.has_position) {
                n->lat_e7 = a.lat_e6 * 10;
                n->lon_e7 = a.lon_e6 * 10;
                n->flags |= MESH_NODE_POS;
                n->pos_time = j->time;
            }
            node_heard(n, j, hops);
        }
        unlock();
    } else if (p.type == MC_TYPE_GROUP && p.len > 3) {
        uint8_t plain[MC_MAX_PAYLOAD + 1];
        for (int i = 0; i < s->cfg[MESH_MC].nchan; i++) {
            const mesh_chan_t *c = &s->cfg[MESH_MC].chan[i];
            uint8_t secret[32] = {0};
            memcpy(secret, c->key, c->key_len);
            size_t len;
            if (mc_group_hash(c->key, c->key_len) != p.payload[0] || (len = mc_open(secret, p.payload + 1, p.len - 1, plain)) <= 5) {
                continue;
            }
            plain[len] = 0;
            s_rx.readable[MESH_MC]++;
            char *text = (char *)plain + 5;
            if ((plain[4] >> 2) != 0 || text[0] == '\0' || !mesh_text_ok((uint8_t *)text, strlen(text))) {
                return;
            }
            char who[34] = "";
            char *colon = strstr(text, ": ");
            if (colon != NULL && colon - text < (int)sizeof(who)) {
                memcpy(who, text, (size_t)(colon - text));
                text = colon + 2;
            }
            mc_group_sender(who);
            lock();
            mesh_msg_t *m = add_received(MESH_MC, j, false, 0, who, i, (uint8_t *)text, strlen(text), hops, 0, 0);
            m->mc_time = le32(plain);
            if (hops > 0) {                             // every repeater adds itself at the end
                const uint32_t size = (p.path_len >> 6) + 1u;
                uint32_t first = 0;
                for (uint32_t k = 0; k < size && k < 3; k++) {
                    first = first << 8 | p.path[k];
                }
                m->packet = MESH_VIA(size < 3 ? size : 3, first);
            }
            unlock();
            return;
        }
        s_rx.no_key[MESH_MC]++;
        packet_note(MESH_PK_NO_KEY, -1);
    } else if (p.type == MC_TYPE_TEXT || p.type == MC_TYPE_PATH) {
        mc_private(j, &p);
    } else if (p.type == MC_TYPE_ACK && p.len >= 4) {
        mc_got_ack(le32(p.payload));
    } else if (p.type == MC_TYPE_MULTI && p.len >= 5 && (p.payload[0] & 15) == MC_TYPE_ACK) {
        mc_got_ack(le32(p.payload + 1));
    }
}

// --- Crystal: the carriers of many senders, on average, are right ---

static void calibrate(const job_t *j)
{
    uint16_t who;
    if (j->net == MESH_MT) {
        if (j->p.len <= MT_HEADER) {
            return;
        }
        who = j->p.data[15];                    // the node that was on the air
    } else {
        mc_packet_t p;
        if (!mc_parse(j->p.data, j->p.len, &p) || p.route == MC_ROUTE_DIRECT || mc_hops(p.path_len) == 0) {
            return;
        }
        who = (uint16_t)(0x100 | p.path[mc_path_bytes(p.path_len) - 1]);
    }
    int i = 0;
    while (i < s_cal_count && s_cal[i].who != who) {
        i++;
    }
    if (i == s_cal_count) {
        if (s_cal_count == CAL_MAX) {
            return;
        }
        s_cal[s_cal_count++] = (cal_t){who, j->p.cfo_hz};
    } else {
        s_cal[i].hz += (j->p.cfo_hz - s_cal[i].hz) * 0.25f;
    }
    const int64_t now = esp_timer_get_time();
    if (s_cal_count < 4 || now - s_cal_us < 5 * 60 * 1000000LL) {
        return;
    }
    float v[CAL_MAX];
    for (int k = 0; k < s_cal_count; k++) {
        int at = k;
        for (; at > 0 && v[at - 1] > s_cal[k].hz; at--) {
            v[at] = v[at - 1];
        }
        v[at] = s_cal[k].hz;
    }
    const float median = (v[(s_cal_count - 1) / 2] + v[s_cal_count / 2]) / 2;
    s_cal_us = now;
    if (median < CAL_STEP_HZ && median > -CAL_STEP_HZ) {
        return;
    }
    int32_t ppb = mesh_radio_crystal_ppb() - (int32_t)(median / 869.525f * 1000.0f);
    if (ppb < -40000 || ppb > 40000) {
        return;
    }
    ESP_LOGI(TAG, "crystal %d ppb, was %d (%d senders, %.0f Hz)", (int)ppb, (int)mesh_radio_crystal_ppb(), s_cal_count,
             (double)median);
    s_cal_count = 0;
    mesh_radio_tune(ppb);
    mesh_store_write("xtal", &ppb, sizeof(ppb));
}

// --- Air time ---

static uint32_t air_used(void)
{
    const int64_t from = esp_timer_get_time() - AIR_WINDOW_US;
    uint32_t sum = 0;
    for (int i = 0; i < AIR_MAX; i++) {
        if (s_air[i].ms != 0 && s_air[i].end_us > from) {
            sum += s_air[i].ms;
        }
    }
    return sum;
}

static air_t *air_add(uint32_t ms)
{
    air_t *a = &s_air[s_air_next++ % AIR_MAX];
    if (a->ms != 0 && a->end_us > esp_timer_get_time() - AIR_WINDOW_US) {
        // The list is full within the hour: the overwritten entry lives on in this one.
        ms += a->ms;
    }
    *a = (air_t){esp_timer_get_time(), ms};
    return a;
}

// The hour's use with the time it was written, so that after a restart it runs out when it would
// have; without a clock it counts as if just used (nobody knows how long we were off).
typedef struct {
    uint32_t used_ms;
    uint32_t utc;               // 0: the clock was not set
} air_rec_t;

static bool air_store(void)
{
    const air_rec_t r = {air_used(), now_utc()};
    return mesh_store_air_put(&r, sizeof(r));
}

// Restored without knowing its age: counted as just used until the clock comes, then aged for real.
static air_t *s_air_restored;
static int64_t s_air_restored_end_us;
static uint32_t s_air_restored_utc;         // when it was written, 0 unknown
static air_rec_t s_air_loaded;              // as read at the start

static void air_restore(void)
{
    air_rec_t r = {0};
    const size_t n = mesh_store_air_get(&r, sizeof(r));
    if (n != sizeof(r) && n != sizeof(uint32_t)) {
        return;
    }
    s_air_loaded = r;
    if (r.used_ms == 0) {
        return;
    }
    const uint32_t now = now_utc();
    int64_t age_s = 0;
    if (n == sizeof(r) && r.utc != 0 && now != 0 && now >= r.utc) {
        age_s = (int64_t)(now - r.utc);
    }
    if (age_s >= AIR_WINDOW_US / 1000000) {
        return;                 // more than an hour ago
    }
    air_t *a = air_add(r.used_ms);
    a->end_us = esp_timer_get_time() - age_s * 1000000LL;
    if (now == 0 || n != sizeof(r) || r.utc == 0) {
        s_air_restored = a;
        s_air_restored_end_us = a->end_us;
        s_air_restored_utc = n == sizeof(r) ? r.utc : 0;
    }
}

// The clock is usually set a little after the start (page, NTP): from then on the use from
// before the restart ends when it really does, instead of an hour after every start.
static void air_age_restored(void)
{
    const uint32_t now = now_utc();
    if (s_air_restored == NULL || now == 0) {
        return;
    }
    if (s_air_restored_utc != 0) {
        const int64_t age_s = now >= s_air_restored_utc ? (int64_t)(now - s_air_restored_utc) : 0;
        const int64_t since_start_us = esp_timer_get_time() - s_air_restored_end_us;
        if (s_air_restored->end_us == s_air_restored_end_us && age_s * 1000000LL > since_start_us) {
            s_air_restored->end_us = esp_timer_get_time() - age_s * 1000000LL;
        }
    } else {
        // A record without its time (written with no clock, or by an older version) came back as
        // just used at every start. The hour's use gets the time now: it runs out once, an hour
        // from here, sendings since the start included.
        air_store();
    }
    s_air_restored = NULL;
}

// Test of reception: no sending of any kind until the next start.
static bool s_tx_blocked;

// --- Sending ---

// Countries whose rules let anyone use 869.4-869.65 MHz with 500 mW and 10 % of the time
// (ERC/REC 70-03 annex 1, EU decision 2006/771/EC).
static bool country_ok(void)
{
    static const char list[] = "AT BE BG HR CY CZ DK EE FI FR DE GR HU IE IT LV LT LU MT NL PL PT RO SK SI ES SE NO IS LI CH GB ";
    const char *cc = mesh_host_country();
    for (const char *p = list; *p != '\0' && cc[0] != '\0'; p += 3) {
        if (p[0] == cc[0] && p[1] == cc[1]) {
            return true;
        }
    }
    return false;
}

// The step of the day's history that runs now.
static mesh_hist_t *hist_now(void)
{
    const uint32_t step = (uint32_t)(esp_timer_get_time() / 1000000 / MESH_HIST_STEP_S);
    while (s_hist_n <= step) {
        memset(&s_hist[s_hist_n++ % MESH_HIST_STEPS], 0, sizeof(*s_hist));
    }
    return &s_hist[step % MESH_HIST_STEPS];
}

// Puts a packet on the list and returns it there; only the service task writes the list.
static mesh_pk_t *packet_keep(mesh_net_t net, const lr_lora_cfg_t *cfg, bool tx, const uint8_t *data, size_t len, const lora_packet_t *p, float rssi,
                              uint32_t air_ms, uint8_t cr)
{
    mesh_pk_t *k = &s_pk[(s_pk_seq + 1) % MESH_PK_KEEP];
    lock();
    memset(k, 0, offsetof(mesh_pk_t, data));
    k->seq = s_pk_seq + 1;
    k->time = now_utc();
    k->up_ms = (uint32_t)(esp_timer_get_time() / 1000);
    k->air_ms = air_ms;
    k->net = (uint8_t)net;
    k->sf = cfg->sf;
    k->bw_hz = cfg->bw_hz;
    k->preset = (int8_t)mesh_svc_preset_of(cfg);
    k->tx = tx;
    k->cr = cr;
    k->port = -1;
    k->len = (uint8_t)len;
    if (p != NULL) {
        k->snr = p->snr_db;
        k->cfo_hz = p->cfo_hz;
        k->rssi = (int16_t)rssi;
        k->preamble = p->preamble;
        k->state = p->crc_ok ? MESH_PK_OTHER : MESH_PK_BAD;
    }
    memcpy(k->data, data, len);
    s_pk_seq++;
    unlock();
    return k;
}

// chan tells Meshtastic's profile.
static mesh_tx_t transmit(mesh_net_t net, int chan, const uint8_t *data, size_t len)
{
    lr_lora_cfg_t cfg;
    mesh_modem_get(rx_of(net, chan), &cfg);
    if (cfg.sf == 0) {
        return MESH_TX_ERROR;           // the second profile was switched off meanwhile
    }
    cfg.power_dbm = s->cfg[net].power_dbm;
    const uint32_t ms = lora_airtime_us(cfg.sf, cfg.bw_hz, cfg.cr, cfg.preamble, len) / 1000 + 1;
    if (s_tx_blocked) {
        return MESH_TX_ERROR;
    }
    if (!country_ok()) {
        return MESH_TX_COUNTRY;
    }
    if (!mesh_svc_radio_ok()) {
        return MESH_TX_NO_RADIO;
    }
    if (air_used() + ms > MESH_AIR_LIMIT_MS) {
        return MESH_TX_BUDGET;
    }
    // Booked and stored first: a restart in the middle must not forget it. Not stored: not sent.
    air_t *booked = air_add(ms);
    if (!air_store()) {
        booked->ms -= ms;
        ESP_LOGW(TAG, "air time not stored: not sending");
        return MESH_TX_ERROR;
    }
    // While networks are searched for, the decoders may be elsewhere: back to our profile first, or the wait
    // for silence would not hear who is on the air.
    if (net == MESH_MT && mesh_scan_on() && !mesh_modem_hears(&cfg)) {
        mesh_scan_hold();
        mesh_scan_tick();
    }
    for (int i = 0; i < 300 && net == MESH_MT && !mesh_modem_hears(&cfg); i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    int quiet = 0;
    const int need = 60 + (int)(esp_random() % 240);
    for (int waited = 0; quiet < need; waited += 10) {
        vTaskDelay(pdMS_TO_TICKS(10));
        esp_task_wdt_reset();
        quiet = mesh_modem_busy() ? 0 : quiet + 10;
        if (waited > QUIET_MAX_MS) {
            booked->ms -= ms;
            air_store();
            return MESH_TX_CHANNEL_BUSY;
        }
    }
    const esp_err_t err = mesh_radio_send(&cfg, data, len, ms + 500);
    booked->end_us = esp_timer_get_time();
    if (err == ESP_OK) {
        packet_keep(net, &cfg, true, data, len, NULL, 0, ms, cfg.cr);
        hist_now()->tx_ms += ms;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "not sent: %s", esp_err_to_name(err));
        return MESH_TX_ERROR;
    }
    s_sent_count[net]++;
    s_version++;
    return MESH_TX_OK;
}

static sent_t *remember(mesh_net_t net, uint32_t uid, uint32_t ack, bool wait)
{
    sent_t *t = &s_sent[s_sent_next++ % SENT_MAX];
    *t = (sent_t){.net = net, .uid = uid, .ack = ack, .until = wait ? esp_timer_get_time() + ACK_WAIT_US : 0};
    return t;
}

// Seals and frames the body of a Meshtastic packet. node: private message to this one.
static bool s_local;            // the packet being built is not to be passed on

static size_t mt_frame(uint32_t id, const mt_data_t *d, int chan, const mesh_node_t *node, bool want_ack, uint8_t *out)
{
    uint8_t plain[256];
    const size_t len = mt_build_data(d, plain, sizeof(plain));
    mt_header_t h = {
        .to = node != NULL ? node->id : MT_BROADCAST,
        .from = s_me.mt_node,
        .id = id,
        .hop_limit = s_local ? 0 : s->cfg[MESH_MT].hops,
        .hop_start = s_local ? 0 : s->cfg[MESH_MT].hops,
        .want_ack = want_ack,
        .relay = (uint8_t)s_me.mt_node,
    };
    if (len == 0 || MT_HEADER + len + (node != NULL ? MT_PKI_OVERHEAD : 0) > MT_MAX_PACKET) {
        return 0;
    }
    if (node != NULL) {
        uint8_t shared[32];
        if (!(node->flags & MESH_NODE_KEY) || !mt_shared_key(shared, s_me.mt_secret, node->key) ||
            !mt_pki_seal(shared, s_me.mt_node, id, esp_random(), plain, len, out + MT_HEADER)) {
            return 0;
        }
        mt_build_header(&h, out);
        return MT_HEADER + len + MT_PKI_OVERHEAD;
    }
    const mesh_chan_t *c = &s->cfg[MESH_MT].chan[PLACE(chan)];
    uint8_t key[32];
    const size_t n = mt_expand_key(c->key, c->key_len, key);
    h.channel = mesh_svc_chan_hash(MESH_MT, chan);
    memcpy(out + MT_HEADER, plain, len);
    mt_channel_crypt(key, n, s_me.mt_node, id, out + MT_HEADER, len);
    mt_build_header(&h, out);
    return MT_HEADER + len;
}

static uint32_t packet_id(void)
{
    uint32_t id;
    do {
        id = esp_random();
    } while (id == 0);
    return id;
}

static size_t mc_frame(uint8_t type, const uint8_t *payload, size_t len, const mesh_node_t *node, uint8_t *out)
{
    if (s_local) {
        return mc_build(MC_ROUTE_DIRECT, type, 0, 0, NULL, payload, len, out);     // what repeaters keep to themselves
    }
    if (node != NULL && (node->flags & MESH_NODE_PATH)) {
        return mc_build(MC_ROUTE_DIRECT, type, 0, node->path_len, node->path, payload, len, out);
    }
    const char *region = s->cfg[MESH_MC].region;
    if (region[0] != '\0') {
        return mc_build(MC_ROUTE_SCOPED_FLOOD, type, mc_scope_code(region, type, payload, len), 0, NULL, payload, len, out);
    }
    return mc_build(MC_ROUTE_FLOOD, type, 0, 0, NULL, payload, len, out);
}

// How long to wait for an acknowledgement before sending once more: a few times as long as the message
// is on the air, since it and the answer may take several hops, and never at the same moment as others.
static int64_t retry_us(mesh_rx_t rx, size_t text_len)
{
    return 6000000LL + 10000LL * mesh_svc_air_ms(rx, text_len) + esp_random() % 2000000;
}

// tries: how often it went out before without an acknowledgement. fresh: as a new packet, for a receiver
// who could not open the first one and would ignore it now.
static mesh_tx_t send_text(mesh_net_t net, uint32_t uid, int tries, bool fresh)
{
    lock();
    const mesh_msg_t *live = msg_find(net, uid);
    if (live == NULL) {
        unlock();
        return MESH_TX_ERROR;
    }
    const mesh_msg_t m = *live;
    unlock();
    uint8_t out[256];
    size_t len = 0;
    uint32_t ack = 0;
    uint32_t stamp = 0;
    mesh_node_t node;
    int place = 0;
    if (m.direct) {
        lock();
        const mesh_node_t *n = node_find(net, m.peer);
        if (n != NULL) {
            node = *n;
            place = (int)(n - nodes_of(net));
        }
        unlock();
        if (n == NULL || !(node.flags & MESH_NODE_KEY)) {
            return MESH_TX_NO_KEY;
        }
    }
    const int chan = !m.direct ? mesh_svc_msg_chan(net, &m) : net == MESH_MT ? mesh_svc_node_slot(&node) * MESH_CHANS_MAX : 0;
    if (chan < 0) {
        return MESH_TX_ERROR;
    }
    if (net == MESH_MT) {
        // The same packet once more: who has it already only acknowledges it again.
        ack = tries > 0 && m.packet != 0 && !fresh ? m.packet : packet_id();
        const mt_data_t d = {.port = MT_PORT_TEXT, .payload = (const uint8_t *)m.text, .len = strlen(m.text),
                             .reply_id = m.reply, .emoji = (m.flags & MESH_MSG_REACTION) ? 1 : 0};
        len = mt_frame(ack, &d, chan, m.direct ? &node : NULL, m.direct, out);
    } else {
        static uint32_t last;
        stamp = now_utc();
        stamp = stamp > last ? stamp : last + 1;
        last = stamp;
        uint8_t attempt = 0;
        if (m.direct && m.mc_time != 0) {
            // The same message once more: its own time, so that the receiver does not show it twice.
            stamp = m.mc_time;
            attempt = (uint8_t)(tries > 0 ? tries : 3);     // 3: sent again by hand
        }
        uint8_t plain[5 + MC_MAX_TEXT + 40] = {(uint8_t)stamp, (uint8_t)(stamp >> 8), (uint8_t)(stamp >> 16),
                                               (uint8_t)(stamp >> 24), attempt};
        uint8_t payload[MC_MAX_PAYLOAD];
        int n;
        if (m.direct) {
            const uint8_t *secret = mc_secret(place, &node);
            n = snprintf((char *)plain + 5, sizeof(plain) - 5, "%s", m.text);
            if (secret == NULL || n > MC_MAX_TEXT) {
                return MESH_TX_ERROR;
            }
            ack = mc_ack_code(plain, 5 + (size_t)n, s_me.mc_public);
            payload[0] = node.key[0];
            payload[1] = s_me.mc_public[0];
            len = mc_seal(secret, plain, 5 + (size_t)n, payload + 2);
            len = len > 0 ? mc_frame(MC_TYPE_TEXT, payload, len + 2, &node, out) : 0;
        } else {
            const mesh_chan_t *c = &s->cfg[net].chan[chan];
            uint8_t secret[32] = {0};
            memcpy(secret, c->key, c->key_len);
            n = snprintf((char *)plain + 5, sizeof(plain) - 5, "%s: %s", s->cfg[net].name, m.text);
            if (n > MC_MAX_TEXT) {
                return MESH_TX_TOO_LONG;
            }
            payload[0] = mesh_svc_chan_hash(net, chan);
            len = mc_seal(secret, plain, 5 + (size_t)n, payload + 1);
            len = len > 0 ? mc_frame(MC_TYPE_GROUP, payload, len + 1, NULL, out) : 0;
        }
    }
    if (len == 0) {
        return MESH_TX_TOO_LONG;
    }
    if (tries > 0) {
        sent_settled(net, uid);         // its acknowledgement still counts, the waiting starts anew
    }
    sent_t *t = remember(net, uid, ack, m.direct);
    if (net == MESH_MC) {
        mc_packet_t p;
        if (mc_parse(out, len, &p)) {
            mc_packet_hash(&p, t->hash);
        }
    }
    const mesh_tx_t err = transmit(net, chan, out, len);
    if (err != MESH_TX_OK) {
        if (tries == 0) {
            t->uid = 0;
        }
        return err;
    }
    if (m.direct) {
        const int64_t now = esp_timer_get_time();
        const int64_t pause = retry_us(rx_of(net, chan), strlen(m.text));
        t->until = now + (pause > ACK_WAIT_US / 2 ? pause + ACK_WAIT_US / 2 : ACK_WAIT_US);     // slow profiles need longer
        t->tries = (uint8_t)(tries + 1);
        t->met = fresh;
        t->again = t->tries < SEND_TRIES ? now + pause : 0;
    }
    lock();
    mesh_msg_t *done = tries == 0 || fresh ? msg_find(net, uid) : NULL;
    if (done != NULL) {
        done->packet = ack;
        done->mc_time = stamp;
        done->time = now_utc();
        done->status = MESH_ST_SENT;
        if (m.direct) {
            done->flags = (uint8_t)((done->flags & MESH_MSG_REACTION) | chan_flags(net, chan)) & (uint8_t)~MESH_MSG_SECOND;
        }
        msg_changed(net, done);
    }
    unlock();
    return MESH_TX_OK;
}

// A packet with the main channel's key for one node only.
static void readdress(uint8_t *packet, uint32_t to, bool want_ack)
{
    for (int i = 0; i < 4; i++) {
        packet[i] = (uint8_t)(to >> (8 * i));
    }
    packet[12] |= want_ack ? 8 : 0;
}

static size_t our_user(uint8_t *out, size_t cap)
{
    mt_user_t u = {.hw_model = MT_HW_PRIVATE, .role = MT_ROLE_MUTE, .has_key = true};
    strlcpy(u.long_name, s->cfg[MESH_MT].name, sizeof(u.long_name));
    strlcpy(u.short_name, s->cfg[MESH_MT].short_name, sizeof(u.short_name));
    memcpy(u.key, s_me.mt_public, 32);
    return mt_build_user(s_me.mt_node, &u, out, cap);
}

// Where we are, as exactly as others may know it: the middle of a square, as Meshtastic does it.
static bool shown_position(int32_t *lat_e7, int32_t *lon_e7)
{
    double lat;
    double lon;
    if (!mesh_host_position(&lat, &lon)) {
        return false;
    }
    *lat_e7 = (int32_t)(lat * 1e7);
    *lon_e7 = (int32_t)(lon * 1e7);
    const int bits = mesh_host_precision();
    if (bits < 32) {
        const uint32_t mask = UINT32_MAX << (32 - bits);
        const uint32_t half = 1u << (31 - bits);
        *lat_e7 = (int32_t)(((uint32_t)*lat_e7 & mask) + half);
        *lon_e7 = (int32_t)(((uint32_t)*lon_e7 & mask) + half);
    }
    return true;
}

static size_t our_position(uint8_t *out, size_t cap)
{
    mt_position_t p = {.time = now_utc(), .precision_bits = (uint32_t)mesh_host_precision()};
    p.has_position = shown_position(&p.lat_e7, &p.lon_e7);
    return mt_build_position(&p, out, cap);
}

// A question to a node (j->peer, what it asks in j->chan), or our answer to one.
static mesh_tx_t send_ask(const job_t *j)
{
    uint8_t body[160];
    mt_data_t d = {.payload = body, .want_response = j->kind == JOB_ASK, .request_id = j->kind == JOB_ASK ? 0 : j->packet};
    const uint32_t id = packet_id();
    // An answer goes the way the question came, a question with the profile the node uses.
    int chan = SLOT(j->chan) * MESH_CHANS_MAX;
    if (j->kind == JOB_ASK) {
        mesh_node_t to;
        chan = mesh_svc_node(MESH_MT, j->peer, &to) ? mesh_svc_node_slot(&to) * MESH_CHANS_MAX : 0;
    }
    if (j->kind == JOB_TRACE_BACK) {
        mt_route_t r;
        if (!mt_parse_route(j->p.data, j->p.len, &r)) {
            return MESH_TX_ERROR;
        }
        if (r.snr_count[0] <= MT_ROUTE_MAX) {
            r.snr_q[0][r.snr_count[0]++] = (int8_t)(j->p.snr_db * 4);
        }
        d.port = MT_PORT_TRACE;
        d.len = mt_build_route(&r, body, sizeof(body));
        chan = j->chan;
    } else if (j->kind == JOB_POSITION || j->chan == MESH_ASK_POSITION) {
        d.port = MT_PORT_POSITION;
        // Where we are goes out only when the owner sends it or lets the device answer.
        d.len = j->kind == JOB_POSITION ? our_position(body, sizeof(body)) : 0;
        if (j->kind == JOB_POSITION && d.len == 0) {
            return MESH_TX_ERROR;
        }
    } else if (j->chan == MESH_ASK_INFO) {
        d.port = MT_PORT_NODEINFO;
        d.len = our_user(body, sizeof(body));
    } else if (j->chan == MESH_ASK_TELEMETRY) {
        static const uint8_t device[2] = {0x12, 0x00};         // empty device measurements
        d.port = MT_PORT_TELEMETRY;
        memcpy(body, device, 2);
        d.len = 2;
    } else {
        d.port = MT_PORT_TRACE;
        lock();
        s_trace_id = id;
        unlock();
    }
    uint8_t out[256];
    const size_t len = mt_frame(id, &d, chan_ok(MESH_MT, chan) ? chan : 0, NULL, false, out);
    if (len == 0) {
        return MESH_TX_ERROR;
    }
    if (j->peer != 0) {
        readdress(out, j->peer, j->kind == JOB_ASK);
    }
    const mesh_tx_t err = transmit(MESH_MT, chan, out, len);
    if (j->kind == JOB_ASK && j->chan == MESH_ASK_TRACE) {
        lock();
        s_trace.waiting = err == MESH_TX_OK;
        s_trace_until = esp_timer_get_time() + ACK_WAIT_US + 10000LL * mesh_svc_air_ms(MESH_RX_MT, 0);
        s_version++;
        unlock();
    }
    return err;
}

// to: one node that asked (its packet in `request`), 0 everybody.
static mesh_tx_t send_announce(mesh_net_t net, int chan, bool local, uint32_t to, uint32_t request)
{
    uint8_t out[256];
    size_t len;
    s_local = local;
    if (net == MESH_MT) {
        uint8_t user[128];
        const size_t n = our_user(user, sizeof(user));
        const mt_data_t d = {.port = MT_PORT_NODEINFO, .payload = user, .len = n, .request_id = request};
        len = n > 0 ? mt_frame(packet_id(), &d, chan, NULL, false, out) : 0;
        if (to != 0) {
            readdress(out, to, false);
        }
    } else {
        mc_advert_t a = {.time = now_utc(), .type = MC_NODE_CHAT};
        if (a.time == 0) {
            return MESH_TX_NO_CLOCK;
        }
        memcpy(a.pub, s_me.mc_public, 32);
        strlcpy(a.name, s->cfg[net].name, sizeof(a.name));
        int32_t lat_e7;
        int32_t lon_e7;
        if (s->cfg[net].position && shown_position(&lat_e7, &lon_e7)) {
            a.has_position = true;
            a.lat_e6 = lat_e7 / 10;
            a.lon_e6 = lon_e7 / 10;
        }
        uint8_t payload[MC_MAX_PAYLOAD];
        len = mc_frame(MC_TYPE_ADVERT, payload, mc_build_advert(s_me.mc_seed, &a, payload), NULL, out);
    }
    s_local = false;
    if (len == 0) {
        return MESH_TX_ERROR;
    }
    if (to == 0 && !local) {
        s_announced_us[net] = esp_timer_get_time();
    }
    return transmit(net, chan, out, len);
}

static void send_ack_mt(const job_t *j)
{
    static const uint8_t no_error[2] = {0x18, 0x00};
    const mt_data_t d = {.port = MT_PORT_ROUTING, .payload = no_error, .len = 2, .request_id = j->packet};
    mesh_node_t node;
    uint8_t out[256];
    size_t len = 0;
    s_local = j->local;
    if (j->pki) {
        len = mesh_svc_node(MESH_MT, j->peer, &node) ? mt_frame(packet_id(), &d, j->chan, &node, false, out) : 0;
    } else {
        // Came with the key of a channel: the answer goes the same way, addressed to the sender.
        len = mt_frame(packet_id(), &d, j->chan, NULL, false, out);
        for (int i = 0; i < 4; i++) {
            out[i] = (uint8_t)(j->peer >> (8 * i));
        }
    }
    s_local = false;
    if (len > 0) {
        transmit(MESH_MT, j->chan, out, len);
    }
}

static void send_ack_mc(const job_t *j)
{
    mesh_node_t node;
    uint8_t out[256];
    const bool known = mesh_svc_node(MESH_MC, j->peer, &node);
    const size_t len = mc_frame(j->chan, j->p.data, j->p.len, known && j->chan == MC_TYPE_ACK ? &node : NULL, out);
    if (len > 0) {
        transmit(MESH_MC, 0, out, len);
    }
}

// --- Storing ---

// False when the log refused a message; it stays marked. One on its way out waits for the result.
static bool store_messages(bool all)
{
    static EXT_RAM_BSS_ATTR mesh_msg_t m;
    for (int net = 0; net < MESH_NETS; net++) {
        for (uint32_t k = MESH_KEEP_MAX; s_dirty[net] != 0 && k-- > 0;) {
            const uint32_t uid = s_uid[net] - k;            // oldest first
            const uint64_t bit = 1ull << (uid % MESH_KEEP_MAX);
            lock();
            const mesh_msg_t *live = uid <= s_uid[net] && (s_dirty[net] & bit) ? msg_find((mesh_net_t)net, uid) : NULL;
            const bool go = live != NULL && (all || live->status != MESH_ST_SENDING);
            if (go) {
                m = *live;
                s_dirty[net] &= ~bit;
            }
            unlock();
            if (go && !mesh_store_put((mesh_net_t)net, &m)) {
                lock();
                s_dirty[net] |= bit;
                unlock();
                s_store_failed++;
                s_store_retry_us = esp_timer_get_time() + STORE_RETRY_US;
                return false;
            }
            if (go) {
                s_msg_version++;
            }
        }
    }
    return true;
}

static bool store_settings(void)
{
    bool ok = true;
    for (int net = 0; net < MESH_NETS; net++) {
        if (s_dirty_cfg[net]) {
            static EXT_RAM_BSS_ATTR mesh_net_cfg_t copy;
            lock();
            s_dirty_cfg[net] = false;
            copy = s->cfg[net];
            unlock();
            const uint8_t second[2] = {copy.preset2, copy.mute2};
            if (!mesh_store_write(net == MESH_MT ? "cfgt" : "cfgc", &copy, CFG_FIRST) ||
                (net == MESH_MT && !mesh_store_write("cfgt2", second, sizeof(second)))) {
                s_dirty_cfg[net] = true;
                s_store_failed++;
                s_store_retry_us = esp_timer_get_time() + STORE_RETRY_US;
                ok = false;
            }
        }
    }
    return ok;
}

static node_saved_t node_print(const mesh_node_t *n)
{
    node_saved_t p = {0};
    const uint8_t flags = n->flags & (uint8_t)~(MESH_NODE_MQTT | MESH_NODE_POS);
    const uint8_t more[5] = {flags, n->type, n->user, n->path_len, n->preset};
    uint32_t c = esp_rom_crc32_le(0, (const uint8_t *)&n->id, offsetof(mesh_node_t, flags));   // id, key, names
    c = esp_rom_crc32_le(c, more, sizeof(more));
    c = esp_rom_crc32_le(c, (const uint8_t *)&n->hw, sizeof(n->hw));
    c = esp_rom_crc32_le(c, n->mac, sizeof(n->mac));
    p.main_crc = esp_rom_crc32_le(c, n->path, sizeof(n->path));
    const int32_t pos[2] = {n->lat_e7, n->lon_e7};
    p.pos_crc = esp_rom_crc32_le(0, (const uint8_t *)pos, sizeof(pos));
    p.all_crc = esp_rom_crc32_le(0, (const uint8_t *)n, sizeof(*n));
    return p;
}

// Looks at some places of the lists and stores what changed, the important things sooner.
static void store_nodes(int places, bool all)
{
    static int at;
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000000);
    int written = 0;
    for (int k = 0; k < places && (all || written < 3); k++) {
        at = (at + 1) % (MESH_NETS * MESH_NODES_MAX);
        node_saved_t *old = &s_saved[at];
        mesh_node_t n;
        lock();
        n = s->node[at];
        unlock();
        const node_saved_t p = node_print(&n);
        const uint32_t age = now - old->at_s;
        if (p.all_crc == old->all_crc ||
            !(all || (p.main_crc != old->main_crc && age >= NODE_SOON_S) || (p.pos_crc != old->pos_crc && age >= NODE_LATER_S) ||
              age >= NODE_IDLE_S)) {
            continue;
        }
        if (!mesh_store_node_put(at, &n)) {
            s_store_failed++;
            return;
        }
        *old = p;
        old->at_s = now;
        written++;
    }
}

// Our position goes out by itself when the owner wants that. Less than an hour apart: every so often
// while we move, once an hour while we stay. From an hour on: always that far apart, starts of the
// device in between or not.
#define SHARE_STAY_MIN 60
#define SHARE_STAY_US (SHARE_STAY_MIN * 60 * 1000000LL)
#define SHARE_CLOCK_US (60 * 60 * 1000000LL)    // after a start: so long we wait for the clock
#define SHARE_MOVE_E7 9000                      // about 100 m

static uint32_t s_shared_utc;                   // sent last, from the storage; 1 = before the clock was set

static void share_position(int64_t now)
{
    static int64_t looked;
    static int64_t sent;
    static int32_t lat;
    static int32_t lon;
    const int every = mesh_host_share_min();
    if (every == 0 || s_sending || now < 60 * 1000000LL || (looked != 0 && now - looked < every * 60 * 1000000LL)) {
        return;
    }
    if (looked == 0 && every >= SHARE_STAY_MIN && s_shared_utc != 0) {
        const uint32_t utc = now_utc();
        if (utc == 0 ? now < SHARE_CLOCK_US : utc >= s_shared_utc && utc - s_shared_utc < every * 60U) {
            return;
        }
    }
    int32_t la;
    int32_t lo;
    if (!shown_position(&la, &lo)) {
        return;
    }
    looked = now;
    const bool moved = la - lat > SHARE_MOVE_E7 || lat - la > SHARE_MOVE_E7 || lo - lon > SHARE_MOVE_E7 || lon - lo > SHARE_MOVE_E7;
    if ((sent == 0 || moved || now - sent >= SHARE_STAY_US) && mesh_svc_send_position() == MESH_TX_OK) {
        sent = now;
        lat = la;
        lon = lo;
        if (every >= SHARE_STAY_MIN) {
            const uint32_t utc = now_utc();
            s_shared_utc = utc != 0 ? utc : s_shared_utc != 0 ? s_shared_utc : 1;
            mesh_store_write("share", &s_shared_utc, sizeof(s_shared_utc));
        }
    }
}

// The clock was set after messages had come: they get the time they came at.
static void late_clock(void)
{
    static bool done;
    const uint32_t now = now_utc();
    if (done || now == 0) {
        return;
    }
    done = true;
    const uint32_t up = (uint32_t)(esp_timer_get_time() / 1000000);
    lock();
    for (int net = 0; net < MESH_NETS; net++) {
        for (int i = 0; i < MESH_KEEP_MAX; i++) {
            mesh_msg_t *m = &s->msg[net][i];
            if (m->uid != 0 && m->time == 0 && s_came[net][i] != 0) {
                m->time = now - (up - s_came[net][i]);
                msg_changed((mesh_net_t)net, m);
            }
        }
    }
    for (int i = 0; i < MESH_NETS * MESH_NODES_MAX; i++) {
        mesh_node_t *n = &s->node[i];
        if (n->id != 0 && s_node_came[i] != 0) {
            const uint32_t t = now - (up - s_node_came[i]);
            n->heard = t > n->heard ? t : n->heard;
            n->first = n->first != 0 ? n->first : t;
        }
        s_node_came[i] = 0;
    }
    s_version++;
    unlock();
}

// Private messages nobody acknowledged go out again, one at a time.
static void send_again(int64_t now)
{
    for (int i = 0; i < SENT_MAX && !s_sending && !s_frozen; i++) {
        sent_t *t = &s_sent[i];
        if (t->uid == 0 || t->again == 0 || now < t->again) {
            continue;
        }
        t->again = 0;
        lock();
        const mesh_msg_t *m = msg_find(t->net, t->uid);
        const bool open = m != NULL && (m->status == MESH_ST_SENT || m->status == MESH_ST_RELAYED);
        if (open && t->net == MESH_MC && t->tries == SEND_TRIES - 1) {
            mesh_node_t *n = node_find(MESH_MC, m->peer);       // the known way may be gone: the last time through the whole network
            if (n != NULL) {
                n->flags &= (uint8_t)~MESH_NODE_PATH;
            }
        }
        unlock();
        const job_t j = {.kind = JOB_TEXT, .net = t->net, .uid = t->uid, .packet = t->tries, .fresh = t->fresh};
        s_sending = open && queue_job(&j);
    }
}

static void housekeeping(void)
{
    air_age_restored();
    late_clock();
    mesh_scan_tick();
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < SENT_MAX; i++) {
        if (s_sent[i].uid != 0 && s_sent[i].until != 0 && now > s_sent[i].until) {
            s_sent[i].until = 0;
            lock();
            mesh_msg_t *m = msg_find(s_sent[i].net, s_sent[i].uid);
            if (m != NULL && (m->status == MESH_ST_SENT || m->status == MESH_ST_RELAYED)) {
                m->status = MESH_ST_NO_ACK;
                msg_changed(s_sent[i].net, m);
            }
            unlock();
        }
    }
    send_again(now);
    if (s_trace.waiting && now > s_trace_until) {
        s_trace.waiting = false;
        s_version++;
    }
    static int64_t noise_at = 30000000;         // the first seconds after the start are no measure
    if (now > noise_at) {
        noise_at = now + 5000000;
        mesh_radio_measure();
        mesh_radio_stat_t r;
        mesh_radio_get(&r, false);
        mesh_hist_t *h = hist_now();
        const int16_t level = (int16_t)(r.rssi_dbm * 2);
        if (level < 0 && !mesh_modem_busy() && (h->noise_half_dbm == 0 || level < h->noise_half_dbm)) {
            h->noise_half_dbm = level;
        }
    }
    if (s_frozen) {
        return;
    }
    for (int net = 0; net < MESH_NETS; net++) {
        const uint8_t every = s->cfg[net].announce_h;
        if (every != 0 && !s_sending && now - s_announced_us[net] > every * 3600 * 1000000LL && now > 120 * 1000000LL) {
            s_announced_us[net] = now;
            mesh_svc_announce((mesh_net_t)net);
        }
    }
    share_position(now);
    // Adding to the logs does not disturb reception. Erasing does: it waits for a pause between
    // packets, but not for ever.
    static int waits;
    if (now >= s_store_retry_us && store_messages(false)) {
        store_settings();
        if (s_spam_again) {
            spam_read(true);
        }
    }
    store_nodes(48, false);
    if (!mesh_modem_busy() || waits++ > 20) {
        waits = 0;
        lock();
        const bool erased = mesh_store_prepare(s->node);
        unlock();
        if (erased) {
            s_version++;
        }
    }
}

void mesh_svc_flush(void)
{
    if (s != NULL && !s_frozen) {
        store_messages(true);
        store_settings();
        store_nodes(MESH_NETS * MESH_NODES_MAX, true);
    }
}

// --- The task ---

// Called from the modem tasks.
static void on_packet(int worker, mesh_rx_t rx, const lr_lora_cfg_t *cfg, const lora_packet_t *p, float rssi)
{
    if (rx >= MESH_RXS) {
        // Of a profile that is only being scanned: not one of the owner's networks.
    } else if (p->crc_ok) {
        s_packets[rx]++;
        s_heard_us[rx] = esp_timer_get_time();
        s_rx.cfo[rx][s_rx.cfo_n[rx] % CFO_KEEP] = p->cfo_hz;
        s_rx.cfo_n[rx]++;
    } else {
        s_bad[rx]++;
    }
    static EXT_RAM_BSS_ATTR job_t jobs[MESH_WORKERS];   // one for each task
    job_t *j = &jobs[worker];
    j->kind = JOB_PACKET;
    j->net = rx == MESH_RX_MC ? MESH_MC : MESH_MT;
    j->chan = (uint8_t)rx;
    j->cfg = *cfg;
    j->p = *p;
    j->rssi = rssi;
    j->time = now_utc();
    if (!queue_job(j) && rx < MESH_RXS) {
        s_dropped[rx]++;            // counted, not logged: a full queue would flood the log
    }
}

// One slot for each minute; only the service task writes.
typedef struct {
    uint32_t minute;            // since the start + 1, 0 never used
    uint16_t packets;
    int16_t rssi;
    int8_t snr;
} signal_slot_t;
static EXT_RAM_BSS_ATTR signal_slot_t s_signal[MESH_RXS][MESH_SIGNAL_MIN];
static int8_t s_signal_snr[MESH_RXS];
static int16_t s_signal_rssi[MESH_RXS];

static uint32_t signal_minute(void)
{
    return (uint32_t)(esp_timer_get_time() / 60000000) + 1;
}

static void signal_add(mesh_rx_t rx, float snr_db, float rssi)
{
    const uint32_t minute = signal_minute();
    signal_slot_t *t = &s_signal[rx][minute % MESH_SIGNAL_MIN];
    const int8_t snr = (int8_t)lroundf(snr_db);
    lock();
    if (t->minute != minute) {
        *t = (signal_slot_t){.minute = minute, .snr = INT8_MIN, .rssi = INT16_MIN};
    }
    if (snr > t->snr || (snr == t->snr && (int16_t)rssi > t->rssi)) {
        t->snr = snr;
        t->rssi = (int16_t)rssi;
    }
    t->packets++;
    s_signal_snr[rx] = snr;
    s_signal_rssi[rx] = (int16_t)rssi;
    unlock();
}

void mesh_svc_signal(mesh_rx_t rx, mesh_signal_t *out)
{
    *out = (mesh_signal_t){.snr = INT8_MIN, .rssi = INT16_MIN};
    const uint32_t minute = signal_minute();
    lock();
    for (int i = 0; i < MESH_SIGNAL_MIN; i++) {
        const signal_slot_t *t = &s_signal[rx][i];
        if (t->minute == 0 || minute - t->minute >= MESH_SIGNAL_MIN) {
            continue;
        }
        out->packets += t->packets;
        if (t->snr > out->snr || (t->snr == out->snr && t->rssi > out->rssi)) {
            out->snr = t->snr;
            out->rssi = t->rssi;
        }
    }
    out->last_snr = s_signal_snr[rx];
    out->last_rssi = s_signal_rssi[rx];
    unlock();
}

static void packet_job(const job_t *j)
{
    const mesh_rx_t rx = (mesh_rx_t)j->chan;
    const uint32_t ms = lora_airtime_us(j->cfg.sf, j->cfg.bw_hz, j->p.cr, j->cfg.preamble, j->p.len) / 1000 + 1;
    mesh_scan_packet(&j->cfg, &j->p, j->rssi, ms);
    s_pk_now = packet_keep(j->net, &j->cfg, false, j->p.data, j->p.len, &j->p, j->rssi, ms, j->p.cr);
    if (rx >= MESH_RXS) {
        s_pk_now = NULL;            // of a profile that is only being scanned
        return;
    }
    mesh_hist_t *h = hist_now();
    h->air_ms[rx] += ms;
    if (j->p.crc_ok) {
        h->good[rx]++;
        signal_add(rx, j->p.snr_db, j->rssi);
        calibrate(j);
        (j->net == MESH_MT ? mt_packet : mc_packet)(j);
        spam_note();
    } else {
        h->bad[rx]++;
    }
    s_pk_now = NULL;
}

static void svc_task(void *arg)
{
    static EXT_RAM_BSS_ATTR job_t j;
    esp_task_wdt_add(NULL);
    while (true) {
        esp_task_wdt_reset();
        if (xQueueReceive(s_queue, &j, pdMS_TO_TICKS(500)) != pdTRUE) {
            housekeeping();
            continue;
        }
        mesh_tx_t err = MESH_TX_OK;
        switch (j.kind) {
        case JOB_PACKET:
            packet_job(&j);
            break;
        case JOB_TEXT:
            err = send_text(j.net, j.uid, (int)j.packet, j.fresh);
            if (err != MESH_TX_OK && j.packet == 0) {
                set_status(j.net, j.uid, MESH_ST_FAILED);
            }
            err = j.packet == 0 ? err : MESH_TX_OK;     // it went out before: still waiting, nothing to report
            s_sending = false;
            break;
        case JOB_ANNOUNCE:
            err = send_announce(j.net, j.net == MESH_MT ? SLOT(j.chan) * MESH_CHANS_MAX : 0, j.local, j.peer, j.packet);
            if (j.net == MESH_MT && j.peer == 0 && mesh_svc_slot_preset(1) >= 0 && err == MESH_TX_OK) {
                err = send_announce(j.net, MESH_CHANS_MAX, j.local, 0, 0);      // and to those who use the other profile
            }
            s_sending = j.peer != 0 ? s_sending : false;
            break;
        case JOB_ASK:
        case JOB_POSITION:
        case JOB_TRACE_BACK:
            err = send_ask(&j);
            s_sending = j.kind == JOB_TRACE_BACK || j.packet != 0 ? s_sending : false;
            break;
        // Automatic replies are checked again when their turn comes: switched off meanwhile, none goes.
        case JOB_ACK_MT:
            if (s->cfg[MESH_MT].ack) {
                send_ack_mt(&j);
            }
            break;
        case JOB_ACK_MC:
            if (s->cfg[MESH_MC].ack) {
                send_ack_mc(&j);
            }
            break;
        }
        if (err != MESH_TX_OK) {
            s_tx_error = err;
            s_version++;
        }
        if (uxQueueMessagesWaiting(s_queue) == 0) {
            housekeeping();
        }
    }
}

// --- Interface ---

// Reception works: the radio answers, samples keep coming (a short pause for our own sending
// counts as coming) and the decoders keep up with them. A radio that merely answers is not enough.
bool mesh_svc_radio_ok(void)
{
    static uint64_t last_head;
    static int64_t moved_us;
    mesh_radio_stat_t st;
    mesh_radio_get(&st, false);
    const uint64_t head = mesh_radio_head();
    const int64_t now = esp_timer_get_time();
    mesh_radio_gaps_t g;
    mesh_radio_gaps(&g);
    if (head != last_head || g.open == MESH_GAP_TX) {       // with a slow profile we send for up to ten seconds
        last_head = head;
        moved_us = now;
    }
    static EXT_RAM_BSS_ATTR mesh_modem_stat_t m;
    mesh_modem_stat(&m, false);
    return st.present && st.error[0] == '\0' && now - moved_us < 3000000 && (m.ready[MESH_MT] || m.scan) && m.ready[MESH_MC];
}

void mesh_svc_get(mesh_svc_stat_t *out)
{
    memset(out, 0, sizeof(*out));
    if (s == NULL) {
        return;
    }
    out->radio = mesh_svc_radio_ok();
    const int64_t now = esp_timer_get_time();
    lock();
    for (int net = 0; net < MESH_NETS; net++) {
        out->sent[net] = s_sent_count[net];
        for (int i = 0; i < MESH_NODES_MAX; i++) {
            out->nodes[net] += nodes_of(net)[i].id != 0;
        }
    }
    unlock();
    for (int rx = 0; rx < MESH_RXS; rx++) {
        out->packets[rx] = s_packets[rx];
        out->bad[rx] = s_bad[rx];
        out->last_heard[rx] = s_heard_us[rx] == 0 ? UINT32_MAX : (uint32_t)((now - s_heard_us[rx]) / 1000000);
    }
    out->air_ms = air_used();
    out->air_limit_ms = MESH_AIR_LIMIT_MS;
    for (int net = 0; net < MESH_NETS; net++) {
        static EXT_RAM_BSS_ATTR mesh_conv_t conv[64];
        const int n = mesh_store_convs((mesh_net_t)net, conv, 64);
        for (int i = 0; i < n; i++) {
            out->unread[net] += conv[i].unread;
        }
    }
    out->lost = s_lost;
    out->crystal_ppb = mesh_radio_crystal_ppb();
}

void mesh_svc_rx(mesh_rx_t rx, mesh_svc_rx_t *out)
{
    memset(out, 0, sizeof(*out));
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < SENDERS_MAX; i++) {
        const sender_t *t = &s_rx.senders[rx][i];
        out->senders += t->us != 0 && now - t->us < SENDERS_WINDOW_US;
    }
    out->readable = s_rx.readable[rx];
    out->no_key = s_rx.no_key[rx];
    const uint32_t n = s_rx.cfo_n[rx];
    out->cfo_count = n < CFO_KEEP ? (int)n : CFO_KEEP;
    float v[CFO_KEEP];
    for (int k = 0; k < out->cfo_count; k++) {
        const float hz = s_rx.cfo[rx][k];
        int at = k;
        for (; at > 0 && v[at - 1] > hz; at--) {
            v[at] = v[at - 1];
        }
        v[at] = hz;
    }
    if (out->cfo_count > 0) {
        out->cfo_hz = (int32_t)((v[(out->cfo_count - 1) / 2] + v[out->cfo_count / 2]) / 2);
        out->cfo_min_hz = (int32_t)v[0];
        out->cfo_max_hz = (int32_t)v[out->cfo_count - 1];
    }
    out->cal_senders = s_cal_count;
    out->dropped = s_dropped[rx];
}

uint32_t mesh_svc_air_ms(mesh_rx_t rx, size_t text_len)
{
    lr_lora_cfg_t cfg;
    mesh_modem_get(rx, &cfg);
    // A little more than the packet will have: the exact length shows only once it is sealed.
    const size_t packet = text_len + (rx != MESH_RX_MC ? 40 : 60);
    // Counted as transmit() books it (whole ms plus one).
    return lora_airtime_us(cfg.sf, cfg.bw_hz, cfg.cr, cfg.preamble, packet < 255 ? packet : 255) / 1000 + 1;
}

uint32_t mesh_svc_version(void)
{
    return s_version;
}

uint32_t mesh_svc_msg_version(void)
{
    return s_msg_version;
}

static void fill_chan_name(mesh_net_t net, mesh_msg_t *m)
{
    const int chan = !m->direct && m->chan_name[0] == '\0' ? mesh_svc_msg_chan(net, m) : -1;
    if (chan >= 0) {
        strlcpy(m->chan_name, mesh_svc_chan_name(net, chan), sizeof(m->chan_name));
    }
}

bool mesh_svc_message(mesh_net_t net, uint32_t uid, mesh_msg_t *out)
{
    if (s == NULL) {
        return false;
    }
    lock();
    const mesh_msg_t *m = msg_find(net, uid);
    if (m != NULL) {
        *out = *m;
    }
    unlock();
    if (m == NULL && !mesh_store_msg(net, uid, out)) {
        return false;
    }
    if (m != NULL) {
        out->marks = mesh_store_marks(net, uid);        // those of the log are always up to date
    }
    fill_chan_name(net, out);
    return true;
}

uint32_t mesh_svc_chan_key(mesh_net_t net, int chan)
{
    return mesh_store_chan_key(mesh_svc_chan_hash(net, chan), mesh_svc_chan_name(net, chan), chan_flags(net, chan));
}

void mesh_svc_mark_read(mesh_net_t net, bool direct, uint32_t key)
{
    if (s != NULL && mesh_store_read_mark(net, direct, key)) {
        s_msg_version++;
    }
}

// Order of the node lists: favourites, then who was heard last.
static int node_order(const void *a, const void *b)
{
    const mesh_node_t *x = *(const mesh_node_t *const *)a;
    const mesh_node_t *y = *(const mesh_node_t *const *)b;
    const int fav = (y->user & MESH_USER_FAV) - (x->user & MESH_USER_FAV);
    return fav != 0 ? fav : x->heard < y->heard ? 1 : x->heard > y->heard ? -1 : 0;
}

int mesh_svc_nodes(mesh_net_t net, mesh_node_t *out, int max)
{
    const mesh_node_t **order = s != NULL ? heap_caps_malloc(MESH_NODES_MAX * sizeof(*order), MALLOC_CAP_SPIRAM) : NULL;
    if (order == NULL) {
        return 0;
    }
    int n = 0;
    lock();
    for (int i = 0; i < MESH_NODES_MAX; i++) {
        if (nodes_of(net)[i].id != 0) {
            order[n++] = &nodes_of(net)[i];
        }
    }
    qsort(order, (size_t)n, sizeof(*order), node_order);
    n = n < max ? n : max;
    for (int i = 0; i < n; i++) {
        out[i] = *order[i];
    }
    unlock();
    free(order);
    return n;
}

bool mesh_svc_node(mesh_net_t net, uint32_t id, mesh_node_t *out)
{
    if (s == NULL) {
        return false;
    }
    lock();
    const mesh_node_t *n = node_find(net, id);
    if (n != NULL) {
        *out = *n;
    }
    unlock();
    return n != NULL;
}

void mesh_svc_forget_node(mesh_net_t net, uint32_t id)
{
    lock();
    mesh_node_t *n = node_find(net, id);
    if (n != NULL) {
        memset(n, 0, sizeof(*n));
        s_version++;
    }
    unlock();
}

bool mesh_svc_node_user(mesh_net_t net, uint32_t id, uint8_t set, uint8_t clear)
{
    lock();
    mesh_node_t *n = node_find(net, id);
    if (n != NULL) {
        n->user = (uint8_t)((n->user & ~clear) | set);
        s_version++;
    }
    unlock();
    return n != NULL;
}

bool mesh_svc_path_reset(uint32_t id)
{
    lock();
    mesh_node_t *n = node_find(MESH_MC, id);
    if (n != NULL) {
        n->flags &= (uint8_t)~MESH_NODE_PATH;
        n->path_len = 0;
        s_version++;
    }
    unlock();
    return n != NULL;
}

bool mesh_svc_take_news(mesh_net_t *net, mesh_msg_t *out)
{
    if (!s_has_news) {
        return false;
    }
    lock();
    *net = s_news_net;
    *out = s_news;
    s_has_news = false;
    unlock();
    return true;
}

size_t mesh_svc_text_max(mesh_net_t net, int slot)
{
    // In a MeshCore group the sender's name and ": " are part of the text.
    if (net == MESH_MC) {
        return MC_MAX_TEXT - 2 - strlen(s->cfg[net].name);
    }
    const int preset = mesh_svc_slot_preset(slot);
    return preset >= 0 && s_presets[preset].sf >= 11 ? TEXT_MAX_SF11 : TEXT_MAX_MT;
}

mesh_tx_t mesh_svc_can_send(mesh_net_t net, bool direct, int chan, uint32_t peer, const char *text)
{
    if (s == NULL || !mesh_svc_radio_ok()) {
        return MESH_TX_NO_RADIO;
    }
    if (!country_ok()) {
        return MESH_TX_COUNTRY;
    }
    if (s_sending) {
        return MESH_TX_BUSY;
    }
    if (net == MESH_MC && now_utc() == 0) {
        return MESH_TX_NO_CLOCK;
    }
    mesh_node_t node;
    if (direct && (!mesh_svc_node(net, peer, &node) || !(node.flags & MESH_NODE_KEY))) {
        return MESH_TX_NO_KEY;
    }
    if (!direct && !chan_ok(net, chan)) {
        return MESH_TX_ERROR;
    }
    const int way = direct && net == MESH_MT ? mesh_svc_node_slot(&node) * MESH_CHANS_MAX : direct ? 0 : chan;
    const size_t len = strlen(text);
    if (len == 0 || len > mesh_svc_text_max(net, SLOT(way))) {
        return MESH_TX_TOO_LONG;
    }
    const uint32_t ms = mesh_svc_air_ms(rx_of(net, way), len);
    return air_used() + ms > MESH_AIR_LIMIT_MS ? MESH_TX_BUDGET : MESH_TX_OK;
}

mesh_tx_t mesh_svc_send(mesh_net_t net, bool direct, int chan, uint32_t peer, const char *text)
{
    return mesh_svc_send_reply(net, direct, chan, peer, text, 0, false);
}

mesh_tx_t mesh_svc_send_reply(mesh_net_t net, bool direct, int chan, uint32_t peer, const char *text,
                              uint32_t reply, bool reaction)
{
    if (net != MESH_MT) {
        reply = 0;
    }
    if (reply == 0) {
        reaction = false;
    }
    const mesh_tx_t err = mesh_svc_can_send(net, direct, chan, peer, text);
    if (err != MESH_TX_OK) {
        return err;
    }
    s_sending = true;
    lock();
    mesh_msg_t *m = msg_new(net);
    m->direct = direct;
    m->status = MESH_ST_SENDING;
    if (direct) {
        m->peer = peer;
        const mesh_node_t *n = node_find(net, peer);
        if (net == MESH_MT) {
            mt_name(peer, m->who, sizeof(m->who));
        } else {
            strlcpy(m->who, n != NULL ? n->name : "", sizeof(m->who));
        }
    } else {
        m->chan = mesh_svc_chan_hash(net, chan);
        strlcpy(m->chan_name, mesh_svc_chan_name(net, chan), sizeof(m->chan_name));
    }
    strlcpy(m->text, text, sizeof(m->text));
    m->reply = reply;
    m->flags = reaction ? MESH_MSG_REACTION : 0;
    if (!direct) {
        m->flags |= chan_flags(net, chan);
    }
    msg_changed(net, m);
    const job_t j = {.kind = JOB_TEXT, .net = net, .uid = m->uid};
    unlock();
    if (net == MESH_MT) {
        mesh_scan_hold();           // the answer comes with the owner's profile
    }
    if (!queue_job(&j)) {
        // Refused here, the message shows as failed (it can be sent again) and sending stays free.
        set_status(net, j.uid, MESH_ST_FAILED);
        s_sending = false;
        return MESH_TX_BUSY;
    }
    return MESH_TX_OK;
}

mesh_tx_t mesh_svc_resend(mesh_net_t net, uint32_t uid)
{
    mesh_msg_t copy;
    if (!mesh_svc_message(net, uid, &copy) || copy.status == MESH_ST_RECEIVED || copy.status == MESH_ST_SENDING) {
        return MESH_TX_ERROR;
    }
    lock();
    const bool in_ram = msg_find(net, uid) != NULL;
    unlock();
    if (!in_ram) {
        // Only the newest messages can change their state: an older one goes out as a new message.
        return mesh_svc_send_reply(net, copy.direct, copy.direct ? 0 : mesh_svc_msg_chan(net, &copy), copy.peer,
                                   copy.text, copy.reply, (copy.flags & MESH_MSG_REACTION) != 0);
    }
    const mesh_tx_t err = mesh_svc_can_send(net, copy.direct, copy.direct ? 0 : mesh_svc_msg_chan(net, &copy),
                                            copy.peer, copy.text);
    if (err != MESH_TX_OK) {
        return err;
    }
    s_sending = true;
    if (copy.direct && net == MESH_MC && copy.status == MESH_ST_NO_ACK) {
        // The way that worked once may be gone: this time through the whole network.
        lock();
        mesh_node_t *n = node_find(net, copy.peer);
        if (n != NULL) {
            n->flags &= (uint8_t)~MESH_NODE_PATH;
        }
        unlock();
    }
    lock();
    mesh_msg_t *m = msg_find(net, uid);
    if (m != NULL) {
        m->status = MESH_ST_SENDING;
        msg_changed(net, m);
    }
    unlock();
    const job_t j = {.kind = JOB_TEXT, .net = net, .uid = uid};
    if (net == MESH_MT) {
        mesh_scan_hold();
    }
    if (!queue_job(&j)) {
        set_status(net, uid, (mesh_status_t)copy.status);
        s_sending = false;
        return MESH_TX_BUSY;
    }
    return MESH_TX_OK;
}

static mesh_tx_t announce(mesh_net_t net, bool local)
{
    const mesh_tx_t err = mesh_svc_can_send(net, false, 0, 0, "x");
    if (err != MESH_TX_OK) {
        return err;
    }
    s_sending = true;
    const job_t j = {.kind = JOB_ANNOUNCE, .net = net, .local = local};
    if (!queue_job(&j)) {
        s_sending = false;
        return MESH_TX_BUSY;
    }
    return MESH_TX_OK;
}

mesh_tx_t mesh_svc_announce(mesh_net_t net)
{
    return announce(net, false);
}

mesh_tx_t mesh_svc_announce_near(mesh_net_t net)
{
    return announce(net, true);
}

static mesh_tx_t queue_ask(const job_t *j)
{
    const mesh_tx_t err = mesh_svc_can_send(MESH_MT, false, 0, 0, "x");
    if (err != MESH_TX_OK) {
        return err;
    }
    s_sending = true;
    mesh_scan_hold();
    if (!queue_job(j)) {
        s_sending = false;
        return MESH_TX_BUSY;
    }
    return MESH_TX_OK;
}

mesh_tx_t mesh_svc_ask(mesh_ask_t what, uint32_t node)
{
    if (what == MESH_ASK_TRACE && s_trace.waiting) {
        return MESH_TX_BUSY;
    }
    const job_t j = {.kind = JOB_ASK, .net = MESH_MT, .peer = node, .chan = (uint8_t)what};
    const mesh_tx_t err = queue_ask(&j);
    if (err == MESH_TX_OK && what == MESH_ASK_TRACE) {
        lock();
        memset(&s_trace, 0, sizeof(s_trace));
        s_trace.node = node;
        s_trace.asked = now_utc();
        s_trace.waiting = true;
        s_trace_until = esp_timer_get_time() + ACK_WAIT_US + 10000LL * mesh_svc_air_ms(MESH_RX_MT, 0);
        unlock();
    }
    return err;
}

void mesh_svc_trace(mesh_trace_t *out)
{
    lock();
    *out = s_trace;
    unlock();
}

mesh_tx_t mesh_svc_send_position(void)
{
    double lat;
    double lon;
    if (!mesh_host_position(&lat, &lon)) {
        return MESH_TX_ERROR;
    }
    const job_t j = {.kind = JOB_POSITION, .net = MESH_MT};
    return queue_ask(&j);
}

bool mesh_svc_take_error(mesh_tx_t *out)
{
    *out = s_tx_error;
    s_tx_error = MESH_TX_OK;
    return *out != MESH_TX_OK;
}

const char *mesh_svc_tx_text(mesh_tx_t err)
{
    switch (err) {
    case MESH_TX_OK: return "Wysłano";
    case MESH_TX_NO_RADIO: return "Moduł radiowy LoRa nie odpowiada";
    case MESH_TX_COUNTRY: return "W wybranym kraju nadawanie w tym paśmie nie jest dozwolone. Działa sam odbiór.";
    case MESH_TX_BUDGET: return "Limit czasu nadawania w tej godzinie jest wykorzystany. Spróbuj później.";
    case MESH_TX_BUSY: return "Trwa wysyłanie poprzedniej wiadomości";
    case MESH_TX_NO_KEY: return "Ten węzeł nie ogłosił jeszcze swojego klucza";
    case MESH_TX_NO_CLOCK: return "Zegar nie jest ustawiony. Otwórz stronę urządzenia albo połącz je z internetem.";
    case MESH_TX_TOO_LONG: return "Wiadomość jest za długa";
    case MESH_TX_CHANNEL_BUSY: return "Kanał radiowy jest zajęty. Spróbuj ponownie.";
    case MESH_TX_ERROR: break;
    }
    return "Nie udało się wysłać";
}

void mesh_svc_cfg(mesh_net_t net, mesh_net_cfg_t *out)
{
    lock();
    *out = s->cfg[net];
    unlock();
}

// Gives the modem the owner's profiles; only a change interrupts reception.
static void apply_cfg(void)
{
    lr_lora_cfg_t c[2] = {0};
    for (int slot = 0; slot < 2; slot++) {
        const int preset = mesh_svc_slot_preset(slot);
        if (preset >= 0) {
            mesh_svc_preset(preset, &c[slot]);
            const char *name = s->cfg[MESH_MT].chan[0].name;
            c[slot].freq_hz = name[0] != '\0' ? preset_freq(preset, name) : c[slot].freq_hz;
            c[slot].power_dbm = s->cfg[MESH_MT].power_dbm;
        }
    }
    mesh_modem_set_mt(&c[0], &c[1]);
    const lr_lora_cfg_t mc = {.freq_hz = 869618000, .bw_hz = 62500, .sf = 8, .cr = 4, .sync_word = 0x12, .preamble = 32,
                              .power_dbm = s->cfg[MESH_MC].power_dbm};
    mesh_modem_set_mc(&mc);
}

// MeshCore's apps do not take these characters in names.
static void clean_name(char *name)
{
    char *to = name;
    for (const char *p = name; *p != '\0'; p++) {
        if (strchr("[]\\:,?*\r\n", *p) == NULL) {
            *to++ = *p;
        }
    }
    *to = '\0';
}

// Two receivers with the same profile would hear everything twice.
static bool preset2_ok(mesh_net_t net, const mesh_net_cfg_t *c)
{
    return net == MESH_MT && c->preset2 <= PRESETS && c->preset2 != c->preset + 1;
}

void mesh_svc_set_cfg(mesh_net_t net, const mesh_net_cfg_t *cfg)
{
    lock();
    s->cfg[net] = *cfg;
    mesh_net_cfg_t *c = &s->cfg[net];
    c->preset2 = preset2_ok(net, c) ? c->preset2 : 0;
    if (net == MESH_MC) {
        clean_name(c->name);
        c->name[mesh_text_cut(c->name, 24)] = '\0';
    }
    c->power_dbm = c->power_dbm > 22 ? 22 : c->power_dbm < 0 ? 0 : c->power_dbm;
    c->hops = c->hops > 7 ? 7 : c->hops;
    s_dirty_cfg[net] = true;
    s_version++;
    s_msg_version++;
    unlock();
    apply_cfg();
}

static int hex_key(const char *text, uint8_t *out, size_t cap)
{
    const size_t n = strlen(text);
    if (n == 0 || n % 2 != 0 || n / 2 > cap) {
        return -1;
    }
    for (size_t i = 0; i < n; i++) {
        if (!isxdigit((unsigned char)text[i])) {
            return -1;
        }
        const int v = isdigit((unsigned char)text[i]) ? text[i] - '0' : (text[i] | 32) - 'a' + 10;
        out[i / 2] = (uint8_t)(i % 2 == 0 ? v << 4 : out[i / 2] | v);
    }
    return (int)(n / 2);
}

bool mesh_svc_add_chan(mesh_net_t net, const char *name, const char *key)
{
    mesh_chan_t c = {0};
    // Meshtastic allows 11 bytes of name.
    const size_t max = net == MESH_MT ? 11 : sizeof(c.name) - 1;
    if (strlen(name) > max || !mesh_text_ok((const uint8_t *)name, strlen(name))) {
        return false;
    }
    strlcpy(c.name, name, sizeof(c.name));
    int len = hex_key(key, c.key, sizeof(c.key));
    if (net == MESH_MC && key[0] == '\0' && name[0] == '#' && name[1] != '\0') {
        mc_hashtag_key(name, c.key);
        len = 16;
    } else if (net == MESH_MT && key[0] == '\0') {
        c.key[0] = 1;                           // the network's public key
        len = 1;
    } else if (len != 16 && len != 32) {
        size_t n = 0;
        memset(c.key, 0, sizeof(c.key));
        if (mbedtls_base64_decode(c.key, sizeof(c.key), &n, (const unsigned char *)key, strlen(key)) != 0) {
            return false;
        }
        len = (int)n;
    }
    const bool good = net == MESH_MC ? len == 16 : (len == 1 || len == 16 || len == 32);
    if (!good || (name[0] == '\0' && net == MESH_MC)) {
        return false;
    }
    c.key_len = (uint8_t)len;
    lock();
    mesh_net_cfg_t *cfg = &s->cfg[net];
    bool ok = cfg->nchan < MESH_CHANS_MAX;
    for (int i = 0; i < cfg->nchan; i++) {
        ok = ok && !(cfg->chan[i].key_len == c.key_len && memcmp(cfg->chan[i].key, c.key, c.key_len) == 0 &&
                     strcmp(cfg->chan[i].name, c.name) == 0);
    }
    if (ok) {
        cfg->chan[cfg->nchan++] = c;
        s_dirty_cfg[net] = true;
        s_version++;
        s_msg_version++;
    }
    unlock();
    return ok;
}

void mesh_svc_own_id(mesh_net_t net, char *buf, size_t len)
{
    if (net == MESH_MT) {
        snprintf(buf, len, "!%08x", (unsigned)s_me.mt_node);
    } else {
        snprintf(buf, len, "%02x%02x%02x%02x", s_me.mc_public[0], s_me.mc_public[1], s_me.mc_public[2], s_me.mc_public[3]);
    }
}

bool mesh_svc_del_chan(mesh_net_t net, int chan)
{
    lock();
    mesh_net_cfg_t *c = &s->cfg[net];
    const bool ok = chan > 0 && chan < c->nchan;        // the first one stays: the network's own; both profiles lose it
    if (ok) {
        memmove(&c->chan[chan], &c->chan[chan + 1], (size_t)(c->nchan - chan - 1) * sizeof(c->chan[0]));
        c->nchan--;
        memset(&c->chan[c->nchan], 0, sizeof(c->chan[0]));
        c->mute = (uint8_t)((c->mute & ((1 << chan) - 1)) | ((c->mute >> (chan + 1)) << chan));
        c->mute2 = (uint8_t)((c->mute2 & ((1 << chan) - 1)) | ((c->mute2 >> (chan + 1)) << chan));
        s_dirty_cfg[net] = true;
        s_version++;
        s_msg_version++;
    }
    unlock();
    return ok;
}

bool mesh_svc_packet(uint32_t seq, mesh_pk_t *out)
{
    if (s_pk == NULL) {
        return false;
    }
    lock();
    const mesh_pk_t *k = &s_pk[seq % MESH_PK_KEEP];
    const bool ok = seq != 0 && k->seq == seq;
    if (ok) {
        *out = *k;
    }
    unlock();
    return ok;
}

uint32_t mesh_svc_packet_last(void)
{
    return s_pk_seq;
}

int mesh_svc_history(mesh_hist_t *out, int max)
{
    const uint32_t n = s_hist_n;
    int count = n < MESH_HIST_STEPS ? (int)n : MESH_HIST_STEPS;
    count = count < max ? count : max;
    for (int i = 0; i < count; i++) {
        out[i] = s_hist[(n - (uint32_t)count + (uint32_t)i) % MESH_HIST_STEPS];
    }
    return count;
}

void mesh_svc_identity(mesh_identity_t *out)
{
    out->mt_node = s_me.mt_node;
    memcpy(out->mt_secret, s_me.mt_secret, 32);
    memcpy(out->mc_seed, s_me.mc_seed, 32);
}

bool mesh_svc_set_identity(const mesh_identity_t *id)
{
    if (id->mt_node < 4 || id->mt_node == MT_BROADCAST) {
        return false;
    }
    return mesh_store_write("numt", &id->mt_node, 4) && mesh_store_write("idt", id->mt_secret, 32) &&
           mesh_store_write("idc", id->mc_seed, 32);
}

void mesh_svc_public_key(mesh_net_t net, uint8_t key[32])
{
    memcpy(key, net == MESH_MT ? s_me.mt_public : s_me.mc_public, 32);
}

void mesh_svc_wipe(void)
{
    s_frozen = true;
    vTaskDelay(pdMS_TO_TICKS(100));
    // Erasing takes a while and the service may wait for it: no restart in the middle.
    const esp_task_wdt_config_t patient = {.timeout_ms = 600000};
    esp_task_wdt_reconfigure(&patient);
    mesh_store_wipe();
}

// --- Start ---

// Random bytes for keys: the chip's generator mixed with the noise the radio hears.
static void random_key(uint8_t out[32])
{
    uint8_t chip[32];
    esp_fill_random(chip, sizeof(chip));
    for (int i = 0; i < 100 && mesh_radio_head() < 65536; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    size_t n = 0;
    const uint64_t head = mesh_radio_head();
    const int8_t *noise = head > 32768 ? mesh_radio_samples(head - 32768, &n) : NULL;
    const int64_t now = esp_timer_get_time();
    uint8_t h[32];
    mc_sha256(chip, 32, noise, noise != NULL ? n * 2 : 0, h, 32);
    mc_hmac_sha256(chip, 32, h, 32, &now, sizeof(now), out, 32);
}

// A key that is there but could not be read is not written over: the next start may read it.
static void keep_new(const char *key, const void *data, size_t len)
{
    if (mesh_store_missing(key)) {
        mesh_store_write(key, data, len);
    } else {
        ESP_LOGE(TAG, "%s cannot be read: another one until the next start", key);
    }
}

static void make_identity(void)
{
    if (mesh_store_read("idt", &s_me.mt_secret, 32) != 32) {
        random_key(s_me.mt_secret);
        keep_new("idt", s_me.mt_secret, 32);
    }
    mc_x25519_public(s_me.mt_public, s_me.mt_secret);
    if (mesh_store_read("numt", &s_me.mt_node, 4) != 4) {
        do {
            s_me.mt_node = esp_random();
        } while (s_me.mt_node < 0x10000 || s_me.mt_node == MT_BROADCAST);
        keep_new("numt", &s_me.mt_node, 4);
    }
    const bool had = mesh_store_read("idc", s_me.mc_seed, 32) == 32;
    do {
        if (!had) {
            random_key(s_me.mc_seed);
        }
        mc_ed25519_public(s_me.mc_public, s_me.mc_seed);
    } while (!had && (s_me.mc_public[0] == 0x00 || s_me.mc_public[0] == 0xFF));       // reserved by the network
    if (!had) {
        keep_new("idc", s_me.mc_seed, 32);
    }
}

static void default_cfg(mesh_net_t net)
{
    mesh_net_cfg_t *c = &s->cfg[net];
    memset(c, 0, sizeof(*c));
    c->hops = 3;
    c->power_dbm = 22;
    c->nchan = 1;
    // Short Slow is what the Polish communities use, Long Fast the network's own default.
    c->preset = strcmp(mesh_host_country(), "PL") == 0 ? 1 : 4;
    if (net == MESH_MT) {
        snprintf(c->name, sizeof(c->name), "Wayven %04x", (unsigned)(s_me.mt_node & 0xFFFF));
        snprintf(c->short_name, sizeof(c->short_name), "%04x", (unsigned)(s_me.mt_node & 0xFFFF));
        c->chan[0] = (mesh_chan_t){.name = "", .key_len = 1, .key = {1}};
    } else {
        snprintf(c->name, sizeof(c->name), "Wayven %02x%02x", s_me.mc_public[0], s_me.mc_public[1]);
        strlcpy(c->chan[0].name, "Public", sizeof(c->chan[0].name));
        c->chan[0].key_len = 16;
        memcpy(c->chan[0].key, MC_PUBLIC_KEY, 16);
    }
}

static void load(void)
{
    for (int net = 0; net < MESH_NETS; net++) {
        const char *key = net == MESH_MT ? "cfgt" : "cfgc";
        if (mesh_store_read(key, &s->cfg[net], CFG_FIRST) != CFG_FIRST || s->cfg[net].nchan > MESH_CHANS_MAX) {
            default_cfg((mesh_net_t)net);
        }
        uint8_t second[2];
        if (net == MESH_MT && mesh_store_read("cfgt2", second, sizeof(second)) == sizeof(second)) {
            s->cfg[net].preset2 = second[0];
            s->cfg[net].mute2 = second[1];
            s->cfg[net].preset2 = preset2_ok(MESH_MT, &s->cfg[net]) ? second[0] : 0;
        }
        s_uid[net] = mesh_store_last_uid((mesh_net_t)net);
        for (uint32_t uid = s_uid[net] > MESH_KEEP_MAX ? s_uid[net] - MESH_KEEP_MAX + 1 : 1; uid <= s_uid[net]; uid++) {
            mesh_msg_t *m = &s->msg[net][uid % MESH_KEEP_MAX];
            if (!mesh_store_msg((mesh_net_t)net, uid, m)) {
                memset(m, 0, sizeof(*m));
                continue;
            }
            fill_chan_name((mesh_net_t)net, m);
            // Nobody waits for the answer any more.
            if (m->status == MESH_ST_SENDING) {
                m->status = MESH_ST_FAILED;
            } else if (m->direct && (m->status == MESH_ST_SENT || m->status == MESH_ST_RELAYED)) {
                m->status = MESH_ST_NO_ACK;
            }
        }
    }
    mesh_store_nodes_load(s->node);
    spam_read(false);
    for (int i = 0; i < MESH_NETS * MESH_NODES_MAX; i++) {
        s_saved[i] = node_print(&s->node[i]);
    }
    air_restore();
}

static state_t *s_new;

static void start_task(void *arg)
{
    s = s_new;
    make_identity();
    load();
    apply_cfg();
    s_version++;
    svc_task(arg);
}

bool mesh_svc_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_new = heap_caps_calloc(1, sizeof(*s), MALLOC_CAP_SPIRAM);
    s_saved = heap_caps_calloc(MESH_NETS * MESH_NODES_MAX, sizeof(*s_saved), MALLOC_CAP_SPIRAM);
    s_pk = heap_caps_calloc(MESH_PK_KEEP, sizeof(*s_pk), MALLOC_CAP_SPIRAM);
    s_hist = heap_caps_calloc(MESH_HIST_STEPS, sizeof(*s_hist), MALLOC_CAP_SPIRAM);
    s_secret = heap_caps_calloc(MESH_NODES_MAX, 32, MALLOC_CAP_SPIRAM);
    s_secret_id = heap_caps_calloc(MESH_NODES_MAX, 4, MALLOC_CAP_SPIRAM);
    s_queue = xQueueCreateWithCaps(QUEUE_LEN, sizeof(job_t), MALLOC_CAP_SPIRAM);
    s_spam = heap_caps_calloc(1, sizeof(*s_spam), MALLOC_CAP_SPIRAM);
    s_hits = heap_caps_calloc(SPAM_RING, sizeof(*s_hits), MALLOC_CAP_SPIRAM);
    s_spam_lock = xSemaphoreCreateMutex();
    if (s_spam == NULL || s_hits == NULL || s_spam_lock == NULL || s_lock == NULL || s_new == NULL || s_saved == NULL || s_pk == NULL || s_hist == NULL || s_secret == NULL ||
        s_secret_id == NULL || s_queue == NULL || !mesh_store_init()) {
        ESP_LOGE(TAG, "no memory or no storage");
        return false;
    }
    int32_t ppb = 0;
    if (mesh_store_read("share", &s_shared_utc, sizeof(s_shared_utc)) != sizeof(s_shared_utc)) {
        s_shared_utc = 0;
    }
    if (mesh_store_read("xtal", &ppb, sizeof(ppb)) == sizeof(ppb)) {
        mesh_radio_tune(ppb);
    }
    if (!mesh_scan_init() || !mesh_radio_start() || !mesh_modem_start(on_packet)) {
        ESP_LOGE(TAG, "radio or modem did not start");
        return false;
    }
    // The service reads the state before anything uses it. Its stack may live in PSRAM: what writes
    // flash runs in the store's own task.
    if (xTaskCreatePinnedToCoreWithCaps(start_task, "mesh_svc", 12288, NULL, SVC_PRIO, &s_svc_task, SVC_CORE, MALLOC_CAP_SPIRAM) !=
        pdPASS) {
        ESP_LOGE(TAG, "no memory for the service task");
        return false;
    }
    return true;
}

bool mesh_svc_ready(void)
{
    return s != NULL && s_version != 0;
}
