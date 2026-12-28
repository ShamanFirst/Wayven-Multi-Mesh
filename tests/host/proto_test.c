// Host test of what reads the packets of strangers: random, cut and damaged ones, each in a buffer of exactly
// its size, so that the sanitizers see a single byte read or written too far. The ciphers are not what is
// tested: here they copy.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mc_proto.h"
#include "mesh_crypto.h"
#include "mt_proto.h"

bool mc_aes_blocks(const uint8_t *k, size_t kn, bool e, const uint8_t *in, uint8_t *out, size_t n) { memmove(out, in, n); return n % 16 == 0; }
bool mc_aes_ctr(const uint8_t *k, size_t kn, const uint8_t nonce[16], uint8_t *d, size_t n) { for (size_t i = 0; i < n; i++) d[i] ^= 0; return true; }
bool mc_aes_ccm_open(const uint8_t *k, size_t kn, const uint8_t nonce[13], const uint8_t *in, size_t n, const uint8_t *tag, size_t tn, uint8_t *out) { memmove(out, in, n); return tag[tn - 1] & 1; }
bool mc_aes_ccm_seal(const uint8_t *k, size_t kn, const uint8_t nonce[13], const uint8_t *in, size_t n, uint8_t *out, uint8_t *tag, size_t tn) { memmove(out, in, n); memset(tag, 1, tn); return true; }
void mc_sha256(const void *a, size_t an, const void *b, size_t bn, uint8_t *out, size_t n) { uint8_t x = 0; for (size_t i = 0; i < an; i++) x ^= ((const uint8_t *)a)[i]; for (size_t i = 0; i < bn; i++) x ^= ((const uint8_t *)b)[i]; memset(out, x, n); }
void mc_hmac_sha256(const uint8_t *k, size_t kn, const void *a, size_t an, const void *b, size_t bn, uint8_t *out, size_t n) { mc_sha256(a, an, b, bn, out, n); }
bool mc_x25519(uint8_t s[32], const uint8_t a[32], const uint8_t b[32]) { memcpy(s, b, 32); return true; }
void mc_ed25519_public(uint8_t p[32], const uint8_t s[32]) { memcpy(p, s, 32); }
void mc_ed25519_sign(uint8_t sig[64], const uint8_t s[32], const uint8_t p[32], const uint8_t *m, size_t n) { memset(sig, 7, 64); }
bool mc_ed25519_check(const uint8_t sig[64], const uint8_t p[32], const uint8_t *m, size_t n) { uint8_t x = 0; for (size_t i = 0; i < n; i++) x ^= m[i]; return sig[0] != x; }

static uint32_t rnd(void) { static uint64_t x = 88172645463325252ull; x ^= x << 13; x ^= x >> 7; x ^= x << 17; return (uint32_t)(x >> 16); }
static int s_read[8];

