// Ciphers and hashes of the two mesh networks. AES and SHA-256 come from mbedTLS on the device and
// from CommonCrypto in the host test on a Mac; the elliptic curves from Monocypher in both.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// SHA-256 over up to two pieces (b may be NULL); writes the first out_len bytes.
void mc_sha256(const void *a, size_t a_len, const void *b, size_t b_len, uint8_t *out, size_t out_len);
void mc_hmac_sha256(const uint8_t *key, size_t key_len, const void *a, size_t a_len, const void *b, size_t b_len,
                    uint8_t *out, size_t out_len);

// Whole blocks of 16 bytes, each on its own (ECB). key_len 16 or 32. In place is allowed.
bool mc_aes_blocks(const uint8_t *key, size_t key_len, bool encrypt, const uint8_t *in, uint8_t *out, size_t len);
// Counter mode, in place; the last four bytes of nonce are a big-endian block counter.
bool mc_aes_ctr(const uint8_t *key, size_t key_len, const uint8_t nonce[16], uint8_t *data, size_t len);
// CCM with a nonce of 13 bytes and no additional data; the tag (tag_len bytes) is kept apart.
bool mc_aes_ccm_seal(const uint8_t *key, size_t key_len, const uint8_t nonce[13], const uint8_t *in, size_t len,
                     uint8_t *out, uint8_t *tag, size_t tag_len);
bool mc_aes_ccm_open(const uint8_t *key, size_t key_len, const uint8_t nonce[13], const uint8_t *in, size_t len,
                     const uint8_t *tag, size_t tag_len, uint8_t *out);

void mc_x25519_public(uint8_t pub[32], const uint8_t secret[32]);
bool mc_x25519(uint8_t shared[32], const uint8_t secret[32], const uint8_t pub[32]);

// Ed25519 identity from 32 random bytes (the seed).
void mc_ed25519_public(uint8_t pub[32], const uint8_t seed[32]);
void mc_ed25519_sign(uint8_t sig[64], const uint8_t seed[32], const uint8_t pub[32], const uint8_t *msg, size_t len);
bool mc_ed25519_check(const uint8_t sig[64], const uint8_t pub[32], const uint8_t *msg, size_t len);
// Diffie-Hellman between two Ed25519 identities, as MeshCore does it.
bool mc_ed25519_shared(uint8_t shared[32], const uint8_t seed[32], const uint8_t their_pub[32]);

#ifdef __cplusplus
}
#endif
