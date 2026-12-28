#include "mt_proto.h"

#include <string.h>

#include "mesh_crypto.h"

static uint32_t get32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

bool mt_parse_header(const uint8_t *d, size_t len, mt_header_t *out)
{
    if (len <= MT_HEADER) {
        return false;
    }
    out->to = get32(d);
    out->from = get32(d + 4);
    out->id = get32(d + 8);
    out->hop_limit = d[12] & 7;
    out->want_ack = d[12] & 8;
    out->via_mqtt = d[12] & 16;
    out->hop_start = d[12] >> 5;
    out->channel = d[13];
    out->next_hop = d[14];
    out->relay = d[15];
    out->body = d + MT_HEADER;
    out->body_len = len - MT_HEADER;
    return out->from != 0 && out->from != MT_BROADCAST;
}

size_t mt_build_header(const mt_header_t *h, uint8_t *out)
{
    put32(out, h->to);
    put32(out + 4, h->from);
    put32(out + 8, h->id);
    out[12] = (uint8_t)((h->hop_limit & 7) | (h->want_ack ? 8 : 0) | (h->via_mqtt ? 16 : 0) | (h->hop_start << 5));
    out[13] = h->channel;
    out[14] = h->next_hop;
    out[15] = h->relay;
    return MT_HEADER;
}

size_t mt_expand_key(const uint8_t *psk, size_t len, uint8_t out[32])
{
    // The network's public default key ("AQ==", number 1); higher numbers add to its last byte.
    static const uint8_t known[16] = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
                                      0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};
    memset(out, 0, 32);
    if (len == 0 || (len == 1 && psk[0] == 0)) {
        return 0;
    }
    if (len == 1) {
        memcpy(out, known, 16);
        out[15] = (uint8_t)(out[15] + psk[0] - 1);
        return 16;
    }
    const size_t n = len <= 16 ? 16 : 32;
    memcpy(out, psk, len < n ? len : n);
    return n;
}

uint8_t mt_channel_hash(const char *name, const uint8_t *key, size_t key_len)
{
    uint8_t h = 0;
    for (; *name != '\0'; name++) {
        h ^= (uint8_t)*name;
    }
    for (size_t i = 0; i < key_len; i++) {
        h ^= key[i];
    }
    return h;
}

bool mt_channel_crypt(const uint8_t *key, size_t key_len, uint32_t from, uint32_t id, uint8_t *data, size_t len)
{
    if (key_len == 0) {
        return true;
    }
    uint8_t nonce[16] = {0};
    put32(nonce, id);
    put32(nonce + 8, from);
    return mc_aes_ctr(key, key_len, nonce, data, len);
}

bool mt_shared_key(uint8_t shared[32], const uint8_t secret[32], const uint8_t their_pub[32])
{
    uint8_t s[32];
    if (!mc_x25519(s, secret, their_pub)) {
        return false;
    }
    mc_sha256(s, 32, NULL, 0, shared, 32);
    return true;
}

static void pki_nonce(uint8_t nonce[13], uint32_t from, uint32_t id, uint32_t extra)
{
    memset(nonce, 0, 13);
    put32(nonce, id);
    put32(nonce + 4, extra);
    put32(nonce + 8, from);
}

bool mt_pki_open(const uint8_t shared[32], uint32_t from, uint32_t id, const uint8_t *in, size_t len, uint8_t *out)
{
    if (len <= MT_PKI_OVERHEAD) {
        return false;
    }
    const size_t n = len - MT_PKI_OVERHEAD;
    uint8_t nonce[13];
    pki_nonce(nonce, from, id, get32(in + n + 8));
    return mc_aes_ccm_open(shared, 32, nonce, in, n, in + n, 8, out);
}

bool mt_pki_seal(const uint8_t shared[32], uint32_t from, uint32_t id, uint32_t extra, const uint8_t *in, size_t len,
                 uint8_t *out)
{
    uint8_t nonce[13];
    pki_nonce(nonce, from, id, extra);
    put32(out + len + 8, extra);
    return mc_aes_ccm_seal(shared, 32, nonce, in, len, out, out + len, 8);
}

