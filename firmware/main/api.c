#include "api.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "ble.h"
#include "cJSON.h"
#include "dev_cfg.h"
#include "driver/temperature_sensor.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mbedtls/constant_time.h"
#include "mc_proto.h"
#include "mesh_crypto.h"
#include "mesh_modem.h"
#include "mesh_names.h"
#include "mesh_radio.h"
#include "mesh_scan.h"
#include "mesh_store.h"
#include "mesh_svc.h"
#include "net.h"
#include "sync.h"
#include "web.h"

static const char *const NET_ID[MESH_NETS] = {"mt", "mc"};
static const char *const RX_ID[MESH_RXS] = {"mt", "mc", "mt2"};
static const char *const YES_NO[2] = {"false", "true"};
#define B(x) YES_NO[(x) ? 1 : 0]

static temperature_sensor_handle_t s_temp;
static uint32_t s_boot_id;

static int fail(sbuf_t *out, int status, const char *text)
{
    out->len = 0;
    sb_add(out, "{\"error\":");
    sb_str(out, text);
    sb_add(out, "}");
    return status;
}

static int done(sbuf_t *out)
{
    sb_add(out, "{\"ok\":true}");
    return 200;
}

static int sent(sbuf_t *out, mesh_tx_t err)
{
    return err == MESH_TX_OK ? done(out) : fail(out, 409, mesh_svc_tx_text(err));
}

// --- Parameters ---

static bool param(const char *q, const char *name, char *out, size_t cap)
{
    const size_t n = strlen(name);
    while (q != NULL && *q != '\0') {
        if (strncmp(q, name, n) == 0 && q[n] == '=') {
            size_t k = 0;
            for (q += n + 1; *q != '\0' && *q != '&' && k + 1 < cap; q++) {
                int hi;
                if (*q == '%' && sscanf(q + 1, "%2x", &hi) == 1) {
                    out[k++] = (char)hi;
                    q += 2;
                } else {
                    out[k++] = *q == '+' ? ' ' : *q;
                }
            }
            out[k] = '\0';
            return true;
        }
        q = strchr(q, '&');
        q = q != NULL ? q + 1 : NULL;
    }
    return false;
}

static uint32_t param_u(const char *q, const char *name, uint32_t other)
{
    char v[16];
    return param(q, name, v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : other;
}

static bool net_of(const char *s, mesh_net_t *net)
{
    for (int i = 0; s != NULL && i < MESH_NETS; i++) {
        if (strcmp(s, NET_ID[i]) == 0) {
            *net = (mesh_net_t)i;
            return true;
        }
    }
    return false;
}

static const char *text_of(const cJSON *j, const char *name)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(j, name));
    return s != NULL ? s : "";
}

static double num_of(const cJSON *j, const char *name, double other)
{
    const cJSON *v = cJSON_GetObjectItem(j, name);
    return cJSON_IsNumber(v) ? v->valuedouble : other;
}

static bool has(const cJSON *j, const char *name)
{
    return cJSON_GetObjectItem(j, name) != NULL;
}

static bool copy_text(char *dst, size_t cap, const char *src)
{
    const size_t n = strlen(src);
    if (n >= cap || !mesh_text_ok((const uint8_t *)src, n)) {
        return false;
    }
    strlcpy(dst, src, cap);
    return true;
}

static mesh_net_cfg_t *net_cfg(mesh_net_t net)
{
    mesh_net_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    if (c != NULL) {
        mesh_svc_cfg(net, c);
    }
    return c;
}

// Name of a Meshtastic profile kept as its number + 1, "" when it is not known.
static const char *profile(int one)
{
    return one > 0 && one <= mesh_svc_preset_count() ? mesh_svc_preset(one - 1, NULL) : "";
}

// Profiles received now, 1 or 2; MeshCore has one.
static int slots(mesh_net_t net)
{
    return net == MESH_MT && mesh_svc_slot_preset(1) >= 0 ? 2 : 1;
}

// --- Conversations: "ch:<index>" or "dm:<node, 8 hex digits>". Channels of Meshtastic's second profile
// go on from MESH_CHANS_MAX ---

typedef struct {
    bool direct;
    int chan;
    uint32_t key;               // as the store files it: the node, or the channel's key
} conv_t;

static bool conv_of(mesh_net_t net, const char *s, conv_t *out)
{
    char *end = NULL;
    if (strncmp(s, "ch:", 3) == 0) {
        mesh_net_cfg_t *cfg = net_cfg(net);
        const long i = strtol(s + 3, &end, 10);
        const bool ok = cfg != NULL && end != s + 3 && *end == '\0' && i >= 0 && i < slots(net) * MESH_CHANS_MAX && i % MESH_CHANS_MAX < cfg->nchan;
        free(cfg);
        if (ok) {
            *out = (conv_t){.chan = (int)i, .key = mesh_svc_chan_key(net, (int)i)};
        }
        return ok;
    }
    if (strncmp(s, "dm:", 3) == 0 && strlen(s) == 11) {
        const unsigned long id = strtoul(s + 3, &end, 16);
        *out = (conv_t){.direct = true, .key = (uint32_t)id};
        return *end == '\0' && id != 0;
    }
    return false;
}

// The same as the phone app writes it: "dm:<node>" or "ch:<key>", also for a channel that was taken away.
static bool conv_key(const char *s, conv_t *out)
{
    char *end = NULL;
    if (strlen(s) != 11 || (strncmp(s, "dm:", 3) != 0 && strncmp(s, "ch:", 3) != 0)) {
        return false;
    }
    *out = (conv_t){.direct = s[0] == 'd', .key = (uint32_t)strtoul(s + 3, &end, 16)};
    return *end == '\0';
}

static bool chan_open(mesh_net_t net, const mesh_net_cfg_t *c, int i)
{
    return net == MESH_MT ? c->chan[i].key_len <= 1 : (i == 0 || c->chan[i].name[0] == '#');
}

static void node_id(mesh_net_t net, const mesh_node_t *n, char *buf, size_t len)
{
    if (net == MESH_MT) {
        snprintf(buf, len, "!%08x", (unsigned)n->id);
    } else {
        snprintf(buf, len, "%02x%02x%02x%02x", n->key[0], n->key[1], n->key[2], n->key[3]);
    }
}

static void msg_json(sbuf_t *b, mesh_net_t net, const mesh_msg_t *m, bool conv)
{
    sb_addf(b, "{\"uid\":%u,\"t\":%u,\"own\":%s,\"st\":%u,\"hops\":%d,\"snr\":%d,\"rssi\":%d,\"peer\":\"%08x\",\"who\":", (unsigned)m->uid,
            (unsigned)m->time, B(m->status != MESH_ST_RECEIVED), m->status, m->hops == 255 ? -1 : m->hops, m->snr, m->rssi,
            (unsigned)m->peer);
    sb_str(b, m->who);
    sb_add(b, ",\"text\":");
    sb_str(b, m->text);
    if (m->packet != 0 && net == MESH_MC && !m->direct && m->status == MESH_ST_RECEIVED) {
        sb_addf(b, ",\"via\":\"%0*x\"", (int)(m->packet >> 24) * 2, (unsigned)(m->packet & 0xFFFFFF));
    } else if (m->packet != 0) {
        sb_addf(b, ",\"pk\":\"%08x\"", (unsigned)m->packet);
    }
    const uint8_t why = m->marks != 0 ? mesh_store_why(m->marks) : 0;
    if (why != 0) {
        sb_addf(b, ",\"sp\":%u", why);                   // hidden, and why (SPAM_*)
    }
    if (m->reply != 0) {
        sb_addf(b, ",\"re\":\"%08x\",\"rx\":%s", (unsigned)m->reply, B(m->flags & MESH_MSG_REACTION));
    }
    if (m->mc_time != 0) {
        sb_addf(b, ",\"mct\":%u", (unsigned)m->mc_time);
    }
    if (net == MESH_MT && MESH_MSG_PRESET(m->flags) != 0) {
        sb_addf(b, ",\"p\":\"%s\"", profile(MESH_MSG_PRESET(m->flags)));
    }
    if (conv) {
        if (m->direct) {
            sb_addf(b, ",\"c\":\"dm:%08x\"", (unsigned)m->peer);
        } else {
            const int i = mesh_svc_msg_chan(net, m);
            if (i >= 0) {
                sb_addf(b, ",\"c\":\"ch:%d\",\"cn\":", i);
                sb_str(b, mesh_svc_chan_name(net, i));
            }
        }
    }
    sb_add(b, "}");
}

// --- State ---

static void add_net(sbuf_t *b)
{
    net_stat_t n;
    net_get(&n);
    static const char *const sta[] = {"off", "connecting", "up", "failed"};
    sb_addf(b, "\"wifi\":{\"on\":%s,\"set\":%s,\"ap\":%s,\"refused\":%u,\"clients\":%d,\"ap_ip\":\"%s\",\"sta\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ch\":%d,\"error\":", B(n.on), B(n.set), B(n.ap), (unsigned)web_strangers(),
            n.ap_clients, n.ap_ip, sta[n.sta], n.sta_ip, n.rssi, n.channel);
    sb_str(b, n.sta_error);
    sb_add(b, "}");
}

static void signal_json(sbuf_t *b, mesh_rx_t rx)
{
    mesh_signal_t sig;
    mesh_svc_signal(rx, &sig);
    if (sig.packets > 0) {
        sb_addf(b, "\"sig\":{\"n\":%d,\"snr\":%d,\"rssi\":%d,\"last_snr\":%d,\"last_rssi\":%d},", sig.packets, sig.snr, sig.rssi, sig.last_snr,
                sig.last_rssi);
    }
}

static long heard_s(const mesh_svc_stat_t *st, mesh_rx_t rx)
{
    return st->last_heard[rx] == UINT32_MAX ? -1L : (long)st->last_heard[rx];
}

static void state_radio(sbuf_t *b, mesh_net_t net, const mesh_svc_stat_t *st, const mesh_net_cfg_t *cfg)
{
    char me[16];
    mesh_svc_own_id(net, me, sizeof(me));
    lr_lora_cfg_t l;
    mesh_modem_get(net, &l);
    sb_addf(b, "{\"id\":\"%s\",\"me\":\"%s\",\"sf\":%u,", NET_ID[net], me, l.sf);
    signal_json(b, (mesh_rx_t)net);
    if (net == MESH_MT) {
        // Profiles received at once. The first one's reception is also that of the network above.
        static EXT_RAM_BSS_ATTR mesh_modem_stat_t ms;
        mesh_modem_stat(&ms, false);
        sb_add(b, "\"profiles\":[");
        for (int i = 0; i < slots(net); i++) {
            const mesh_rx_t rx = i == 0 ? MESH_RX_MT : MESH_RX_MT2;
            mesh_modem_get(rx, &l);
            sb_addf(b, "%s{\"name\":\"%s\",\"sf\":%u,", i ? "," : "", mesh_svc_preset(mesh_svc_slot_preset(i), NULL), l.sf);
            signal_json(b, rx);
            sb_addf(b, "\"text_max\":%u,", (unsigned)mesh_svc_text_max(net, i));
            sb_addf(b, "\"ok\":%s,\"packets\":%u,\"heard_s\":%ld}", B(ms.ready[rx]), (unsigned)st->packets[rx], heard_s(st, rx));
        }
        sb_add(b, "],");
    }
    sb_add(b, "\"name\":");
    sb_str(b, cfg->name);
    sb_addf(b, ",\"nodes\":%d,\"full\":%s,\"unread\":%d,\"packets\":%u,\"bad\":%u,\"sent\":%u,\"heard_s\":%ld,\"text_max\":%u",
            st->nodes[net], B(st->nodes[net] >= MESH_NODES_MAX), st->unread[net], (unsigned)st->packets[net], (unsigned)st->bad[net],
            (unsigned)st->sent[net], heard_s(st, (mesh_rx_t)net),
            (unsigned)mesh_svc_text_max(net, 0));
}

