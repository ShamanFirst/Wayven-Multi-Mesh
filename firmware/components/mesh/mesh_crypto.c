#include "mesh_crypto.h"

#include <string.h>

#include "monocypher/monocypher-ed25519.h"
#include "monocypher/monocypher.h"

#if defined(__APPLE__)

#include <CommonCrypto/CommonCryptor.h>
#include <CommonCrypto/CommonDigest.h>

typedef CC_SHA256_CTX sha_t;
#define sha_start(s) CC_SHA256_Init(s)
#define sha_add(s, p, n) CC_SHA256_Update(s, p, (CC_LONG)(n))
#define sha_end(s, out) CC_SHA256_Final(out, s)

bool mc_aes_blocks(const uint8_t *key, size_t key_len, bool encrypt, const uint8_t *in, uint8_t *out, size_t len)
{
    size_t done = 0;
    return CCCrypt(encrypt ? kCCEncrypt : kCCDecrypt, kCCAlgorithmAES, kCCOptionECBMode, key, key_len, NULL, in, len,
                   out, len, &done) == kCCSuccess && done == len;
}

#else

#include "mbedtls/aes.h"
#include "mbedtls/sha256.h"

typedef mbedtls_sha256_context sha_t;

static void sha_start(sha_t *s)
{
    mbedtls_sha256_init(s);
    mbedtls_sha256_starts(s, 0);
}

static void sha_add(sha_t *s, const void *p, size_t n)
{
    mbedtls_sha256_update(s, p, n);
}

static void sha_end(sha_t *s, uint8_t *out)
{
    mbedtls_sha256_finish(s, out);
    mbedtls_sha256_free(s);
}

bool mc_aes_blocks(const uint8_t *key, size_t key_len, bool encrypt, const uint8_t *in, uint8_t *out, size_t len)
{
    mbedtls_aes_context c;
    mbedtls_aes_init(&c);
    const unsigned bits = (unsigned)key_len * 8;
    int err = encrypt ? mbedtls_aes_setkey_enc(&c, key, bits) : mbedtls_aes_setkey_dec(&c, key, bits);
    for (size_t i = 0; i + 16 <= len && err == 0; i += 16) {
        err = mbedtls_aes_crypt_ecb(&c, encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT, in + i, out + i);
    }
    mbedtls_aes_free(&c);
    return err == 0;
}

#endif

void mc_sha256(const void *a, size_t a_len, const void *b, size_t b_len, uint8_t *out, size_t out_len)
{
    uint8_t h[32];
    sha_t s;
    sha_start(&s);
    sha_add(&s, a, a_len);
    if (b != NULL) {
        sha_add(&s, b, b_len);
    }
    sha_end(&s, h);
    memcpy(out, h, out_len < 32 ? out_len : 32);
}

void mc_hmac_sha256(const uint8_t *key, size_t key_len, const void *a, size_t a_len, const void *b, size_t b_len,
                    uint8_t *out, size_t out_len)
{
    uint8_t pad[64];
    uint8_t h[32];
    sha_t s;
    for (int i = 0; i < 64; i++) {
        pad[i] = (uint8_t)(((size_t)i < key_len ? key[i] : 0) ^ 0x36);      // keys here are at most 32 bytes
    }
    sha_start(&s);
    sha_add(&s, pad, 64);
    sha_add(&s, a, a_len);
    if (b != NULL) {
        sha_add(&s, b, b_len);
    }
    sha_end(&s, h);
    for (int i = 0; i < 64; i++) {
        pad[i] ^= 0x36 ^ 0x5C;
    }
    mc_sha256(pad, 64, h, 32, out, out_len);
}

bool mc_aes_ctr(const uint8_t *key, size_t key_len, const uint8_t nonce[16], uint8_t *data, size_t len)
{
    uint8_t block[16];
    uint8_t stream[16];
    memcpy(block, nonce, 16);
    for (size_t i = 0; i < len; i += 16) {
        if (!mc_aes_blocks(key, key_len, true, block, stream, 16)) {
            return false;
        }
        for (size_t k = 0; k < 16 && i + k < len; k++) {
            data[i + k] ^= stream[k];
        }
        for (int k = 15; k >= 12 && ++block[k] == 0; k--) {
        }
    }
    return true;
}