// --- Protocol buffers: only what these few messages need ---

typedef struct {
    const uint8_t *p;
    const uint8_t *end;
    uint32_t field;
    int wire;
    uint64_t value;             // varint or fixed
    const uint8_t *bytes;       // length-delimited
    size_t len;
    bool bad;
} pb_t;

static bool varint(pb_t *b, uint64_t *v)
{
    *v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (b->p >= b->end) {
            return false;
        }
        const uint8_t c = *b->p++;
        *v |= (uint64_t)(c & 0x7F) << shift;
        if ((c & 0x80) == 0) {
            return true;
        }
    }
    return false;
}

// Next field; false at the end or when the bytes make no sense (then bad is set).
static bool pb_next(pb_t *b)
{
    if (b->p >= b->end) {
        return false;
    }
    uint64_t key;
    b->bad = true;
    if (!varint(b, &key) || (key >> 3) == 0 || (key >> 3) > 0x1FFFFFFF) {
        return false;
    }
    b->field = (uint32_t)(key >> 3);
    b->wire = (int)(key & 7);
    b->bytes = NULL;
    b->len = 0;
    if (b->wire == 0) {
        if (!varint(b, &b->value)) {
            return false;
        }
    } else if (b->wire == 5 || b->wire == 1) {
        const size_t n = b->wire == 5 ? 4 : 8;
        if ((size_t)(b->end - b->p) < n) {
            return false;
        }
        b->value = get32(b->p);
        b->p += n;
    } else if (b->wire == 2) {
        uint64_t n;
        if (!varint(b, &n) || n > (uint64_t)(b->end - b->p)) {
            return false;
        }
        b->bytes = b->p;
        b->len = (size_t)n;
        b->p += n;
    } else {
        return false;
    }
    b->bad = false;
    return true;
}

static void copy_text(char *dst, size_t cap, const uint8_t *src, size_t len)
{
    if (!mesh_text_ok(src, len)) {
        dst[0] = '\0';
        return;
    }
    char tmp[64];
    len = len < sizeof(tmp) - 1 ? len : sizeof(tmp) - 1;
    memcpy(tmp, src, len);
    tmp[len] = '\0';
    len = mesh_text_cut(tmp, cap - 1);
    memcpy(dst, tmp, len);
    dst[len] = '\0';
}

bool mt_parse_data(const uint8_t *d, size_t len, mt_data_t *out)
{
    memset(out, 0, sizeof(*out));
    pb_t b = {.p = d, .end = d + len};
    bool port = false;
    while (pb_next(&b)) {
        switch (b.field) {
        case 1:
            if (b.wire != 0 || b.value > 511) {
                return false;
            }
            out->port = (uint32_t)b.value;
            port = out->port != 0;
            break;
        case 2:
            if (b.wire != 2) {
                return false;
            }
            out->payload = b.bytes;
            out->len = b.len;
            break;
        case 3:
            out->want_response = b.value != 0;
            break;
        case 6:
            out->request_id = (uint32_t)b.value;
            break;
        case 7:
            out->reply_id = (uint32_t)b.value;
            break;
        case 8:
            out->emoji = (uint32_t)b.value;
            break;
        default:
            break;
        }
    }
    return port && !b.bad;
}

bool mt_parse_user(const uint8_t *d, size_t len, mt_user_t *out)
{
    memset(out, 0, sizeof(*out));
    pb_t b = {.p = d, .end = d + len};
    while (pb_next(&b)) {
        if (b.field == 2 && b.wire == 2) {
            copy_text(out->long_name, sizeof(out->long_name), b.bytes, b.len);
        } else if (b.field == 3 && b.wire == 2) {
            copy_text(out->short_name, sizeof(out->short_name), b.bytes, b.len);
        } else if (b.field == 4 && b.wire == 2 && b.len == 6) {
            memcpy(out->mac, b.bytes, 6);
        } else if (b.field == 5 && b.wire == 0) {
            out->hw_model = (uint32_t)b.value;
        } else if (b.field == 6 && b.wire == 0) {
            out->licensed = b.value != 0;
        } else if (b.field == 7 && b.wire == 0) {
            out->role = (uint32_t)b.value;
        } else if (b.field == 8 && b.wire == 2 && b.len == 32) {
            memcpy(out->key, b.bytes, 32);
            out->has_key = true;
        }
    }
    return !b.bad && out->long_name[0] != '\0';
}