static void state_net(sbuf_t *b, mesh_net_t net, const mesh_svc_stat_t *st, mesh_msg_t *m)
{
    mesh_net_cfg_t *cfg = net_cfg(net);
    mesh_conv_t *conv = heap_caps_malloc(64 * sizeof(*conv), MALLOC_CAP_SPIRAM);
    if (cfg == NULL || conv == NULL) {
        free(cfg);
        free(conv);
        b->bad = true;
        return;
    }
    state_radio(b, net, st, cfg);
    sb_add(b, ",\"chans\":[");
    const int n = mesh_store_convs(net, conv, 64);
    for (int k0 = 0; k0 < slots(net) * cfg->nchan; k0++) {
        const int place = k0 % cfg->nchan;
        const int slot = k0 / cfg->nchan;
        const int i = slot * MESH_CHANS_MAX + place;
        const uint32_t key = mesh_svc_chan_key(net, i);
        const mesh_conv_t *c = NULL;
        for (int k = 0; k < n && c == NULL; k++) {
            c = !conv[k].direct && conv[k].key == key ? &conv[k] : NULL;
        }
        sb_addf(b, "%s{\"c\":\"ch:%d\",\"slot\":%d,\"open\":%s,\"mute\":%s,\"count\":%d,\"unread\":%d,\"name\":", k0 ? "," : "", i, slot,
                B(chan_open(net, cfg, place)), B(((slot ? cfg->mute2 : cfg->mute) >> place) & 1), c ? c->count : 0, c ? c->unread : 0);
        sb_str(b, mesh_svc_chan_name(net, i));
        if (c != NULL && c->show_uid != 0 && mesh_svc_message(net, c->show_uid, m)) {
            sb_add(b, ",\"last\":");
            msg_json(b, net, m, false);
        }
        sb_add(b, "}");
    }
    sb_add(b, "],\"dms\":[");
    for (int k = 0, i = 0; k < n; k++) {
        if (!conv[k].direct || conv[k].show_uid == 0) {
            continue;                                   // of a channel, or of a blocked sender
        }
        mesh_node_t node;
        const bool known = mesh_svc_node(net, conv[k].key, &node);
        const bool last = mesh_svc_message(net, conv[k].show_uid, m);
        sb_addf(b, "%s{\"c\":\"dm:%08x\",\"slot\":%d,\"mute\":%s,\"count\":%d,\"unread\":%d,\"name\":", i++ ? "," : "", (unsigned)conv[k].key,
                known && net == MESH_MT ? mesh_svc_node_slot(&node) : 0, B(known && (node.user & MESH_USER_MUTE)), conv[k].count, conv[k].unread);
        sb_str(b, known && node.name[0] != '\0' ? node.name : last ? m->who : "");
        if (last) {
            sb_add(b, ",\"last\":");
            msg_json(b, net, m, false);
        }
        sb_add(b, "}");
    }
    sb_add(b, "]}");
    free(cfg);
    free(conv);
}

static void state_dev(sbuf_t *b, const dev_cfg_t *d, const mesh_svc_stat_t *stat)
{
    const mesh_svc_stat_t st = *stat;
    mesh_trace_t tr;
    mesh_svc_trace(&tr);
    sb_addf(b, "{\"boot\":%u,\"build\":\"%02x%02x%02x%02x\",\"version\":\"%s\",\"now\":%lld,\"up\":%lld,\"setup\":%s,\"radio\":%s,\"ver\":%u,\"msg_ver\":%u,\"pk\":%u,",
            (unsigned)s_boot_id, esp_app_get_description()->app_elf_sha256[0], esp_app_get_description()->app_elf_sha256[1],
            esp_app_get_description()->app_elf_sha256[2], esp_app_get_description()->app_elf_sha256[3], esp_app_get_description()->version, (long long)time(NULL), (long long)(esp_timer_get_time() / 1000000),
            B(d->setup_done), B(st.radio), (unsigned)mesh_svc_version(), (unsigned)(mesh_svc_msg_version() + mesh_store_version()),
            (unsigned)mesh_svc_packet_last());
    sb_addf(b, "\"lang\":\"%s\",\"radar\":%s,\"ap_open\":%s,", dev_lang(d), B(mesh_scan_on()), B(d->ap_pass[0] == '\0'));
    bool spam;
    uint8_t find;
    int level;
    mesh_store_spam_mode(&spam, &find, &level);
    sb_addf(b, "\"spam\":{\"on\":%s,\"v\":%u},", B(spam), (unsigned)mesh_store_spam_crc());
    sb_addf(b, "\"tx\":%s,\"air_ms\":%u,\"air_limit\":%u,\"nerd\":%s,\"tiles\":%s,\"pin\":%s,\"host\":\"%s\",\"trace\":%s,", B(d->country[0] != '\0'),
            (unsigned)st.air_ms, (unsigned)st.air_limit_ms, B(d->nerd), B(d->tiles), B(d->pin[0] != '\0'), d->host, B(tr.waiting));
    double lat;
    double lon;
    if (mesh_host_position(&lat, &lon)) {
        dev_gps_t g;
        dev_gps_get(&g);
        const bool live = d->gps && g.valid;
        sb_addf(b, "\"pos\":{\"lat\":%.6f,\"lon\":%.6f,\"gps\":%s,\"age\":%lld,\"acc\":%.0f},", lat, lon, B(d->gps),
                live ? (long long)((esp_timer_get_time() - g.at_us) / 1000000) : -1LL, live ? (double)g.acc_m : 0.0);
    }
    mesh_tx_t err;
    if (mesh_svc_take_error(&err)) {
        sb_add(b, "\"tx_error\":");
        sb_str(b, mesh_svc_tx_text(err));
        sb_add(b, ",");
    }
    add_net(b);
    sb_add(b, ",");
    ble_json(b);
}

static int get_state(sbuf_t *b)
{
    mesh_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (m == NULL || d == NULL) {
        free(m);
        free(d);
        return fail(b, 500, "Brak pamięci");
    }
    dev_cfg_get(d);
    mesh_svc_stat_t st;
    mesh_svc_get(&st);
    state_dev(b, d, &st);
    sb_add(b, ",\"nets\":[");
    for (int i = 0; i < MESH_NETS; i++) {
        sb_add(b, i ? "," : "");
        state_net(b, (mesh_net_t)i, &st, m);
    }
    sb_add(b, "]}");
    free(m);
    free(d);
    return 200;
}

// --- Messages ---

static void conv_head(sbuf_t *b, mesh_net_t net, const conv_t *c)
{
    char title[64];
    const char *note = "";
    char id[16] = "";
    bool can = true;
    bool mute = false;
    int slot = c->direct ? 0 : c->chan / MESH_CHANS_MAX;
    if (c->direct) {
        mesh_node_t n;
        const bool known = mesh_svc_node(net, c->key, &n);
        if (known) {
            node_id(net, &n, id, sizeof(id));
            mute = n.user & MESH_USER_MUTE;
            slot = net == MESH_MT ? mesh_svc_node_slot(&n) : 0;
        }
        strlcpy(title, known && n.name[0] != '\0' ? n.name : id, sizeof(title));
        if (title[0] == '\0') {
            snprintf(title, sizeof(title), "%08x", (unsigned)c->key);
        }
        can = known && (n.flags & MESH_NODE_KEY) && (net == MESH_MT || n.type == MC_NODE_CHAT);
        note = !known || !(n.flags & MESH_NODE_KEY) ? "Klucz nieznany: odpisać można po jego ogłoszeniu"
               : (n.flags & MESH_NODE_KEY_DIFF) ? "Uwaga: węzeł ogłosił później inny klucz"
                                                : "Wiadomość prywatna, szyfrowana kluczem węzła";
    } else {
        strlcpy(title, mesh_svc_chan_name(net, c->chan), sizeof(title));
        mesh_net_cfg_t *cfg = net_cfg(net);
        if (cfg != NULL) {
            note = chan_open(net, cfg, c->chan % MESH_CHANS_MAX) ? "Kanał publiczny: każdy może czytać" : "Kanał z własnym kluczem";
            mute = ((slot ? cfg->mute2 : cfg->mute) >> (c->chan % MESH_CHANS_MAX)) & 1;
            free(cfg);
        }
    }
    sb_add(b, "\"title\":");
    sb_str(b, title);
    sb_addf(b, ",\"id\":\"%s\",\"slot\":%d,\"can_write\":%s,\"mute\":%s,\"sub\":", id, slot, B(can), B(mute));
    sb_str(b, note);
}

static int get_msgs(const char *q, sbuf_t *b)
{
    char v[24];
    mesh_net_t net;
    conv_t c;
    if (!param(q, "net", v, sizeof(v)) || !net_of(v, &net) || !param(q, "c", v, sizeof(v)) || !conv_of(net, v, &c)) {
        return fail(b, 400, "Nie ma takiej rozmowy");
    }
    uint32_t n = param_u(q, "n", 40);
    n = n < 1 ? 1 : n > 100 ? 100 : n;
    uint32_t uids[101];
    const uint32_t ver = mesh_svc_msg_version() + mesh_store_version();
    const int got = mesh_store_page(net, c.direct, c.key, param_u(q, "before", 0), uids, (int)n + 1);
    sb_addf(b, "{\"msg_ver\":%u,\"more\":%s,", (unsigned)ver, B(got > (int)n));
    conv_head(b, net, &c);
    sb_add(b, ",\"msgs\":[");
    mesh_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    const int show = got > (int)n ? (int)n : got;
    for (int i = show - 1, k = 0; i >= 0 && m != NULL; i--) {
        if (mesh_svc_message(net, uids[i], m)) {
            sb_add(b, k++ ? "," : "");
            msg_json(b, net, m, false);
        }
    }
    // Our newest message may still be on its way to the log.
    free(m);
    sb_add(b, "]}");
    return 200;
}

static int get_search(const char *q, sbuf_t *b)
{
    char text[64];
    if (!param(q, "q", text, sizeof(text)) || strlen(text) < 2) {
        return fail(b, 400, "Wpisz co najmniej dwa znaki");
    }
    mesh_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    sb_add(b, "{\"found\":[");
    for (int net = 0, k = 0; net < MESH_NETS && m != NULL; net++) {
        uint32_t uids[50];
        const int n = mesh_store_search((mesh_net_t)net, text, 0, uids, 50);
        for (int i = 0; i < n; i++) {
            if (mesh_svc_message((mesh_net_t)net, uids[i], m) && !mesh_store_hides(m->marks)) {
                sb_addf(b, "%s{\"net\":\"%s\",\"m\":", k++ ? "," : "", NET_ID[net]);
                msg_json(b, (mesh_net_t)net, m, true);
                sb_add(b, "}");
            }
        }
    }
    free(m);
    sb_add(b, "]}");
    return 200;
}

