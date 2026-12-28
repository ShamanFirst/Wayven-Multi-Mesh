// Meshtastic packets: parsing and building, without any state. Written for Wayven from the public
// description of the protocol (meshtastic.org/docs, field numbers of the protocol buffers); no code
// of the Meshtastic firmware or of its protobuf files is used.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MT_BROADCAST     0xFFFFFFFFu
#define MT_HEADER        16
#define MT_MAX_PACKET    255
#define MT_PKI_OVERHEAD  12

#define MT_PORT_TEXT     1
#define MT_PORT_POSITION 3
#define MT_PORT_NODEINFO 4
#define MT_PORT_ROUTING  5
#define MT_PORT_TELEMETRY 67
#define MT_PORT_TRACE    70

typedef struct {
    uint32_t to;
    uint32_t from;
    uint32_t id;
    uint8_t hop_limit;          // relays still allowed
    uint8_t hop_start;          // relays allowed at the start
    bool want_ack;
    bool via_mqtt;
    uint8_t channel;            // hash of the channel, 0 for a message sealed with public keys
    uint8_t next_hop;
    uint8_t relay;              // last byte of the number of the node heard
    const uint8_t *body;        // encrypted
    size_t body_len;
} mt_header_t;

typedef struct {
    uint32_t port;
    const uint8_t *payload;
    size_t len;
    bool want_response;
    uint32_t request_id;        // packet this one answers (acknowledgements)
    uint32_t reply_id;          // message this one replies to
    uint32_t emoji;             // not zero: the text is a reaction
} mt_data_t;

typedef struct {
    char long_name[40];
    char short_name[8];
    uint32_t hw_model;
    uint32_t role;
    bool licensed;
    uint8_t mac[6];             // of the chip, 0 not given
    bool has_key;
    uint8_t key[32];
} mt_user_t;

typedef struct {
    bool has_position;
    bool has_altitude;
    int32_t lat_e7;
    int32_t lon_e7;
    int32_t altitude;
    uint32_t time;
    uint32_t precision_bits;    // 0 when not sent (then exact)
} mt_position_t;

// Telemetry: the device's own measurements, or those of its sensors.
typedef struct {
    uint32_t time;
    bool device;                // battery_level .. uptime_s are set
    uint32_t battery_level;     // %, above 100 on external power
    float voltage;
    float channel_utilization;  // %
    float air_util_tx;          // %
    uint32_t uptime_s;
    bool has_temp;
    bool has_humid;
    bool has_press;
    float temperature;          // degrees Celsius
    float humidity;             // %
    float pressure;             // hPa
} mt_telemetry_t;

bool mt_parse_header(const uint8_t *d, size_t len, mt_header_t *out);
size_t mt_build_header(const mt_header_t *h, uint8_t *out);

// Key of a channel from its short form: 0 bytes = none, 1 byte = the well-known key number n,
// 16 or 32 bytes as they are. Returns its length.
size_t mt_expand_key(const uint8_t *psk, size_t len, uint8_t out[32]);
uint8_t mt_channel_hash(const char *name, const uint8_t *key, size_t key_len);
// Encrypts or decrypts the body of a channel packet in place.
bool mt_channel_crypt(const uint8_t *key, size_t key_len, uint32_t from, uint32_t id, uint8_t *data, size_t len);
// Direct messages between public keys. shared: from mt_shared_key(). out holds len less/plus
// MT_PKI_OVERHEAD bytes.
bool mt_shared_key(uint8_t shared[32], const uint8_t secret[32], const uint8_t their_pub[32]);
bool mt_pki_open(const uint8_t shared[32], uint32_t from, uint32_t id, const uint8_t *in, size_t len, uint8_t *out);
bool mt_pki_seal(const uint8_t shared[32], uint32_t from, uint32_t id, uint32_t extra, const uint8_t *in, size_t len,
                 uint8_t *out);

bool mt_parse_data(const uint8_t *d, size_t len, mt_data_t *out);
bool mt_parse_user(const uint8_t *d, size_t len, mt_user_t *out);
bool mt_parse_position(const uint8_t *d, size_t len, mt_position_t *out);
// False when it is no telemetry this parser knows (device or environment measurements).
bool mt_parse_telemetry(const uint8_t *d, size_t len, mt_telemetry_t *out);
// Error code of a routing message: 0 = delivered. Negative when it is another routing message.
int mt_parse_routing(const uint8_t *d, size_t len);

// The way a trace took: node numbers passed on the way out and back, and at each step the level in
// quarters of a dB (-128 unknown), one more than nodes when the end added its own.
#define MT_ROUTE_MAX 8
typedef struct {
    int count[2];
    uint32_t node[2][MT_ROUTE_MAX];
    int snr_count[2];
    int8_t snr_q[2][MT_ROUTE_MAX + 1];
} mt_route_t;
bool mt_parse_route(const uint8_t *d, size_t len, mt_route_t *out);
size_t mt_build_route(const mt_route_t *r, uint8_t *out, size_t cap);
size_t mt_build_position(const mt_position_t *p, uint8_t *out, size_t cap);

size_t mt_build_data(const mt_data_t *d, uint8_t *out, size_t cap);
size_t mt_build_user(uint32_t node, const mt_user_t *u, uint8_t *out, size_t cap);

// True when the bytes are valid UTF-8 without control characters other than line breaks and tabs.
bool mesh_text_ok(const uint8_t *s, size_t len);
// Longest prefix of at most max bytes that does not cut a character.
size_t mesh_text_cut(const char *s, size_t max);

#ifdef __cplusplus
}
#endif