static void text(const char *s, size_t cap) { assert(memchr(s, 0, cap) != NULL); }
static void read_all(const uint8_t *d, size_t n)
{
    uint8_t *p = malloc(n ? n : 1), out[256]; memcpy(p, d, n);
    mt_header_t h; mt_data_t a; mt_user_t u; mt_telemetry_t t; mt_position_t o; mt_route_t r; mc_packet_t m; mc_advert_t v;
    if (mt_parse_header(p, n, &h)) { assert(h.body >= p && h.body + h.body_len <= p + n); s_read[0]++; }
    if (mt_parse_data(p, n, &a)) { assert(a.len == 0 || (a.payload >= p && a.payload + a.len <= p + n)); assert(mt_build_data(&a, out, sizeof(out)) <= sizeof(out)); s_read[1]++; }
    if (mt_parse_user(p, n, &u)) { text(u.long_name, sizeof(u.long_name)); text(u.short_name, sizeof(u.short_name)); mt_build_user(1, &u, out, sizeof(out)); s_read[2]++; }
    s_read[3] += mt_parse_telemetry(p, n, &t); s_read[4] += mt_parse_position(p, n, &o); mt_parse_routing(p, n);
    if (mt_parse_route(p, n, &r)) { assert(mt_build_route(&r, out, sizeof(out)) <= sizeof(out)); s_read[5]++; }
    mesh_text_ok(p, n);
    if (mc_parse(p, n, &m)) { mc_packet_hash(&m, out); s_read[6]++; if (mc_parse_advert(&m, &v)) { text(v.name, sizeof(v.name)); s_read[7]++; } }
    uint8_t key[32] = {1}, *plain = malloc(n + 1);
    mc_open(key, p, n, plain); mt_pki_open(key, 1, 2, p, n, plain);
    free(plain); free(p);
}
int main(void)
{
    uint8_t b[256];
    for (int i = 0; i < 200000; i++) {
        size_t n = rnd() % 256;
        for (size_t k = 0; k < n; k++) b[k] = (uint8_t)rnd();
        if (i % 4 == 1) {                                   // a good one with a few bytes changed, then cut
            uint8_t body[60]; for (int k = 0; k < 60; k++) body[k] = (uint8_t)rnd();
            const mt_data_t a = {.port = rnd() % 80, .payload = body, .len = rnd() % 60, .reply_id = rnd()};
            n = mt_build_data(&a, b, sizeof(b)); for (uint32_t k = rnd() % 4; k > 0; k--) b[rnd() % n] = (uint8_t)rnd(); n -= rnd() % n;
        } else if (i % 8 == 2) {                            // who somebody is, and measurements, one message in another
            if (i % 16 == 2) {
                mt_user_t u = {.long_name = "Ania z Poznania", .short_name = "ANIA", .role = rnd() % 13, .has_key = rnd() & 1};
                n = mt_build_user(rnd(), &u, b, sizeof(b));
            } else {
                n = 2; b[0] = (uint8_t)((2 + rnd() % 2) << 3 | 2);
                for (int k = 1; k < 6; k++) { const bool whole = rnd() & 1; b[n++] = (uint8_t)(k << 3 | (whole ? 0 : 5)); for (int j = whole ? 1 : 4; j > 0; j--) b[n++] = (uint8_t)(rnd() % 100); }
                b[1] = (uint8_t)(n - 2);
            }
            for (uint32_t k = rnd() % 3; k > 0; k--) b[rnd() % n] = (uint8_t)rnd();
        } else if (i % 8 == 6) {                            // fields with lengths that lie
            for (size_t k = 0; k + 1 < n; k += 2) { b[k] = (uint8_t)((1 + rnd() % 12) << 3 | (rnd() % 3 == 0 ? 0 : rnd() % 2 ? 2 : 5)); b[k + 1] = (uint8_t)(rnd() % 40); }
        } else if (i % 4 == 3) {                            // MeshCore's adverts
            mc_advert_t a; memset(&a, 0, sizeof(a)); for (size_t k = 0; k + 1 < sizeof(a.name) && k < 20; k++) a.name[k] = 'a';
            uint8_t seed[32], pay[256]; for (int k = 0; k < 32; k++) seed[k] = (uint8_t)rnd();
            const size_t len = mc_build_advert(seed, &a, pay); n = mc_build(MC_ROUTE_FLOOD, MC_TYPE_ADVERT, 0, 0, NULL, pay, len, b);
            for (uint32_t k = rnd() % 3; k > 0 && n; k--) b[rnd() % n] = (uint8_t)rnd(); n -= n ? rnd() % n / 4 : 0;
        }
        read_all(b, n);
    }
    printf("proto: 200000 packets, read %d %d %d %d %d %d %d %d\n", s_read[0], s_read[1], s_read[2], s_read[3], s_read[4], s_read[5], s_read[6], s_read[7]);
    for (int k = 0; k < 8; k++) assert(s_read[k] > 100);    // the test reaches every reader
}