// --- Nodes ---

static void mac_json(sbuf_t *b, const uint8_t mac[6])
{
    static const uint8_t none[6];
    if (memcmp(mac, none, 6) != 0) {
        sb_add(b, ",\"mac\":");
        sb_hex(b, mac, 6);
    }
}

static void node_json(sbuf_t *b, mesh_net_t net, const mesh_node_t *n)
{
    char id[16];
    node_id(net, n, id, sizeof(id));
    const bool named = n->flags & MESH_NODE_NAMED;
    sb_addf(b, "{\"id\":\"%s\",\"key\":\"%08x\",\"name\":", id, (unsigned)n->id);
    sb_str(b, n->name);
    sb_add(b, ",\"short\":");
    sb_str(b, n->short_name);
    sb_add(b, ",\"kind\":");
    sb_str(b, net == MESH_MT ? (named ? mesh_mt_role_name(n->type) : "") : mesh_mc_type_name(n->type));
    sb_add(b, ",\"hw\":");
    sb_str(b, net == MESH_MT && named ? mesh_mt_hw_name(n->hw) : "");
    sb_addf(b, ",\"type\":%u,\"hwn\":%u,\"fav\":%s,\"mute\":%s,\"mqtt\":%s,\"licensed\":%s,\"key_diff\":%s,\"can_write\":%s", n->type, n->hw,
            B(n->user & MESH_USER_FAV), B(n->user & MESH_USER_MUTE), B(n->flags & MESH_NODE_MQTT), B(n->flags & MESH_NODE_LICENSED),
            B(n->flags & MESH_NODE_KEY_DIFF), B((n->flags & MESH_NODE_KEY) && (net == MESH_MT || n->type == MC_NODE_CHAT)));
    sb_addf(b, ",\"heard\":%u,\"first\":%u,\"packets\":%u,\"hops\":%d,\"relay\":%u", (unsigned)n->heard, (unsigned)n->first,
            (unsigned)n->packets, n->hops == 255 ? -1 : n->hops, n->relay);
    if (net == MESH_MT && n->preset != 0) {
        sb_addf(b, ",\"p\":\"%s\"", profile(n->preset));
    }
    if (n->flags & MESH_NODE_KEY) {
        sb_add(b, ",\"pub\":");
        sb_hex(b, n->key, 32);
    }
    mac_json(b, n->mac);
    if (n->rssi != 0) {
        sb_addf(b, ",\"snr\":%d,\"rssi\":%d", n->snr, n->rssi);
    }
    if (n->flags & MESH_NODE_POS) {
        sb_addf(b, ",\"lat\":%.6f,\"lon\":%.6f,\"pos_t\":%u", n->lat_e7 / 1e7, n->lon_e7 / 1e7, (unsigned)n->pos_time);
        if (n->pos_bits > 0 && n->pos_bits < 32) {
            sb_addf(b, ",\"pos_err\":%.0f", ldexp(1.0, 31 - n->pos_bits) * 1e-7 * 111320.0);
        }
        if (n->info & MESH_INFO_ALT) {
            sb_addf(b, ",\"alt\":%d", n->alt_m);
        }
    }
    if (n->info & MESH_INFO_DEVICE) {
        sb_addf(b, ",\"bat\":%u,\"volt\":%.2f,\"chu\":%.1f,\"airu\":%.1f,\"up\":%u", n->battery, n->volt_mv / 1000.0, n->chan_util / 10.0,
                n->air_util / 10.0, (unsigned)n->uptime_s);
    }
    if (n->info & MESH_INFO_TEMP) {
        sb_addf(b, ",\"temp\":%.1f", n->temp_c10 / 10.0);
    }
    if (n->info & MESH_INFO_HUMID) {
        sb_addf(b, ",\"humid\":%u", n->humid);
    }
    if (n->info & MESH_INFO_PRESS) {
        sb_addf(b, ",\"press\":%.1f", n->press_hpa10 / 10.0);
    }
    if (n->telem != 0) {
        sb_addf(b, ",\"telem\":%u", (unsigned)n->telem);
    }
    if (net == MESH_MC && n->advert != 0) {
        sb_addf(b, ",\"advert\":%u", (unsigned)n->advert);
    }
    if (net == MESH_MC && (n->flags & MESH_NODE_PATH)) {
        const int size = (n->path_len >> 6) + 1;
        sb_add(b, ",\"path\":[");
        for (int h = 0; h < mc_hops(n->path_len) && (h + 1) * size <= (int)sizeof(n->path); h++) {
            sb_add(b, h ? "," : "");
            sb_hex(b, n->path + h * size, (size_t)size);
        }
        sb_add(b, "]");
    }
    sb_add(b, "}");
}

static int get_nodes(const char *q, sbuf_t *b)
{
    char v[8];
    mesh_net_t net;
    if (!param(q, "net", v, sizeof(v)) || !net_of(v, &net)) {
        return fail(b, 400, "Nie ma takiej sieci");
    }
    mesh_node_t *list = heap_caps_malloc(MESH_NODES_MAX * sizeof(*list), MALLOC_CAP_SPIRAM);
    if (list == NULL) {
        return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
    }
    const uint32_t ver = mesh_svc_version();
    const int n = mesh_svc_nodes(net, list, MESH_NODES_MAX);
    sb_addf(b, "{\"ver\":%u,\"max\":%d,\"nodes\":[", (unsigned)ver, MESH_NODES_MAX);
    for (int i = 0; i < n; i++) {
        sb_add(b, i ? "," : "");
        node_json(b, net, &list[i]);
    }
    free(list);
    sb_add(b, "]}");
    return 200;
}

// --- For the phone app: only what it has not got yet ---

// A message with the key of its conversation, which stays the same when channels move or go away.
static void log_msg(sbuf_t *b, mesh_net_t net, const mesh_msg_t *m)
{
    sb_addf(b, "{\"k\":\"%s:%08x\"", m->direct ? "dm" : "ch", (unsigned)(m->direct ? m->peer : mesh_store_conv(m)));
    if (!m->direct) {
        sb_add(b, ",\"cn\":");
        sb_str(b, m->chan_name);
    }
    if (m->marks & SPAM_AUTO) {
        sb_addf(b, ",\"sa\":%u", m->marks & SPAM_AUTO);    // what the filter found, whether it is on now or not
    }
    sb_add(b, ",\"m\":");
    msg_json(b, net, m, false);
    sb_add(b, "}");
}

// Messages older than `before` (0: from the newest) and newer than `since`, newest first.
static void log_part(sbuf_t *b, mesh_net_t net, uint32_t before, uint32_t since, int max)
{
    uint32_t uids[101];
    max = max < 1 ? 1 : max > 100 ? 100 : max;
    mesh_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    const int n = m != NULL ? mesh_store_search(net, "", before, uids, max + 1) : 0;
    b->bad = b->bad || m == NULL;
    sb_add(b, "\"msgs\":[");
    int i = 0;
    for (int k = 0; i < n && i < max && uids[i] > since; i++) {
        if (mesh_svc_message(net, uids[i], m)) {
            sb_add(b, k++ ? "," : "");
            log_msg(b, net, m);
        }
    }
    sb_addf(b, "],\"more\":%s", B(i == max && n > max && uids[i] > since));
    free(m);
}

static int get_log(const char *q, sbuf_t *b)
{
    char v[8];
    mesh_net_t net;
    if (!param(q, "net", v, sizeof(v)) || !net_of(v, &net)) {
        return fail(b, 400, "Nie ma takiej sieci");
    }
    sb_add(b, "{");
    log_part(b, net, param_u(q, "before", 0), param_u(q, "since", 0), (int)param_u(q, "n", 100));
    sb_add(b, "}");
    return 200;
}

// What the owner deleted, here or with another phone. After the messages: one deleted in between is then told too.
static void gone_json(sbuf_t *b, uint32_t since)
{
#define SYNC_GONE (2 * MESH_GONE_SECTOR)
    mesh_gone_t *g = heap_caps_malloc(SYNC_GONE * sizeof(*g), MALLOC_CAP_SPIRAM);
    if (g == NULL) {
        b->bad = true;
        return;
    }
    bool more;
    const int n = mesh_store_gone(&since, g, SYNC_GONE, &more);
    // Apart from what was deleted: an older app would delete these.
    sb_add(b, ",\"spam_found\":[");
    for (int i = 0, k = 0; i < n; i++) {
        if (g[i].spam) {
            sb_addf(b, "%s[\"%s\",%u,%u]", k++ ? "," : "", NET_ID[g[i].net], (unsigned)g[i].uid, g[i].found);
        }
    }
    sb_add(b, "],\"gone\":[");
    for (int i = 0, k = 0; i < n; i++) {
        if (g[i].spam) {
            continue;
        }
        sb_addf(b, "%s[\"%s\",%u", k++ ? "," : "", NET_ID[g[i].net], (unsigned)g[i].uid);
        if (g[i].conv) {
            sb_addf(b, ",\"%s:%08x\"", g[i].direct ? "dm" : "ch", (unsigned)g[i].key);
        }
        sb_add(b, "]");
    }
    sb_addf(b, "],\"d\":%u,\"d_more\":%s", (unsigned)since, B(more));
    free(g);
}

