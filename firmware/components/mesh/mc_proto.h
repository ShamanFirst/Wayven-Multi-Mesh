// MeshCore packets: parsing and building, without any state. Follows the format documents and the
// reference code of the MeshCore project (MIT, Copyright (c) 2025 Scott Powell / rippleradios.com).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MC_MAX_PACKET   255
#define MC_MAX_PAYLOAD  184
#define MC_MAX_PATH     64
#define MC_MAX_TEXT     160     // of a message, in a group with "name: " in front

typedef enum { MC_ROUTE_SCOPED_FLOOD, MC_ROUTE_FLOOD, MC_ROUTE_DIRECT, MC_ROUTE_SCOPED_DIRECT } mc_route_t;

#define MC_TYPE_REQ      0
#define MC_TYPE_RESPONSE 1
#define MC_TYPE_TEXT     2
#define MC_TYPE_ACK      3
#define MC_TYPE_ADVERT   4
#define MC_TYPE_GROUP    5
#define MC_TYPE_GROUP_DATA 6
#define MC_TYPE_ANON     7
#define MC_TYPE_PATH     8
#define MC_TYPE_TRACE    9
#define MC_TYPE_MULTI    10

#define MC_NODE_CHAT     1
#define MC_NODE_REPEATER 2
#define MC_NODE_ROOM     3
#define MC_NODE_SENSOR   4

typedef struct {
    uint8_t route;
    uint8_t type;
    uint8_t version;
    uint16_t scope;             // transport code of a scoped flood, 0 without one
    uint8_t path_len;           // as sent: count in bits 0-5, size of an entry less one in bits 6-7
    const uint8_t *path;
    const uint8_t *payload;
    size_t len;
} mc_packet_t;

typedef struct {
    uint8_t pub[32];
    uint32_t time;
    uint8_t type;
    char name[33];
    bool has_position;
    int32_t lat_e6;
    int32_t lon_e6;
} mc_advert_t;

static inline int mc_hops(uint8_t path_len)
{
    return path_len & 63;
}

static inline size_t mc_path_bytes(uint8_t path_len)
{
    return (size_t)(path_len & 63) * ((path_len >> 6) + 1u);
}

bool mc_parse(const uint8_t *d, size_t len, mc_packet_t *out);
// Puts a packet together; path_len and path as they go out. Returns the length.
size_t mc_build(uint8_t route, uint8_t type, uint16_t scope, uint8_t path_len, const uint8_t *path,
                const uint8_t *payload, size_t len, uint8_t *out);
// The same for every copy of a packet, whatever way it came.
void mc_packet_hash(const mc_packet_t *p, uint8_t out[8]);

// The signature is checked: false when it is wrong.
bool mc_parse_advert(const mc_packet_t *p, mc_advert_t *out);
size_t mc_build_advert(const uint8_t seed[32], const mc_advert_t *a, uint8_t *out);

// Encrypted part of a packet: two bytes of authentication, then blocks of 16 bytes. secret is
// 32 bytes; a group's key of 16 bytes is filled up with zeros. Both return the length, 0 on error.
size_t mc_open(const uint8_t secret[32], const uint8_t *in, size_t len, uint8_t *out);
size_t mc_seal(const uint8_t secret[32], const uint8_t *in, size_t len, uint8_t *out);

// Key of a public "#name" channel, and the hash byte of any group key (16 or 32 bytes).
void mc_hashtag_key(const char *name, uint8_t key[16]);
uint8_t mc_group_hash(const uint8_t *key, size_t key_len);
// Transport code for a region such as "pl": repeaters of a region pass on only what carries it.
uint16_t mc_scope_code(const char *region, uint8_t type, const uint8_t *payload, size_t len);
// What the receiver of a direct message sends back: over its time, flags and text.
uint32_t mc_ack_code(const uint8_t *plain, size_t len, const uint8_t sender_pub[32]);

#ifdef __cplusplus
}
#endif