static float pb_float(const pb_t *b)
{
    const uint32_t bits = (uint32_t)b->value;
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

static bool sane(float f, float lo, float hi)
{
    return f == f && f >= lo && f <= hi;
}

// Telemetry { fixed32 time = 1; oneof { DeviceMetrics = 2; EnvironmentMetrics = 3; ... } }
bool mt_parse_telemetry(const uint8_t *d, size_t len, mt_telemetry_t *out)
{
    memset(out, 0, sizeof(*out));
    pb_t b = {.p = d, .end = d + len};
    while (pb_next(&b)) {
        if (b.field == 1 && b.wire == 5) {
            out->time = (uint32_t)b.value;
        } else if (b.field == 2 && b.wire == 2) {
            // DeviceMetrics { battery_level = 1; float voltage = 2; float channel_utilization = 3;
            // float air_util_tx = 4; uptime_seconds = 5 }
            pb_t m = {.p = b.bytes, .end = b.bytes + b.len};
            while (pb_next(&m)) {
                if (m.field == 1 && m.wire == 0) {
                    out->battery_level = m.value > 255 ? 255 : (uint32_t)m.value;
                } else if (m.field == 2 && m.wire == 5 && sane(pb_float(&m), 0, 60)) {
                    out->voltage = pb_float(&m);
                } else if (m.field == 3 && m.wire == 5 && sane(pb_float(&m), 0, 100)) {
                    out->channel_utilization = pb_float(&m);
                } else if (m.field == 4 && m.wire == 5 && sane(pb_float(&m), 0, 100)) {
                    out->air_util_tx = pb_float(&m);
                } else if (m.field == 5 && m.wire == 0) {
                    out->uptime_s = (uint32_t)m.value;
                }
            }
            out->device = !m.bad;
        } else if (b.field == 3 && b.wire == 2) {
            // EnvironmentMetrics { float temperature = 1; float relative_humidity = 2;
            // float barometric_pressure = 3; ... }
            pb_t m = {.p = b.bytes, .end = b.bytes + b.len};
            while (pb_next(&m)) {
                if (m.field == 1 && m.wire == 5 && sane(pb_float(&m), -80, 120)) {
                    out->temperature = pb_float(&m);
                    out->has_temp = true;
                } else if (m.field == 2 && m.wire == 5 && sane(pb_float(&m), 0, 100)) {
                    out->humidity = pb_float(&m);
                    out->has_humid = true;
                } else if (m.field == 3 && m.wire == 5 && sane(pb_float(&m), 300, 1200)) {
                    out->pressure = pb_float(&m);
                    out->has_press = true;
                }
            }
            if (m.bad) {
                out->has_temp = out->has_humid = out->has_press = false;
            }
        }
    }
    return !b.bad && (out->device || out->has_temp || out->has_humid || out->has_press);
}

bool mt_parse_position(const uint8_t *d, size_t len, mt_position_t *out)
{
    memset(out, 0, sizeof(*out));
    pb_t b = {.p = d, .end = d + len};
    bool lat = false;
    bool lon = false;
    while (pb_next(&b)) {
        if (b.field == 1 && b.wire == 5) {
            out->lat_e7 = (int32_t)(uint32_t)b.value;
            lat = true;
        } else if (b.field == 2 && b.wire == 5) {
            out->lon_e7 = (int32_t)(uint32_t)b.value;
            lon = true;
        } else if (b.field == 3 && b.wire == 0) {
            out->altitude = (int32_t)b.value;
            out->has_altitude = true;
        } else if (b.field == 4 && b.wire == 5) {
            out->time = (uint32_t)b.value;
        } else if (b.field == 23 && b.wire == 0 && b.value <= 32) {
            out->precision_bits = (uint32_t)b.value;
        }
    }
    out->has_position = lat && lon && (out->lat_e7 != 0 || out->lon_e7 != 0) && out->lat_e7 >= -900000000 &&
                        out->lat_e7 <= 900000000 && out->lon_e7 >= -1800000000 && out->lon_e7 <= 1800000000;
    return !b.bad;
}

int mt_parse_routing(const uint8_t *d, size_t len)
{
    pb_t b = {.p = d, .end = d + len};
    while (pb_next(&b)) {
        if (b.field == 3 && b.wire == 0) {
            return (int)b.value;
        }
        if (b.field == 1 || b.field == 2) {
            return -1;
        }
    }
    return b.bad ? -1 : 0;                      // an empty message is error 0: delivered
}

typedef struct {
    uint8_t *out;
    size_t cap;
    size_t len;
} pbw_t;

static void w_byte(pbw_t *w, uint8_t v)
{
    if (w->len < w->cap) {
        w->out[w->len] = v;
    }
    w->len++;
}

static void w_varint(pbw_t *w, uint64_t v)
{
    while (v >= 0x80) {
        w_byte(w, (uint8_t)(v | 0x80));
        v >>= 7;
    }
    w_byte(w, (uint8_t)v);
}

static void w_uint(pbw_t *w, uint32_t field, uint64_t v)
{
    if (v != 0) {
        w_varint(w, (uint64_t)field << 3);
        w_varint(w, v);
    }
}

static void w_fixed(pbw_t *w, uint32_t field, uint32_t v)
{
    if (v != 0) {
        w_varint(w, ((uint64_t)field << 3) | 5);
        for (int i = 0; i < 4; i++) {
            w_byte(w, (uint8_t)(v >> (8 * i)));
        }
    }
}

static void w_bytes(pbw_t *w, uint32_t field, const void *p, size_t len)
{
    if (len > 0) {
        w_varint(w, ((uint64_t)field << 3) | 2);
        w_varint(w, len);
        for (size_t i = 0; i < len; i++) {
            w_byte(w, ((const uint8_t *)p)[i]);
        }
    }
}

size_t mt_build_data(const mt_data_t *d, uint8_t *out, size_t cap)
{
    pbw_t w = {out, cap, 0};
    w_uint(&w, 1, d->port);
    w_bytes(&w, 2, d->payload, d->len);
    w_uint(&w, 3, d->want_response);
    w_fixed(&w, 6, d->request_id);
    w_fixed(&w, 7, d->reply_id);
    w_fixed(&w, 8, d->emoji);
    return w.len <= cap ? w.len : 0;
}

size_t mt_build_user(uint32_t node, const mt_user_t *u, uint8_t *out, size_t cap)
{
    char id[10] = "!";
    for (int i = 0; i < 8; i++) {
        id[1 + i] = "0123456789abcdef"[(node >> (28 - 4 * i)) & 15];
    }
    pbw_t w = {out, cap, 0};
    w_bytes(&w, 1, id, 9);
    w_bytes(&w, 2, u->long_name, strlen(u->long_name));
    w_bytes(&w, 3, u->short_name, strlen(u->short_name));
    w_uint(&w, 5, u->hw_model);
    w_uint(&w, 7, u->role);
    if (u->has_key) {
        w_bytes(&w, 8, u->key, 32);
    }
    return w.len <= cap ? w.len : 0;
}

// --- Text ---

// Length of the UTF-8 character at s, 0 when it is not one.
bool mt_parse_route(const uint8_t *d, size_t len, mt_route_t *out)
{
    memset(out, 0, sizeof(*out));
    pb_t b = {.p = d, .end = d + len};
    while (pb_next(&b)) {
        if (b.field < 1 || b.field > 4) {
            continue;
        }
        const int way = b.field > 2;
        if (b.field == 1 || b.field == 3) {
            if (b.wire == 5 && out->count[way] < MT_ROUTE_MAX) {
                out->node[way][out->count[way]++] = (uint32_t)b.value;
            }
            for (size_t i = 0; b.wire == 2 && i + 4 <= b.len && out->count[way] < MT_ROUTE_MAX; i += 4) {
                out->node[way][out->count[way]++] = get32(b.bytes + i);
            }
        } else {
            if (b.wire == 0 && out->snr_count[way] <= MT_ROUTE_MAX) {
                out->snr_q[way][out->snr_count[way]++] = (int8_t)(int64_t)b.value;
            }
            pb_t in = {.p = b.bytes, .end = b.bytes + (b.wire == 2 ? b.len : 0)};
            uint64_t v;
            while (b.wire == 2 && in.p < in.end && out->snr_count[way] <= MT_ROUTE_MAX && varint(&in, &v)) {
                out->snr_q[way][out->snr_count[way]++] = (int8_t)(int64_t)v;
            }
        }
    }
    return !b.bad;
}

size_t mt_build_route(const mt_route_t *r, uint8_t *out, size_t cap)
{
    pbw_t w = {out, cap, 0};
    for (int way = 0; way < 2; way++) {
        uint8_t ids[4 * MT_ROUTE_MAX];
        for (int i = 0; i < r->count[way]; i++) {
            put32(ids + 4 * i, r->node[way][i]);
        }
        if (r->count[way] > 0) {
            w_bytes(&w, (uint32_t)(1 + 2 * way), ids, (size_t)r->count[way] * 4);
        }
        uint8_t snr[10 * (MT_ROUTE_MAX + 1)];
        pbw_t s = {snr, sizeof(snr), 0};
        for (int i = 0; i < r->snr_count[way]; i++) {
            w_varint(&s, (uint64_t)(int64_t)r->snr_q[way][i]);
        }
        if (r->snr_count[way] > 0) {
            w_bytes(&w, (uint32_t)(2 + 2 * way), snr, s.len);
        }
    }
    return w.len <= cap ? w.len : 0;
}

size_t mt_build_position(const mt_position_t *p, uint8_t *out, size_t cap)
{
    pbw_t w = {out, cap, 0};
    if (p->has_position) {
        w_fixed(&w, 1, (uint32_t)p->lat_e7);
        w_fixed(&w, 2, (uint32_t)p->lon_e7);
        w_fixed(&w, 4, p->time);
        w_uint(&w, 23, p->precision_bits);
    }
    return w.len <= cap ? w.len : 0;
}

static size_t utf8_char(const uint8_t *s, size_t len)
{
    const uint8_t c = s[0];
    const size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (n == 0 || n > len || c == 0xC0 || c == 0xC1 || c > 0xF4) {
        return 0;
    }
    for (size_t i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            return 0;
        }
    }
    if ((c == 0xE0 && s[1] < 0xA0) || (c == 0xED && s[1] >= 0xA0) || (c == 0xF0 && s[1] < 0x90) ||
        (c == 0xF4 && s[1] >= 0x90)) {
        return 0;
    }
    return n;
}

bool mesh_text_ok(const uint8_t *s, size_t len)
{
    for (size_t i = 0; i < len;) {
        const size_t n = utf8_char(s + i, len - i);
        if (n == 0 || (n == 1 && s[i] < 0x20 && s[i] != '\n' && s[i] != '\r' && s[i] != '\t') || s[i] == 0x7F) {
            return false;
        }
        i += n;
    }
    return true;
}

size_t mesh_text_cut(const char *s, size_t max)
{
    const size_t len = strlen(s);
    size_t at = 0;
    while (at < len) {
        const size_t n = utf8_char((const uint8_t *)s + at, len - at);
        if (n == 0 || at + n > max) {
            break;
        }
        at += n;
    }
    return at;
}