// sync?boot=B&n=V&d=D&mt=U&mc=U&mto=U.U&mco=U.U: the start of the device, the newest node change and
// the last deletion the app knows, its newest message of each network, and its own messages whose fate is still open.
static int get_sync(const char *q, sbuf_t *b)
{
#define SYNC_MSGS  30
#define SYNC_NODES 100
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    mesh_conv_t *conv = heap_caps_malloc(64 * sizeof(*conv), MALLOC_CAP_SPIRAM);
    sync_node_t *change = heap_caps_malloc(SYNC_NODES * sizeof(*change), MALLOC_CAP_SPIRAM);
    mesh_msg_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    mesh_net_cfg_t *cfg[MESH_NETS] = {net_cfg(MESH_MT), net_cfg(MESH_MC)};
    b->bad = d == NULL || conv == NULL || change == NULL || m == NULL || cfg[0] == NULL || cfg[1] == NULL;
    if (!b->bad) {
        dev_cfg_get(d);
        uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)d, sizeof(*d));
        for (int net = 0; net < MESH_NETS; net++) {
            crc = esp_rom_crc32_le(crc, (const uint8_t *)cfg[net], sizeof(*cfg[net]));
        }
        mesh_svc_stat_t st;
        mesh_svc_get(&st);
        state_dev(b, d, &st);
        sb_addf(b, ",\"cfg\":%u,\"nets\":[", (unsigned)crc);
        for (int net = 0; net < MESH_NETS; net++) {
            sb_add(b, net ? "," : "");
            state_radio(b, (mesh_net_t)net, &st, cfg[net]);
            sb_addf(b, ",\"last\":%u,", (unsigned)mesh_store_last_uid((mesh_net_t)net));
            log_part(b, (mesh_net_t)net, 0, param_u(q, NET_ID[net], 0), SYNC_MSGS);
            sb_add(b, ",\"own\":[");
            char own[128];
            char *next = param(q, net == MESH_MT ? "mto" : "mco", own, sizeof(own)) ? own : NULL;
            for (int k = 0; next != NULL && *next != '\0';) {
                const uint32_t uid = (uint32_t)strtoul(next, &next, 10);
                next += *next == '.' ? 1 : (ptrdiff_t)strlen(next);
                if (mesh_svc_message((mesh_net_t)net, uid, m)) {
                    sb_add(b, k++ ? "," : "");
                    log_msg(b, (mesh_net_t)net, m);
                }
            }
            sb_add(b, "],\"reads\":[");
            const int n = mesh_store_convs((mesh_net_t)net, conv, 64);
            for (int i = 0; i < n; i++) {
                sb_addf(b, "%s[\"%s:%08x\",%u]", i ? "," : "", conv[i].direct ? "dm" : "ch", (unsigned)conv[i].key, (unsigned)conv[i].read_uid);
            }
            sb_add(b, "]}");
        }
        bool full;
        bool more;
        uint32_t since = param_u(q, "boot", 0) == s_boot_id ? param_u(q, "n", 0) : 0;
        const int n = sync_nodes(since, change, SYNC_NODES, &full, &more);
        sb_add(b, "],\"nodes\":[");
        for (int i = 0; i < n; i++) {
            mesh_node_t node;
            since = change[i].ver;
            sb_addf(b, "%s[\"%s\",", i ? "," : "", NET_ID[change[i].net]);
            if (!change[i].gone && mesh_svc_node((mesh_net_t)change[i].net, change[i].id, &node)) {
                node_json(b, (mesh_net_t)change[i].net, &node);
            } else {
                sb_addf(b, "\"%08x\"", (unsigned)change[i].id);
            }
            sb_add(b, "]");
        }
        sb_addf(b, "],\"n\":%u,\"full\":%s,\"rest\":%s", (unsigned)since, B(full), B(more));
        char d_at[12];
        if (param(q, "d", d_at, sizeof(d_at))) {
            gone_json(b, (uint32_t)strtoul(d_at, NULL, 10));
        }
        sb_add(b, "}");
    }
    free(d);
    free(conv);
    free(change);
    free(m);
    free(cfg[0]);
    free(cfg[1]);
    return 200;
}

// --- For the curious ---

static int get_packets(const char *q, sbuf_t *b)
{
    const uint32_t last = mesh_svc_packet_last();
    uint32_t from = param_u(q, "since", 0) + 1;
    const uint32_t oldest = last > MESH_PK_KEEP - 4 ? last - (MESH_PK_KEEP - 4) + 1 : 1;
    from = from < oldest || from > last + 1 ? oldest : from;
    mesh_pk_t *p = heap_caps_malloc(sizeof(*p), MALLOC_CAP_SPIRAM);
    sb_addf(b, "{\"last\":%u,\"packets\":[", (unsigned)last);
    for (uint32_t seq = from, k = 0; seq <= last && p != NULL; seq++) {
        if (!mesh_svc_packet(seq, p)) {
            continue;
        }
        sb_addf(b, "%s{\"seq\":%u,\"t\":%u,\"up\":%u,\"net\":\"%s\",\"tx\":%s,\"st\":%u,\"port\":%d,\"air\":%u,\"snr\":%.1f,\"rssi\":%d,\"cfo\":%.0f,"
                   "\"cr\":%u,\"sf\":%u,\"bw\":%u,\"p\":%d,\"pre\":%u,\"d\":", k++ ? "," : "", (unsigned)p->seq, (unsigned)p->time, (unsigned)p->up_ms, NET_ID[p->net],
                B(p->tx), p->state, p->port, (unsigned)p->air_ms, (double)p->snr, p->rssi, (double)p->cfo_hz, p->cr, p->sf, (unsigned)p->bw_hz, p->preset,
                p->preamble);
        sb_hex(b, p->data, p->len);
        sb_add(b, "}");
    }
    free(p);
    sb_add(b, "]}");
    return 200;
}

// Which profiles are used around here (mesh_scan.h).
static int get_radar(sbuf_t *b)
{
    mesh_scan_t *r = heap_caps_malloc(sizeof(*r), MALLOC_CAP_SPIRAM);
    if (r == NULL) {
        return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
    }
    mesh_scan_get(r);
    sb_addf(b, "{\"on\":%s,\"held\":%s,\"run_s\":%u,\"left_s\":%u,\"max_nodes\":%d,\"rows\":[", B(r->on), B(r->held), (unsigned)r->run_s, (unsigned)r->left_s,
            MESH_SCAN_NODES);
    for (int i = 0; i < MESH_SCAN_ROWS; i++) {
        const mesh_scan_row_t *t = &r->row[i];
        sb_addf(b, "%s{\"p\":%d,\"now\":%s,\"s\":%u,\"n\":%u,\"bad\":%u,\"air\":%u,\"open\":%u,\"nodes\":%u,\"direct\":%u,\"chans\":%u,\"last\":%d", i ? "," : "",
                i < MESH_PRESETS ? i : -1, B(t->now), (unsigned)t->listened_s, (unsigned)t->packets, (unsigned)t->bad, (unsigned)t->air_ms,
                (unsigned)t->open, t->nodes, t->direct, t->chans, (int)t->last_s);
        if (t->packets > 0) {
            sb_addf(b, ",\"snr\":%d,\"rssi\":%d", t->snr, t->rssi);
        }
        sb_add(b, "}");
    }
    free(r);
    sb_add(b, "]}");
    return 200;
}

static int post_radar(const cJSON *j, sbuf_t *b)
{
    const int minutes = (int)num_of(j, "minutes", 0);       // 0 ends it
    if (minutes < 0 || minutes > 24 * 60) {
        return fail(b, 400, "Wartość spoza zakresu");
    }
    if (minutes > 0 && !mesh_svc_radio_ok()) {
        return fail(b, 503, mesh_svc_tx_text(MESH_TX_NO_RADIO));
    }
    mesh_scan_start(minutes);
    return done(b);
}

// Where the processor's time goes, since the last question but at least a second: both cores (all but
// the idle tasks) and the tasks that live as long as the program. Wi-Fi and the pages are the rest.
static const struct { const char *task; uint8_t core; } CPU_TASKS[] = {{"mesh_radio", 1}, {"modem_mt", 1}, {"modem_mt2", 0}, {"modem_mc", 0},
                                                                      {"mesh_svc", 0}};
#define CPU_N (sizeof(CPU_TASKS) / sizeof(CPU_TASKS[0]))

static void cpu_json(sbuf_t *b)
{
    static TaskHandle_t task[CPU_N];
    static uint32_t last[2 + CPU_N];
    static float part[2 + CPU_N];
    static int64_t at;
    const int64_t now = esp_timer_get_time();
    if (now - at >= 1000000) {
        for (size_t i = 0; i < 2 + CPU_N; i++) {
            uint32_t t = 0;
            if (i < 2) {
                t = (uint32_t)ulTaskGetIdleRunTimeCounterForCore((BaseType_t)i);
            } else {
                task[i - 2] = task[i - 2] != NULL ? task[i - 2] : xTaskGetHandle(CPU_TASKS[i - 2].task);
                if (task[i - 2] != NULL) {
                    TaskStatus_t st;
                    vTaskGetInfo(task[i - 2], &st, pdFALSE, eRunning);      // the state is not asked for: no search
                    t = (uint32_t)st.ulRunTimeCounter;
                }
            }
            const float p = at != 0 && now - at < 60000000 ? (float)(t - last[i]) / (float)(now - at) : 0;
            part[i] = i < 2 && at != 0 ? 1.0f - p : p;
            part[i] = part[i] < 0 ? 0 : part[i] > 1 ? 1 : part[i];
            last[i] = t;
        }
        at = now;
    }
    sb_addf(b, "\"cpu\":[%.3f,%.3f],\"tasks\":[", (double)part[0], (double)part[1]);
    for (size_t i = 0; i < CPU_N; i++) {
        sb_addf(b, "%s{\"id\":\"%s\",\"core\":%u,\"part\":%.3f}", i ? "," : "", CPU_TASKS[i].task, CPU_TASKS[i].core, (double)part[2 + i]);
    }
    sb_add(b, "],");
}

