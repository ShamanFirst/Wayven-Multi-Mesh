#include "mc_proto.h"

#include <stdio.h>
#include <string.h>

#include "mesh_crypto.h"
#include "mt_proto.h"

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

static bool path_ok(uint8_t path_len)
{
    return (path_len >> 6) != 3 && mc_path_bytes(path_len) <= MC_MAX_PATH;
}

bool mc_parse(const uint8_t *d, size_t len, mc_packet_t *out)
{
    memset(out, 0, sizeof(*out));
    if (len < 3) {
        return false;
    }
    size_t i = 0;
    out->route = d[0] & 3;
    out->type = (d[0] >> 2) & 15;
    out->version = d[0] >> 6;
    i++;
    if (out->route == MC_ROUTE_SCOPED_FLOOD || out->route == MC_ROUTE_SCOPED_DIRECT) {
        if (len < 7) {
            return false;
        }
        out->scope = (uint16_t)(d[1] | (d[2] << 8));
        i += 4;
    }
    out->path_len = d[i++];
    const size_t path = mc_path_bytes(out->path_len);
    if (out->version != 0 || !path_ok(out->path_len) || i + path >= len || len - i - path > MC_MAX_PAYLOAD) {
        return false;
    }
    out->path = d + i;
    out->payload = d + i + path;
    out->len = len - i - path;
    return true;
}

size_t mc_build(uint8_t route, uint8_t type, uint16_t scope, uint8_t path_len, const uint8_t *path,
                const uint8_t *payload, size_t len, uint8_t *out)
{
    const size_t n = mc_path_bytes(path_len);
    const bool scoped = route == MC_ROUTE_SCOPED_FLOOD || route == MC_ROUTE_SCOPED_DIRECT;
    if (!path_ok(path_len) || len > MC_MAX_PAYLOAD || 2 + (scoped ? 4 : 0) + n + len > MC_MAX_PACKET) {
        return 0;
    }
    size_t i = 0;
    out[i++] = (uint8_t)(route | (type << 2));
    if (scoped) {
        out[i++] = (uint8_t)scope;
        out[i++] = (uint8_t)(scope >> 8);
        out[i++] = 0;
        out[i++] = 0;
    }
    out[i++] = path_len;
    if (n > 0) {
        memcpy(out + i, path, n);
        i += n;
    }
    memcpy(out + i, payload, len);
    return i + len;
}

void mc_packet_hash(const mc_packet_t *p, uint8_t out[8])
{
    const uint8_t head[2] = {p->type, p->path_len};
    mc_sha256(head, p->type == MC_TYPE_TRACE ? 2 : 1, p->payload, p->len, out, 8);
}

bool mc_parse_advert(const mc_packet_t *p, mc_advert_t *out)
{
    memset(out, 0, sizeof(*out));
    if (p->type != MC_TYPE_ADVERT || p->len < 32 + 4 + 64 + 1) {
        return false;
    }
    const uint8_t *app = p->payload + 100;
    const size_t app_len = p->len - 100;
    uint8_t msg[36 + MC_MAX_PAYLOAD];
    memcpy(msg, p->payload, 36);
    memcpy(msg + 36, app, app_len);
    if (!mc_ed25519_check(p->payload + 36, p->payload, msg, 36 + app_len)) {
        return false;
    }
    memcpy(out->pub, p->payload, 32);
    out->time = get32(p->payload + 32);
    const uint8_t flags = app[0];
    out->type = flags & 15;
    size_t i = 1;
    if (flags & 0x10) {
        if (app_len < i + 8) {
            return false;
        }
        out->lat_e6 = (int32_t)get32(app + i);
        out->lon_e6 = (int32_t)get32(app + i + 4);
        out->has_position = (out->lat_e6 != 0 || out->lon_e6 != 0) && out->lat_e6 >= -90000000 &&
                            out->lat_e6 <= 90000000 && out->lon_e6 >= -180000000 && out->lon_e6 <= 180000000;
        i += 8;
    }
    i += (flags & 0x20) ? 2 : 0;
    i += (flags & 0x40) ? 2 : 0;
    if ((flags & 0x80) && i < app_len) {
        size_t n = app_len - i < 32 ? app_len - i : 32;
        while (n > 0 && app[i + n - 1] == 0) {
            n--;
        }
        if (mesh_text_ok(app + i, n)) {
            memcpy(out->name, app + i, n);
        }
    }
    return true;
}

size_t mc_build_advert(const uint8_t seed[32], const mc_advert_t *a, uint8_t *out)
{
    uint8_t app[32];
    size_t n = 0;
    app[n++] = a->type;
    if (a->has_position) {
        app[0] |= 0x10;
        put32(app + n, (uint32_t)a->lat_e6);
        put32(app + n + 4, (uint32_t)a->lon_e6);
        n += 8;
    }
    const size_t name = mesh_text_cut(a->name, sizeof(app) - n);
    if (name > 0) {
        app[0] |= 0x80;
        memcpy(app + n, a->name, name);
        n += name;
    }
    uint8_t msg[36 + sizeof(app)];
    memcpy(msg, a->pub, 32);
    put32(msg + 32, a->time);
    memcpy(msg + 36, app, n);
    memcpy(out, msg, 36);
    mc_ed25519_sign(out + 36, seed, a->pub, msg, 36 + n);
    memcpy(out + 100, app, n);
    return 100 + n;
}

size_t mc_open(const uint8_t secret[32], const uint8_t *in, size_t len, uint8_t *out)
{
    if (len < 18 || (len - 2) % 16 != 0) {
        return 0;
    }
    uint8_t mac[2];
    mc_hmac_sha256(secret, 32, in + 2, len - 2, NULL, 0, mac, 2);
    if (memcmp(mac, in, 2) != 0 || !mc_aes_blocks(secret, 16, false, in + 2, out, len - 2)) {
        return 0;
    }
    return len - 2;
}

size_t mc_seal(const uint8_t secret[32], const uint8_t *in, size_t len, uint8_t *out)
{
    const size_t n = (len + 15) & ~(size_t)15;
    if (n == 0 || n + 2 > MC_MAX_PAYLOAD) {
        return 0;
    }
    uint8_t plain[MC_MAX_PAYLOAD] = {0};
    memcpy(plain, in, len);
    if (!mc_aes_blocks(secret, 16, true, plain, out + 2, n)) {
        return 0;
    }
    mc_hmac_sha256(secret, 32, out + 2, n, NULL, 0, out, 2);
    return n + 2;
}

void mc_hashtag_key(const char *name, uint8_t key[16])
{
    mc_sha256(name, strlen(name), NULL, 0, key, 16);
}

uint8_t mc_group_hash(const uint8_t *key, size_t key_len)
{
    uint8_t h;
    mc_sha256(key, key_len, NULL, 0, &h, 1);
    return h;
}

uint16_t mc_scope_code(const char *region, uint8_t type, const uint8_t *payload, size_t len)
{
    char name[34];
    snprintf(name, sizeof(name), "%s%s", region[0] == '#' ? "" : "#", region);
    uint8_t key[16];
    uint8_t code[2];
    mc_hashtag_key(name, key);
    mc_hmac_sha256(key, 16, &type, 1, payload, len, code, 2);
    const uint16_t c = (uint16_t)(code[0] | (code[1] << 8));
    return c == 0 ? 1 : c == 0xFFFF ? 0xFFFE : c;       // both ends of the range are reserved
}

uint32_t mc_ack_code(const uint8_t *plain, size_t len, const uint8_t sender_pub[32])
{
    uint8_t h[4];
    mc_sha256(plain, len, sender_pub, 32, h, 4);
    return get32(h);
}