// CCM (RFC 3610) with 13 bytes of nonce, so the length and counter fields have two bytes.
static bool ccm(const uint8_t *key, size_t key_len, const uint8_t nonce[13], const uint8_t *in, size_t len, uint8_t *out,
                uint8_t *tag, size_t tag_len, bool open)
{
    uint8_t mac[16];
    uint8_t ctr[16];
    uint8_t s[16];
    uint8_t s0[16];
    mac[0] = (uint8_t)((((tag_len - 2) / 2) << 3) | 1);
    memcpy(mac + 1, nonce, 13);
    mac[14] = (uint8_t)(len >> 8);
    mac[15] = (uint8_t)len;
    ctr[0] = 1;
    memcpy(ctr + 1, nonce, 13);
    ctr[14] = 0;
    ctr[15] = 0;
    if (!mc_aes_blocks(key, key_len, true, mac, mac, 16) || !mc_aes_blocks(key, key_len, true, ctr, s0, 16)) {
        return false;
    }
    for (size_t i = 0; i < len; i += 16) {
        const size_t n = len - i < 16 ? len - i : 16;
        const unsigned block = (unsigned)(i / 16) + 1;
        ctr[14] = (uint8_t)(block >> 8);
        ctr[15] = (uint8_t)block;
        mc_aes_blocks(key, key_len, true, ctr, s, 16);
        for (size_t k = 0; k < n; k++) {
            const uint8_t c = in[i + k];
            const uint8_t x = (uint8_t)(c ^ s[k]);
            mac[k] ^= open ? x : c;             // the plain text goes into the tag
            out[i + k] = x;
        }
        mc_aes_blocks(key, key_len, true, mac, mac, 16);
    }
    uint8_t diff = 0;
    for (size_t k = 0; k < tag_len; k++) {
        const uint8_t t = (uint8_t)(mac[k] ^ s0[k]);
        if (open) {
            diff |= (uint8_t)(t ^ tag[k]);
        } else {
            tag[k] = t;
        }
    }
    return diff == 0;
}

bool mc_aes_ccm_seal(const uint8_t *key, size_t key_len, const uint8_t nonce[13], const uint8_t *in, size_t len,
                     uint8_t *out, uint8_t *tag, size_t tag_len)
{
    return ccm(key, key_len, nonce, in, len, out, tag, tag_len, false);
}

bool mc_aes_ccm_open(const uint8_t *key, size_t key_len, const uint8_t nonce[13], const uint8_t *in, size_t len,
                     const uint8_t *tag, size_t tag_len, uint8_t *out)
{
    uint8_t t[16];
    memcpy(t, tag, tag_len);
    return ccm(key, key_len, nonce, in, len, out, t, tag_len, true);
}

static bool all_zero(const uint8_t *p, size_t n)
{
    uint8_t v = 0;
    for (size_t i = 0; i < n; i++) {
        v |= p[i];
    }
    return v == 0;
}

void mc_x25519_public(uint8_t pub[32], const uint8_t secret[32])
{
    crypto_x25519_public_key(pub, secret);
}

bool mc_x25519(uint8_t shared[32], const uint8_t secret[32], const uint8_t pub[32])
{
    crypto_x25519(shared, secret, pub);
    return !all_zero(shared, 32);               // zero: a worthless public key
}

void mc_ed25519_public(uint8_t pub[32], const uint8_t seed[32])
{
    uint8_t s[32];
    uint8_t secret[64];
    memcpy(s, seed, 32);                        // the library wipes the seed it is given
    crypto_ed25519_key_pair(secret, pub, s);
    crypto_wipe(secret, sizeof(secret));
}

void mc_ed25519_sign(uint8_t sig[64], const uint8_t seed[32], const uint8_t pub[32], const uint8_t *msg, size_t len)
{
    uint8_t secret[64];                         // this library's form: the seed, then the public key
    memcpy(secret, seed, 32);
    memcpy(secret + 32, pub, 32);
    crypto_ed25519_sign(sig, secret, msg, len);
    crypto_wipe(secret, sizeof(secret));
}

bool mc_ed25519_check(const uint8_t sig[64], const uint8_t pub[32], const uint8_t *msg, size_t len)
{
    return crypto_ed25519_check(sig, pub, msg, len) == 0;
}

bool mc_ed25519_shared(uint8_t shared[32], const uint8_t seed[32], const uint8_t their_pub[32])
{
    uint8_t h[64];
    uint8_t u[32];
    crypto_sha512(h, seed, 32);                 // the first half is the scalar of the identity
    crypto_eddsa_to_x25519(u, their_pub);
    crypto_x25519(shared, h, u);
    crypto_wipe(h, sizeof(h));
    return !all_zero(shared, 32);
}