static int get_stats(sbuf_t *b)
{
    mesh_svc_stat_t st;
    mesh_svc_get(&st);
    mesh_radio_stat_t r;
    mesh_radio_get(&r, false);
    mesh_radio_gaps_t g;
    mesh_radio_gaps(&g);
    static EXT_RAM_BSS_ATTR mesh_modem_stat_t m;
    mesh_modem_stat(&m, false);
    mesh_store_stat_t s;
    mesh_store_stat(&s);
    float temp = 0;
    if (s_temp != NULL) {
        temperature_sensor_get_celsius(s_temp, &temp);
    }
    static const char *const why[] = {"nieznany", "włączenie zasilania", "przycisk RESET", "programowy", "błąd programu", "watchdog przerwań",
                                      "watchdog zadań", "watchdog", "wybudzenie", "spadek napięcia", "SDIO", "USB", "JTAG", "eFuse",
                                      "zasilanie", "blokada procesora"};
    const int reset = (int)esp_reset_reason();
    const uint32_t in = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    sb_add(b, "{\"sys\":{");
    cpu_json(b);
    sb_addf(b, "\"temp\":%.1f,\"ram\":%u,\"ram_min\":%u,\"ram_block\":%u,\"psram\":%u,\"psram_min\":%u,\"up\":%lld,\"reset\":", (double)temp,
            (unsigned)heap_caps_get_free_size(in), (unsigned)heap_caps_get_minimum_free_size(in),
            (unsigned)heap_caps_get_largest_free_block(in), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
            (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM), (long long)(esp_timer_get_time() / 1000000));
    sb_str(b, reset >= 0 && reset < 16 ? why[reset] : why[0]);
    const esp_app_desc_t *a = esp_app_get_description();
    sb_addf(b, ",\"version\":\"%s\",\"built\":\"%s %s\",\"idf\":\"%s\",\"slot\":\"%s\"},", a->version, a->date, a->time, a->idf_ver,
            esp_ota_get_running_partition()->label);
    sb_addf(b, "\"store\":{\"messages\":%d,\"fill\":%d,\"bytes\":%u,\"oldest\":%u,\"node_fill\":%d,\"erases\":%u,\"failed\":%u,\"lost\":%u},",
            s.messages, s.msg_fill, (unsigned)s.msg_bytes, (unsigned)s.oldest, s.node_fill, (unsigned)s.erases, (unsigned)s.failed,
            (unsigned)st.lost);
    sb_addf(b, "\"radio\":{\"ok\":%s,\"rom\":\"%u.%u\",\"spi\":%d,\"rssi\":%.1f,\"gain\":%u,\"ppb\":%d,\"fifo\":%d,\"gap_us\":%u,\"restarts\":%u,"
               "\"losses\":%u,\"bus\":%u,\"error\":", B(st.radio), r.info.rom_major, r.info.rom_minor, r.info.spi_hz, (double)r.rssi_dbm, r.gain_step,
            (int)st.crystal_ppb, r.max_level, (unsigned)r.max_gap_us, (unsigned)r.restarts, (unsigned)(r.losses + r.underruns),
            (unsigned)r.bus_errors);
    sb_str(b, r.error);
    sb_addf(b, ",\"minute\":{\"ms\":%u,\"tx\":%u,\"fifo\":%u,\"spi\":%u,\"other\":%u},\"pairs\":%u,\"mixed\":%u,\"skipped\":%u},", (unsigned)g.window_ms,
            (unsigned)g.gap_ms[MESH_GAP_TX], (unsigned)g.gap_ms[MESH_GAP_FIFO], (unsigned)g.gap_ms[MESH_GAP_SPI],
            (unsigned)g.gap_ms[MESH_GAP_OTHER], (unsigned)m.pairs, (unsigned)m.pairs_mixed, (unsigned)m.skipped_ms);
    sb_addf(b, "\"air\":{\"used\":%u,\"limit\":%u},\"nets\":[", (unsigned)st.air_ms, (unsigned)st.air_limit_ms);
    for (int i = 0; i < (slots(MESH_MT) == 2 ? MESH_RXS : MESH_RX_MT2); i++) {
        mesh_svc_rx_t x;
        mesh_svc_rx((mesh_rx_t)i, &x);
        lr_lora_cfg_t l;
        mesh_modem_get((mesh_rx_t)i, &l);
        sb_addf(b, "%s{\"id\":\"%s\",\"ok\":%s,\"freq\":%u,\"bw\":%u,\"sf\":%u,\"cr\":%u,\"pre\":%u,\"sync\":%u,\"dbm\":%d,\"load\":%.3f,\"lag\":%u,\"lag_max\":%u,", i ? "," : "",
                RX_ID[i], B(m.ready[i]), (unsigned)l.freq_hz, (unsigned)l.bw_hz, l.sf, l.cr + 4, l.preamble, l.sync_word, l.power_dbm, (double)m.load[i],
                (unsigned)m.lag_ms[i], (unsigned)m.max_lag_ms[i]);
        sb_addf(b, "\"good\":%u,\"bad\":%u,\"sent\":%u,\"senders\":%u,\"readable\":%u,\"no_key\":%u,\"dropped\":%u,\"candidates\":%u,\"syncs\":%u,"
                   "\"headers\":%u,\"cfo\":%d,\"cfo_min\":%d,\"cfo_max\":%d}", (unsigned)st.packets[i], (unsigned)st.bad[i], (unsigned)(i < MESH_NETS ? st.sent[i] : 0),
                (unsigned)x.senders, (unsigned)x.readable, (unsigned)x.no_key, (unsigned)x.dropped, (unsigned)m.rx[i].candidates,
                (unsigned)m.rx[i].syncs, (unsigned)m.rx[i].headers, (int)x.cfo_hz, (int)x.cfo_min_hz, (int)x.cfo_max_hz);
    }
    sb_addf(b, "],\"hist\":{\"step\":%d,\"now\":%lld,\"good\":[", MESH_HIST_STEP_S, (long long)((esp_timer_get_time() / 1000000) % MESH_HIST_STEP_S));
    mesh_hist_t *h = heap_caps_malloc(MESH_HIST_STEPS * sizeof(*h), MALLOC_CAP_SPIRAM);
    const int n = h != NULL ? mesh_svc_history(h, MESH_HIST_STEPS) : 0;
    for (int i = 0; i < n; i++) {
        sb_addf(b, "%s[%u,%u,%u]", i ? "," : "", h[i].good[0], h[i].good[1], h[i].good[2]);
    }
    sb_add(b, "],\"bad\":[");
    for (int i = 0; i < n; i++) {
        sb_addf(b, "%s[%u,%u,%u]", i ? "," : "", h[i].bad[0], h[i].bad[1], h[i].bad[2]);
    }
    sb_add(b, "],\"air\":[");
    for (int i = 0; i < n; i++) {
        sb_addf(b, "%s[%u,%u,%u,%u]", i ? "," : "", (unsigned)h[i].air_ms[0], (unsigned)h[i].air_ms[1], (unsigned)h[i].tx_ms,
                (unsigned)h[i].air_ms[2]);
    }
    sb_add(b, "],\"noise\":[");
    for (int i = 0; i < n; i++) {
        sb_addf(b, "%s%.1f", i ? "," : "", h[i].noise_half_dbm / 2.0);
    }
    free(h);
    sb_add(b, "]},");
    add_net(b);
    sb_add(b, "}");
    return 200;
}

#define FFT_N    512
#define FFT_RUNS 24

static void fft(float *re, float *im)
{
    for (int i = 1, j = 0; i < FFT_N; i++) {
        int bit = FFT_N >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        const float wr = cosf(-2 * (float)M_PI / len);
        const float wi = sinf(-2 * (float)M_PI / len);
        for (int i = 0; i < FFT_N; i += len) {
            float cr = 1;
            float ci = 0;
            for (int k = i; k < i + len / 2; k++) {
                const int q = k + len / 2;
                const float xr = re[q] * cr - im[q] * ci;
                const float xi = re[q] * ci + im[q] * cr;
                re[q] = re[k] - xr;
                im[q] = im[k] - xi;
                re[k] += xr;
                im[k] += xi;
                const float t = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = t;
            }
        }
    }
}

// The 500 kHz the radio hears, in 256 steps: mean and highest level of the latest quarter of a
// second, in dB above full scale / 2^15 (the page shows differences only).
static int get_spectrum(sbuf_t *b)
{
    static float window[FFT_N];
    float *w = heap_caps_malloc(4 * FFT_N * sizeof(float), MALLOC_CAP_INTERNAL);
    if (w == NULL) {
        return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
    }
    float *re = w;
    float *im = w + FFT_N;
    float *mean = w + 2 * FFT_N;
    float *top = w + 3 * FFT_N;
    memset(mean, 0, 2 * FFT_N * sizeof(float));
    if (window[FFT_N / 2] == 0) {
        for (int i = 0; i < FFT_N; i++) {
            window[i] = 0.5f - 0.5f * cosf(2 * (float)M_PI * i / FFT_N);
        }
    }
    const uint64_t head = mesh_radio_head();
    int runs = 0;
    for (int r = 0; r < FFT_RUNS && head > 110000; r++) {
        size_t n = 0;
        const int8_t *iq = mesh_radio_samples(head - 100000 + (uint64_t)r * 4000, &n);
        if (iq == NULL || n < FFT_N) {
            continue;
        }
        for (int i = 0; i < FFT_N; i++) {
            re[i] = iq[2 * i] * window[i];
            im[i] = iq[2 * i + 1] * window[i];
        }
        fft(re, im);
        for (int i = 0; i < FFT_N; i++) {
            const float p = re[i] * re[i] + im[i] * im[i];
            mean[i] += p;
            top[i] = p > top[i] ? p : top[i];
        }
        runs++;
        if (r % 4 == 3) {
            vTaskDelay(1);
        }
    }
    sb_addf(b, "{\"centre\":869525000,\"span\":%d,\"mean\":[", MESH_IQ_RATE);
    for (int part = 0; part < 2; part++) {
        const float *v = part == 0 ? mean : top;
        for (int i = 0; i < FFT_N && runs > 0; i += 2) {
            const int k = (i + FFT_N / 2) % FFT_N;
            const float p = (v[k] + v[k + 1]) / (part == 0 ? 2.0f * runs : 2.0f);
            sb_addf(b, "%s%.1f", i ? "," : "", (double)(10 * log10f(p + 1e-3f)));
        }
        sb_add(b, part == 0 ? "],\"top\":[" : "]}");
    }
    free(w);
    return 200;
}

static int get_trace(sbuf_t *b)
{
    mesh_trace_t t;
    mesh_svc_trace(&t);
    sb_addf(b, "{\"node\":\"%08x\",\"asked\":%u,\"waiting\":%s,\"done\":%s,\"snr\":%.1f,\"ways\":[", (unsigned)t.node, (unsigned)t.asked, B(t.waiting),
            B(t.done), (double)t.snr_db);
    for (int w = 0; w < 2; w++) {
        sb_addf(b, "%s{\"nodes\":[", w ? "," : "");
        for (int i = 0; i < t.route.count[w]; i++) {
            sb_addf(b, "%s\"%08x\"", i ? "," : "", (unsigned)t.route.node[w][i]);
        }
        sb_add(b, "],\"snr\":[");
        for (int i = 0; i < t.route.snr_count[w]; i++) {
            if (t.route.snr_q[w][i] == -128) {
                sb_add(b, i ? ",null" : "null");
            } else {
                sb_addf(b, "%s%.2f", i ? "," : "", t.route.snr_q[w][i] / 4.0);
            }
        }
        sb_add(b, "]}");
    }
    sb_add(b, "]}");
    return 200;
}

// --- Settings ---

static int get_cfg(sbuf_t *b)
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (d == NULL) {
        return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
    }
    dev_cfg_get(d);
    sb_add(b, "{\"dev\":{\"ap_ssid\":");
    sb_str(b, d->ap_ssid);
    sb_add(b, ",\"ssid\":");
    sb_str(b, d->ssid);
    sb_addf(b, ",\"ap_locked\":%s,\"join\":%s,\"host\":\"%s\",\"country\":\"%s\",\"pin\":%s,\"sleep_min\":%u,\"tiles\":%s,\"nerd\":%s", B(d->ap_pass[0] != '\0'),
            B(d->join), d->host, d->country, B(d->pin[0] != '\0'), d->sleep_min, B(d->tiles), B(d->nerd));
    if (d->has_pos) {
        sb_addf(b, ",\"lat\":%.6f,\"lon\":%.6f", d->lat, d->lon);
    }
    sb_addf(b, ",\"gps\":%s,\"share_min\":%u,\"share_bits\":%d,\"lang\":\"%s\"", B(d->gps), d->share_min, mesh_host_precision(), d->lang);
    free(d);
    sb_add(b, "},\"presets\":[");
    for (int i = 0; i < mesh_svc_preset_count(); i++) {
        lr_lora_cfg_t l;
        const char *name = mesh_svc_preset(i, &l);
        sb_addf(b, "%s{\"name\":\"%s\",\"sf\":%u,\"bw\":%u,\"cr\":%u,\"freq\":%u}", i ? "," : "", name, l.sf, (unsigned)l.bw_hz, l.cr + 4,
                (unsigned)l.freq_hz);
    }
    sb_add(b, "],\"nets\":[");
    for (int net = 0; net < MESH_NETS; net++) {
        mesh_net_cfg_t *c = net_cfg((mesh_net_t)net);
        if (c == NULL) {
            b->bad = true;
            break;
        }
        uint8_t pub[32];
        mesh_svc_public_key((mesh_net_t)net, pub);
        char me[16];
        mesh_svc_own_id((mesh_net_t)net, me, sizeof(me));
        sb_addf(b, "%s{\"id\":\"%s\",\"me\":\"%s\",\"pub\":", net ? "," : "", NET_ID[net], me);
        sb_hex(b, pub, 32);
        sb_add(b, ",\"name\":");
        sb_str(b, c->name);
        sb_add(b, ",\"short\":");
        sb_str(b, c->short_name);
        sb_add(b, ",\"region\":");
        sb_str(b, c->region);
        sb_addf(b, ",\"preset\":%u,\"preset2\":%d,\"hops\":%u,\"dbm\":%d,\"ack\":%s,\"position\":%s,\"answer\":%s,\"announce_h\":%u,\"chans\":[", c->preset, c->preset2 - 1, c->hops,
                c->power_dbm, B(c->ack), B(c->position), B(c->answer), c->announce_h);
        for (int i = 0; i < c->nchan; i++) {
            sb_addf(b, "%s{\"name\":", i ? "," : "");
            sb_str(b, mesh_svc_chan_name((mesh_net_t)net, i));
            sb_addf(b, ",\"own\":%s,\"hash\":%u,\"open\":%s,\"mute\":%s,\"mute2\":%s,\"k\":\"%08x\",\"k2\":\"%08x\",\"key\":", B(c->chan[i].name[0] != '\0'),
                    mesh_svc_chan_hash((mesh_net_t)net, i), B(chan_open((mesh_net_t)net, c, i)), B((c->mute >> i) & 1), B((c->mute2 >> i) & 1),
                    (unsigned)mesh_svc_chan_key((mesh_net_t)net, i), slots((mesh_net_t)net) == 2 ? (unsigned)mesh_svc_chan_key((mesh_net_t)net, MESH_CHANS_MAX + i) : 0u);
            sb_hex(b, c->chan[i].key, c->chan[i].key_len);
            sb_add(b, "}");
        }
        sb_add(b, "]}");
        free(c);
    }
    sb_add(b, "]}");
    return 200;
}

static int post_net_cfg(const cJSON *j, sbuf_t *b)
{
    mesh_net_t net;
    if (!net_of(text_of(j, "net"), &net)) {
        return fail(b, 400, "Nie ma takiej sieci");
    }
    mesh_net_cfg_t *c = net_cfg(net);
    if (c == NULL) {
        return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
    }
    const char *bad = NULL;
    if (has(j, "name") && (text_of(j, "name")[0] == '\0' || !copy_text(c->name, sizeof(c->name), text_of(j, "name")))) {
        bad = "Nazwa może mieć od 1 do 33 bajtów";
    }
    if (has(j, "short") && (text_of(j, "short")[0] == '\0' || strlen(text_of(j, "short")) > 4 ||
                            !copy_text(c->short_name, sizeof(c->short_name), text_of(j, "short")))) {
        bad = "Krótka nazwa może mieć do 4 bajtów (litera ze znakiem liczy się jak dwa)";
    }
    if (has(j, "region") && !copy_text(c->region, sizeof(c->region), text_of(j, "region"))) {
        bad = "Region może mieć do 23 znaków";
    }
    const int preset = (int)num_of(j, "preset", c->preset);
    const int preset2 = (int)num_of(j, "preset2", c->preset2 - 1);      // -1: none
    const int hops = (int)num_of(j, "hops", c->hops);
    const int dbm = (int)num_of(j, "dbm", c->power_dbm);
    const int every = (int)num_of(j, "announce_h", c->announce_h);
    if (preset < 0 || preset >= mesh_svc_preset_count() || hops < 0 || hops > 7 || dbm < 0 || dbm > 22 || every < 0 || every > 168 ||
        (every > 0 && every < 3)) {
        bad = "Wartość spoza zakresu";
    }
    if (preset2 < -1 || preset2 >= mesh_svc_preset_count() || (net == MESH_MC && preset2 != -1)) {
        bad = "Wartość spoza zakresu";
    } else if (preset2 == preset && has(j, "preset2")) {
        bad = "Wybierz dwa różne profile";
    }
    c->preset2 = (uint8_t)(preset2 == preset ? 0 : preset2 + 1);
    c->preset = (uint8_t)preset;
    c->hops = (uint8_t)hops;
    c->power_dbm = (int8_t)dbm;
    c->announce_h = (uint8_t)every;
    c->ack = has(j, "ack") ? cJSON_IsTrue(cJSON_GetObjectItem(j, "ack")) : c->ack;
    c->position = has(j, "position") ? cJSON_IsTrue(cJSON_GetObjectItem(j, "position")) : c->position;
    c->answer = has(j, "answer") ? cJSON_IsTrue(cJSON_GetObjectItem(j, "answer")) : c->answer;
    if (bad == NULL) {
        mesh_svc_set_cfg(net, c);
    }
    free(c);
    return bad != NULL ? fail(b, 400, bad) : done(b);
}

static bool host_ok(const char *s)
{
    const size_t n = strlen(s);
    if (n == 0 || n > 24 || s[0] == '-' || s[n - 1] == '-') {
        return false;
    }
    for (; *s != '\0'; s++) {
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-')) {
            return false;
        }
    }
    return true;
}

static int post_dev_cfg(const cJSON *j, sbuf_t *b)
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (d == NULL) {
        return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
    }
    dev_cfg_get(d);
    const char *bad = NULL;
    bool wifi = false;
    if (has(j, "country")) {
        const char *cc = text_of(j, "country");
        if (strlen(cc) == 2 || cc[0] == '\0') {
            strlcpy(d->country, cc, sizeof(d->country));
        } else {
            bad = "Zły kod kraju";
        }
    }
    if (has(j, "lang")) {
        const char *lang = text_of(j, "lang");
        if (lang[0] == '\0' || dev_lang_ok(lang)) {
            strlcpy(d->lang, lang, sizeof(d->lang));
        } else {
            bad = "Wartość spoza zakresu";
        }
    }
    if (has(j, "host")) {
        if (host_ok(text_of(j, "host"))) {
            strlcpy(d->host, text_of(j, "host"), sizeof(d->host));
        } else {
            bad = "Adres może mieć małe litery bez znaków, cyfry i łącznik, do 24 znaków";
        }
    }
    if (has(j, "ap_ssid")) {
        if (text_of(j, "ap_ssid")[0] == '\0' || !copy_text(d->ap_ssid, sizeof(d->ap_ssid), text_of(j, "ap_ssid"))) {
            bad = "Nazwa sieci może mieć od 1 do 32 bajtów";
        }
        wifi = true;
    }
    if (has(j, "ap_pass")) {
        // There is no way back to an open network but the button on the device.
        if (text_of(j, "ap_pass")[0] == '\0') {
            bad = "Własna sieć musi mieć hasło";
        } else if (!dev_pass_ok(text_of(j, "ap_pass"))) {
            bad = "Hasło własnej sieci musi mieć od 12 do 63 znaków, w tym małą i dużą literę, cyfrę i znak specjalny, bez liter ze znakami";
        } else {
            strlcpy(d->ap_pass, text_of(j, "ap_pass"), sizeof(d->ap_pass));
        }
        wifi = true;
    }
    if (has(j, "ssid")) {
        const size_t n = strlen(text_of(j, "pass"));
        if (text_of(j, "ssid")[0] == '\0' || strlen(text_of(j, "ssid")) > 32) {
            bad = "Wybierz sieć";
        } else if (n != 0 && (n < 8 || n > 64 || (n == 64 && strspn(text_of(j, "pass"), "0123456789abcdefABCDEF") != 64))) {
            bad = "Hasło sieci Wi-Fi ma od 8 do 63 znaków";     // 64 hexadecimal digits: the key itself
        } else {
            strlcpy(d->ssid, text_of(j, "ssid"), sizeof(d->ssid));
            strlcpy(d->pass, text_of(j, "pass"), sizeof(d->pass));
            d->join = true;
        }
        wifi = true;
    }
    if (has(j, "join")) {
        d->join = cJSON_IsTrue(cJSON_GetObjectItem(j, "join")) && d->ssid[0] != '\0';
        wifi = true;
    }
    if (has(j, "pin")) {
        const size_t n = strlen(text_of(j, "pin"));
        if (n != 0 && (n < 4 || n > 16)) {
            bad = "PIN musi mieć od 4 do 16 znaków";
        } else {
            strlcpy(d->pin, text_of(j, "pin"), sizeof(d->pin));
            esp_fill_random(d->salt, sizeof(d->salt));      // every browser logs in again
        }
    }
    if (has(j, "lat") || has(j, "lon")) {
        const double lat = num_of(j, "lat", 999);
        const double lon = num_of(j, "lon", 999);
        d->has_pos = lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180;
        d->lat = d->has_pos ? lat : 0;
        d->lon = d->has_pos ? lon : 0;
        d->gps = false;                         // typed in: from now on this one counts
        d->pos_time = 0;
    }
    d->gps = has(j, "gps") ? cJSON_IsTrue(cJSON_GetObjectItem(j, "gps")) : d->gps;
    if (has(j, "share_min")) {
        const int v = (int)num_of(j, "share_min", 0);
        d->share_min = (uint16_t)(v <= 0 ? 0 : v < 5 ? 5 : v > 2880 ? 2880 : v);
    }
    if (has(j, "share_bits")) {
        const int v = (int)num_of(j, "share_bits", 16);
        d->share_bits = (uint8_t)(v < 11 ? 11 : v > 32 ? 32 : v);
    }
    if (has(j, "sleep_min")) {
        const int v = (int)num_of(j, "sleep_min", 0);
        d->sleep_min = (uint16_t)(v < 0 ? 0 : v > 1440 ? 1440 : v > 0 && v < 5 ? 5 : v);
    }
    d->tiles = has(j, "tiles") ? cJSON_IsTrue(cJSON_GetObjectItem(j, "tiles")) : d->tiles;
    d->nerd = has(j, "nerd") ? cJSON_IsTrue(cJSON_GetObjectItem(j, "nerd")) : d->nerd;
    // Also a device that joins another network needs a password: its own network comes back when the other is gone.
    const bool first = !d->setup_done && cJSON_IsTrue(cJSON_GetObjectItem(j, "setup_done"));
    if (first && d->ap_pass[0] == '\0' && bad == NULL) {
        bad = "Własna sieć musi mieć hasło";
    }
    d->setup_done = d->setup_done || first;
    d->bt_off = has(j, "bt") ? !cJSON_IsTrue(cJSON_GetObjectItem(j, "bt")) : d->bt_off;
    d->wifi_off = has(j, "wifi") ? !cJSON_IsTrue(cJSON_GetObjectItem(j, "wifi")) : d->wifi_off;
    if (d->wifi_off && d->bt_off) {
        bad = "Wi-Fi i Bluetooth nie mogą być wyłączone jednocześnie";
    }
    if (bad != NULL) {
        free(d);
        return fail(b, 400, bad);
    }
    const bool ok = dev_cfg_set(d);
    free(d);
    if (!ok) {
        return fail(b, 500, "Nie udało się zapisać ustawień");
    }
    if (wifi) {
        net_apply(first && has(j, "ssid"));     // whoever does this over our network wants to see whether it worked
    }
    if (cJSON_IsTrue(cJSON_GetObjectItem(j, "wifi"))) {
        net_wake();
    }
    if (wifi || has(j, "bt")) {
        ble_apply();                    // it is called as our own network is
    }
    return done(b);
}

static int post_chan(const cJSON *j, sbuf_t *b)
{
    mesh_net_t net;
    if (!net_of(text_of(j, "net"), &net)) {
        return fail(b, 400, "Nie ma takiej sieci");
    }
    const cJSON *del = cJSON_GetObjectItem(j, "del");
    if (cJSON_IsNumber(del)) {
        return mesh_svc_del_chan(net, del->valueint) ? done(b) : fail(b, 400, "Tego kanału nie można usunąć");
    }
    const cJSON *mute = cJSON_GetObjectItem(j, "mute");
    if (cJSON_IsNumber(mute)) {
        mesh_net_cfg_t *c = net_cfg(net);
        const int place = mute->valueint % MESH_CHANS_MAX;
        if (c == NULL || mute->valueint < 0 || mute->valueint >= slots(net) * MESH_CHANS_MAX || place >= c->nchan) {
            free(c);
            return fail(b, 400, "Nie ma takiego kanału");
        }
        if (mute->valueint >= MESH_CHANS_MAX) {
            c->mute2 ^= (uint8_t)(1u << place);
        } else {
            c->mute ^= (uint8_t)(1u << place);
        }
        mesh_svc_set_cfg(net, c);
        free(c);
        return done(b);
    }
    return mesh_svc_add_chan(net, text_of(j, "name"), text_of(j, "key"))
               ? done(b)
               : fail(b, 400, net == MESH_MT ? "Nie dodano: nazwa do 11 bajtów, klucz 16 lub 32 bajty (base64 albo szesnastkowo), najwyżej 8 kanałów"
                                             : "Nie dodano: podaj #nazwę albo nazwę i klucz 16 bajtów (szesnastkowo albo base64), najwyżej 8 kanałów");
}

// --- Changes: messages and nodes ---

static int post_send(const cJSON *j, sbuf_t *b)
{
    mesh_net_t net;
    conv_t c;
    if (!net_of(text_of(j, "net"), &net) || !conv_of(net, text_of(j, "c"), &c)) {
        return fail(b, 400, "Nie ma takiej rozmowy");
    }
    char t[MESH_TEXT_MAX];
    if (strlen(text_of(j, "text")) >= sizeof(t)) {
        return fail(b, 409, mesh_svc_tx_text(MESH_TX_TOO_LONG));
    }
    strlcpy(t, text_of(j, "text"), sizeof(t));
    size_t n = strlen(t);
    while (n > 0 && (t[n - 1] == ' ' || t[n - 1] == '\n')) {
        t[--n] = '\0';
    }
    if (n == 0 || !mesh_text_ok((const uint8_t *)t, n)) {
        return fail(b, 400, "Napisz wiadomość");
    }
    const uint32_t reply = (uint32_t)strtoul(text_of(j, "reply"), NULL, 16);
    return sent(b, mesh_svc_send_reply(net, c.direct, c.chan, c.direct ? c.key : 0, t, reply, cJSON_IsTrue(cJSON_GetObjectItem(j, "reaction"))));
}

static int post_conv(const char *what, const cJSON *j, sbuf_t *b)
{
    mesh_net_t net;
    conv_t c;
    if (!net_of(text_of(j, "net"), &net)) {
        return fail(b, 400, "Nie ma takiej sieci");
    }
    const uint32_t uid = (uint32_t)num_of(j, "uid", 0);
    if (strcmp(what, "resend") == 0) {
        return sent(b, mesh_svc_resend(net, uid));
    }
    if (strcmp(what, "delmsg") == 0) {
        return mesh_store_delete_msg(net, uid) ? done(b) : fail(b, 404, "Nie ma takiej wiadomości");
    }
    const bool all = strcmp(what, "delconv") == 0;
    if (!(all && conv_key(text_of(j, "k"), &c)) && !conv_of(net, text_of(j, "c"), &c)) {
        return fail(b, 400, "Nie ma takiej rozmowy");
    }
    if (strcmp(what, "read") == 0) {
        mesh_svc_mark_read(net, c.direct, c.key);
        return done(b);
    }
    return mesh_store_delete_conv(net, c.direct, c.key, (uint32_t)num_of(j, "upto", 0)) ? done(b) : fail(b, 500, "Nie udało się usunąć rozmowy");
}

static int post_node(const cJSON *j, sbuf_t *b)
{
    mesh_net_t net;
    const uint32_t id = (uint32_t)strtoul(text_of(j, "key"), NULL, 16);
    if (!net_of(text_of(j, "net"), &net) || id == 0) {
        return fail(b, 400, "Nie ma takiego węzła");
    }
    const char *act = text_of(j, "act");
    static const struct { const char *name; uint8_t set, clear; } bits[] = {{"fav", MESH_USER_FAV, 0}, {"unfav", 0, MESH_USER_FAV},
                                                                           {"mute", MESH_USER_MUTE, 0}, {"unmute", 0, MESH_USER_MUTE}};
    for (size_t i = 0; i < sizeof(bits) / sizeof(bits[0]); i++) {
        if (strcmp(act, bits[i].name) == 0) {
            return mesh_svc_node_user(net, id, bits[i].set, bits[i].clear) ? done(b) : fail(b, 404, "Nie ma takiego węzła");
        }
    }
    if (strcmp(act, "forget") == 0) {
        mesh_svc_forget_node(net, id);
        return done(b);
    }
    if (strcmp(act, "path") == 0 && net == MESH_MC) {
        return mesh_svc_path_reset(id) ? done(b) : fail(b, 404, "Nie ma takiego węzła");
    }
    static const char *const ask[] = {"trace", "info", "position", "telemetry"};
    for (int i = 0; i < 4 && net == MESH_MT; i++) {
        if (strcmp(act, ask[i]) == 0) {
            return sent(b, mesh_svc_ask((mesh_ask_t)i, id));
        }
    }
    return fail(b, 400, "Nie ma takiej czynności");
}

// --- Spam filter ---

static const char *const RULE_ID[] = {"", "block", "allow", "block_name", "allow_name", "block_word"};

// spam?caught=1: the settings and the owner's list, and with caught also who sent what is hidden now.
static int get_spam(const char *q, sbuf_t *b)
{
#define CAUGHT_MAX 150
    spam_cfg_t *c = heap_caps_malloc(sizeof(*c), MALLOC_CAP_SPIRAM);
    if (c == NULL) {
        return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
    }
    mesh_store_spam_get(c);
    sb_addf(b, "{\"on\":%s,\"find\":%u,\"level\":%u,\"flood\":%d,\"max\":%d,\"list\":[", B(c->on), c->find, c->level, spam_flood(c->level), SPAM_RULES_MAX);
    for (int i = 0; i < c->count; i++) {
        const spam_rule_t *r = &c->rule[i];
        sb_addf(b, "%s{\"k\":\"%s\"", i ? "," : "", RULE_ID[r->kind]);
        if (r->kind == SPAM_BLOCK || r->kind == SPAM_ALLOW) {
            sb_addf(b, ",\"net\":\"%s\",\"id\":\"%08x\"", NET_ID[r->net], (unsigned)r->id);
            mac_json(b, r->mac);
        }
        sb_add(b, ",\"t\":");
        sb_str(b, r->text);
        sb_add(b, "}");
    }
    free(c);
    sb_add(b, "]");
    if (param_u(q, "caught", 0) != 0) {
        mesh_caught_t *g = heap_caps_malloc(CAUGHT_MAX * sizeof(*g), MALLOC_CAP_SPIRAM);
        if (g == NULL) {
            return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
        }
        int all;
        const int n = mesh_store_caught(g, CAUGHT_MAX, &all);
        sb_addf(b, ",\"hidden\":%d,\"caught\":[", all);
        for (int i = 0; i < n; i++) {
            sb_addf(b, "%s{\"net\":\"%s\",\"dm\":%s,\"id\":\"%08x\",\"sp\":%u,\"n\":%d,\"t\":%u,\"who\":", i ? "," : "", NET_ID[g[i].net], B(g[i].direct),
                    (unsigned)g[i].id, g[i].marks, g[i].count, (unsigned)g[i].time);
            sb_str(b, g[i].who);
            sb_add(b, ",\"text\":");
            sb_str(b, g[i].text);
            if (g[i].via != 0) {
                sb_addf(b, ",\"via\":\"%0*x\"", (int)(g[i].via >> 24) * 2, (unsigned)(g[i].via & 0xFFFFFF));
            }
            sb_add(b, "}");
        }
        free(g);
        sb_add(b, "]");
    }
    sb_add(b, "}");
    return 200;
}

typedef struct {
    const cJSON *j;
    const char *bad;
} spam_job_t;

static const char *spam_rule_from(const cJSON *j, spam_rule_t *r)
{
    memset(r, 0, sizeof(*r));
    for (int i = 1; i < (int)(sizeof(RULE_ID) / sizeof(RULE_ID[0])); i++) {
        r->kind = strcmp(text_of(j, "k"), RULE_ID[i]) == 0 ? (uint8_t)i : r->kind;
    }
    mesh_net_t net = MESH_MT;
    const bool sender = r->kind == SPAM_BLOCK || r->kind == SPAM_ALLOW;
    if (r->kind == 0 || (sender && !net_of(text_of(j, "net"), &net)) || !copy_text(r->text, sizeof(r->text), text_of(j, "t"))) {
        return "Wartość spoza zakresu";
    }
    r->net = (uint8_t)net;
    r->id = sender ? (uint32_t)strtoul(text_of(j, "id"), NULL, 16) : 0;
    for (int i = 0; i < 6 && sender && strlen(text_of(j, "mac")) == 12; i++) {
        unsigned v;
        r->mac[i] = sscanf(text_of(j, "mac") + 2 * i, "%2x", &v) == 1 ? (uint8_t)v : 0;
    }
    return NULL;
}

// Adds and takes away, one or more at a time.
static void spam_rules(spam_cfg_t *c, const cJSON *list, bool add, spam_job_t *job)
{
    const cJSON *one = cJSON_IsArray(list) ? list->child : list;
    for (; one != NULL && job->bad == NULL; one = cJSON_IsArray(list) ? one->next : NULL) {
        spam_rule_t r;
        job->bad = spam_rule_from(one, &r);
        if (job->bad != NULL) {
            return;
        }
        if (!add) {
            spam_drop(c, &r);
            continue;
        }
        mesh_node_t node;
        const bool known = r.id != 0 && mesh_svc_node((mesh_net_t)r.net, r.id, &node);
        static const uint8_t none[6];
        if (known) {
            memcpy(r.mac, memcmp(node.mac, none, 6) != 0 ? node.mac : r.mac, 6);
            if (r.text[0] == '\0') {
                strlcpy(r.text, node.name, sizeof(r.text));
            }
        }
        const spam_put_t put = spam_put(c, &r);
        if (put != SPAM_PUT) {
            job->bad = put == SPAM_PUT_FULL ? "Lista filtra jest pełna: najwyżej 100 wpisów"
                       : r.kind == SPAM_BLOCK || r.kind == SPAM_ALLOW ? "Podaj numer węzła, a w MeshCore klucz albo nazwę" : "Wpisz co najmniej 3 znaki";
        }
    }
}

static bool spam_edit(spam_cfg_t *c, void *arg)
{
    spam_job_t *job = arg;
    const cJSON *j = job->j;
    c->on = has(j, "on") ? cJSON_IsTrue(cJSON_GetObjectItem(j, "on")) : c->on;
    c->find = (uint8_t)num_of(j, "find", c->find) & SPAM_AUTO;
    const int level = (int)num_of(j, "level", c->level);
    if (level < 0 || level > 2) {
        job->bad = "Wartość spoza zakresu";
        return false;
    }
    c->level = (uint8_t)level;
    if (has(j, "del")) {
        spam_rules(c, cJSON_GetObjectItem(j, "del"), false, job);
    }
    if (has(j, "add")) {
        spam_rules(c, cJSON_GetObjectItem(j, "add"), true, job);
        // One device may be on the list of nodes under more than one number.
        mesh_node_t *list = job->bad == NULL ? heap_caps_malloc(MESH_NODES_MAX * sizeof(*list), MALLOC_CAP_SPIRAM) : NULL;
        const int n = list != NULL ? mesh_svc_nodes(MESH_MT, list, MESH_NODES_MAX) : 0;
        for (int i = 0; i < n; i++) {
            spam_follow(c, MESH_MT, list[i].id, list[i].mac, list[i].name);
        }
        free(list);
    }
    return job->bad == NULL;
}

static int post_spam(const cJSON *j, sbuf_t *b)
{
    spam_job_t job = {.j = j};
    const bool ok = mesh_svc_spam_change(spam_edit, &job);
    return ok ? done(b) : fail(b, job.bad != NULL ? 400 : 500, job.bad != NULL ? job.bad : "Nie udało się zapisać ustawień");
}

// --- PIN ---

static void token_make(const dev_cfg_t *d, char out[33])
{
    uint8_t h[16];
    mc_hmac_sha256(d->salt, sizeof(d->salt), d->pin, strlen(d->pin), NULL, 0, h, sizeof(h));
    for (int i = 0; i < 16; i++) {
        snprintf(out + 2 * i, 3, "%02x", h[i]);
    }
}

bool api_pin_set(void)
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (d == NULL) {
        return true;
    }
    dev_cfg_get(d);
    const bool set = d->pin[0] != '\0';
    free(d);
    return set;
}

static bool same_text(const char *a, const char *b)
{
    const size_t n = strlen(a);
    return n == strlen(b) && mbedtls_ct_memcmp(a, b, n) == 0;
}

bool api_token_ok(const char *token)
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (d == NULL) {
        return false;
    }
    dev_cfg_get(d);
    char want[33];
    token_make(d, want);
    const bool ok = d->pin[0] == '\0' || same_text(token, want);
    free(d);
    return ok;
}

static int post_login(const cJSON *j, sbuf_t *b)
{
    // After five wrong ones everybody waits half a minute, after the next five twice as long, up to eight
    // minutes: four digits would be found in hours otherwise. The servers of the page and of Bluetooth come
    // here from tasks of their own.
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    static int wrong, rounds;
    static int64_t blocked_until, wrong_at;
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    const bool blocked = now < blocked_until;
    const bool briefly = rounds <= 1;
    portEXIT_CRITICAL(&mux);
    if (blocked) {
        return fail(b, 429, briefly ? "Za dużo prób. Odczekaj pół minuty." : "Za dużo prób. Odczekaj kilka minut.");
    }
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (d == NULL) {
        return fail(b, 503, "Brak pamięci, spróbuj za chwilę");
    }
    dev_cfg_get(d);
    if (!same_text(text_of(j, "pin"), d->pin)) {
        free(d);
        portENTER_CRITICAL(&mux);
        rounds = now - wrong_at > 3600 * 1000000LL ? 0 : rounds;
        wrong_at = now;
        if (++wrong >= 5) {
            wrong = 0;
            blocked_until = now + (30000000LL << (rounds < 4 ? rounds : 4));
            rounds++;
        }
        portEXIT_CRITICAL(&mux);
        return fail(b, 403, "Zły PIN");
    }
    portENTER_CRITICAL(&mux);
    wrong = rounds = 0;
    portEXIT_CRITICAL(&mux);
    char t[33];
    token_make(d, t);
    free(d);
    sb_addf(b, "{\"ok\":true,\"token\":\"%s\"}", t);
    return 200;
}

// --- Keys, restart, reset ---

bool api_pin_missing(void)
{
    dev_cfg_t *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM);
    if (!d) return true;
    dev_cfg_get(d);
    const bool missing = d->pin[0] == '\0';
    free(d);
    return missing;
}

static int get_identity(sbuf_t *b)
{
    if (api_pin_missing()) {
        return fail(b, 403, "Najpierw ustaw PIN panelu, aby wyeksportować klucze prywatne.");
    }
    mesh_identity_t id;
    mesh_svc_identity(&id);
    sb_addf(b, "{\"wayven_multi_mesh_identity\":1,\"mt_node\":\"%08x\",\"mt_secret\":", (unsigned)id.mt_node);
    sb_hex(b, id.mt_secret, 32);
    sb_add(b, ",\"mc_seed\":");
    sb_hex(b, id.mc_seed, 32);
    sb_add(b, "}");
    memset(&id, 0, sizeof(id));
    return 200;
}

static bool hex32(const char *s, uint8_t out[32])
{
    for (int i = 0; i < 32; i++) {
        unsigned v;
        if (strlen(s) != 64 || sscanf(s + 2 * i, "%2x", &v) != 1) {
            return false;
        }
        out[i] = (uint8_t)v;
    }
    return true;
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(900));
    if (arg != NULL) {
        ble_forget_now();
        mesh_svc_wipe();
    } else {
        mesh_svc_flush();
    }
    esp_restart();
}

static void restart(bool wipe)
{
    xTaskCreate(restart_task, "restart", 4096, wipe ? (void *)1 : NULL, 5, NULL);
}

static int post(const char *what, const cJSON *j, sbuf_t *b)
{
    if (strcmp(what, "time") == 0) {
        net_set_time((int64_t)num_of(j, "now", 0));
        return done(b);
    }
    if (strcmp(what, "gps") == 0) {
        const double lat = num_of(j, "lat", 999);
        const double lon = num_of(j, "lon", 999);
        if (!(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)) {
            return fail(b, 400, "Złe położenie");
        }
        dev_gps_put(lat, lon, (float)num_of(j, "acc", 0));
        return done(b);
    }
    if (strcmp(what, "login") == 0) {
        return post_login(j, b);
    }
    if (strcmp(what, "send") == 0) {
        return post_send(j, b);
    }
    if (strcmp(what, "read") == 0 || strcmp(what, "resend") == 0 || strcmp(what, "delmsg") == 0 || strcmp(what, "delconv") == 0) {
        return post_conv(what, j, b);
    }
    if (strcmp(what, "node") == 0) {
        return post_node(j, b);
    }
    if (strcmp(what, "cfg/net") == 0) {
        return post_net_cfg(j, b);
    }
    if (strcmp(what, "cfg/dev") == 0) {
        return post_dev_cfg(j, b);
    }
    if (strcmp(what, "chan") == 0) {
        return post_chan(j, b);
    }
    if (strcmp(what, "spam") == 0) {
        return post_spam(j, b);
    }
    if (strcmp(what, "radar") == 0) {
        return post_radar(j, b);
    }
    if (strcmp(what, "announce") == 0) {
        mesh_net_t net;
        if (!net_of(text_of(j, "net"), &net)) {
            return fail(b, 400, "Nie ma takiej sieci");
        }
        return sent(b, cJSON_IsTrue(cJSON_GetObjectItem(j, "near")) ? mesh_svc_announce_near(net) : mesh_svc_announce(net));
    }
    if (strcmp(what, "position") == 0) {
        return sent(b, mesh_svc_send_position());
    }
    if (strcmp(what, "wifi/wake") == 0) {
        net_wake();
        return done(b);
    }
    if (strcmp(what, "bt/pair") == 0) {
        ble_pair_open();
        return done(b);
    }
    if (strcmp(what, "bt/forget") == 0) {
        ble_forget();
        return done(b);
    }
    if (strcmp(what, "wifi/release") == 0) {
        net_ap_release();
        return done(b);
    }
    if (strcmp(what, "identity") == 0) {
        mesh_identity_t id = {.mt_node = (uint32_t)strtoul(text_of(j, "mt_node"), NULL, 16)};
        if (!hex32(text_of(j, "mt_secret"), id.mt_secret) || !hex32(text_of(j, "mc_seed"), id.mc_seed) || !mesh_svc_set_identity(&id)) {
            return fail(b, 400, "To nie jest kopia kluczy z tego programu");
        }
        restart(false);
        return done(b);
    }
    if (strcmp(what, "restart") == 0) {
        restart(false);
        return done(b);
    }
    if (strcmp(what, "factory") == 0 && strcmp(text_of(j, "sure"), "tak") == 0) {
        restart(true);
        return done(b);
    }
    return fail(b, 404, "Nie ma takiej funkcji");
}

static int get_scan(sbuf_t *b)
{
    net_ap_t *a = heap_caps_malloc(24 * sizeof(*a), MALLOC_CAP_SPIRAM);
    const int n = a != NULL ? net_scan(a, 24) : -1;
    if (n < 0) {
        free(a);
        return fail(b, 503, "Nie udało się sprawdzić sieci. Spróbuj ponownie.");
    }
    sb_add(b, "{\"nets\":[");
    for (int i = 0; i < n; i++) {
        sb_addf(b, "%s{\"rssi\":%d,\"open\":%s,\"ssid\":", i ? "," : "", a[i].rssi, B(a[i].open));
        sb_str(b, a[i].ssid);
        sb_add(b, "}");
    }
    free(a);
    sb_add(b, "]}");
    return 200;
}

int api_handle(const api_req_t *r, sbuf_t *out)
{
    static const struct { const char *path; int (*plain)(sbuf_t *); int (*query)(const char *, sbuf_t *); } gets[] = {
        {"state", get_state, NULL}, {"msgs", NULL, get_msgs}, {"search", NULL, get_search}, {"nodes", NULL, get_nodes},
        {"packets", NULL, get_packets}, {"stats", get_stats, NULL}, {"spectrum", get_spectrum, NULL}, {"trace", get_trace, NULL},
        {"cfg", get_cfg, NULL}, {"scan", get_scan, NULL}, {"radar", get_radar, NULL}, {"identity", get_identity, NULL}, {"sync", NULL, get_sync},
        {"log", NULL, get_log}, {"spam", NULL, get_spam},
    };
    int status = 404;
    if (!mesh_svc_ready()) {
        return fail(out, 503, "Urządzenie jeszcze się uruchamia albo moduł radiowy nie odpowiada");
    }
    if (r->body != NULL) {
        cJSON *j = cJSON_Parse(r->body);
        status = j != NULL ? post(r->path, j, out) : fail(out, 400, "Złe zapytanie");
        cJSON_Delete(j);
    } else {
        fail(out, 404, "Nie ma takiej funkcji");
        for (size_t i = 0; i < sizeof(gets) / sizeof(gets[0]); i++) {
            if (strcmp(r->path, gets[i].path) == 0) {
                out->len = 0;
                status = gets[i].plain != NULL ? gets[i].plain(out) : gets[i].query(r->query, out);
                break;
            }
        }
    }
    if (out->bad) {
        sb_free(out);
        status = fail(out, 503, "Brak pamięci, spróbuj za chwilę");
    }
    return status;
}

void api_start(void)
{
    s_boot_id = esp_random() >> 1;
    const temperature_sensor_config_t t = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 100);
    if (temperature_sensor_install(&t, &s_temp) != ESP_OK || temperature_sensor_enable(s_temp) != ESP_OK) {
        s_temp = NULL;
    }
}
