// Messages, nodes and settings of the two mesh networks, Meshtastic and MeshCore. One background
// task takes the packets of both modems, keeps the latest messages and the nodes heard, and sends
// what the user writes.
//
// The device is a silent client: it never relays or repeats. It transmits when the user sends
// something, and, only when switched on in the settings, to acknowledge private messages, to answer
// questions about itself and to announce itself every few hours. Both networks share one budget of air time.
//
// Meshtastic may be received with two profiles at once (mesh_net_cfg_t.preset2). Its channels then
// exist twice: channel i of the second profile has the number MESH_CHANS_MAX + i everywhere below.
// Nodes are one list; each remembers the profile it was heard with last, and is written to with that.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mesh_modem.h"
#include "mesh_spam.h"
#include "mt_proto.h"

#define MESH_KEEP_MAX    40         // newest messages per network kept in RAM; the log has them all
#define MESH_NODES_MAX   384        // per network; MeshCore repeaters alone can fill 128 in a day
#define MESH_CHANS_MAX   8
#define MESH_TEXT_MAX    240
#define MESH_AIR_LIMIT_MS 324000    // of air time in an hour: 9 % (10 % are allowed in 869.4-869.65 MHz)

typedef enum {
    MESH_ST_RECEIVED,
    MESH_ST_SENDING,
    MESH_ST_SENT,               // on the air, nothing heard of it since
    MESH_ST_RELAYED,            // we heard another node pass it on
    MESH_ST_DELIVERED,          // the receiver acknowledged it
    MESH_ST_NO_ACK,             // no acknowledgement in time: it may have arrived all the same
    MESH_ST_FAILED,             // not sent
} mesh_status_t;

#define MESH_MSG_REACTION 1    // Meshtastic: the text is an emoji put on the message `reply`
// Meshtastic: the profile the message came or went with, as its number + 1; 0 in messages from
// before 0.1.1, when it was not kept.
// The number's fourth bit came later and stands apart from the others.
#define MESH_MSG_PRESET(flags) ((((flags) >> 1) & 7) | (((flags) >> 2) & 8))
#define MESH_MSG_PRESET_BITS(preset) (((((preset) + 1) & 7) << 1) | ((((preset) + 1) & 8) << 2))
// A channel with a name of its own, heard with the second profile: a conversation apart from that of
// the same channel with the first one.
#define MESH_MSG_SECOND   16

typedef struct {
    uint32_t uid;               // counts up per network, 0 = none
    uint32_t time;              // UTC, 0 when the clock was not set
    uint32_t peer;              // private message: the other side; otherwise the sender, 0 unknown
    uint32_t packet;            // what an acknowledgement or a relayed copy is recognised by. Of a MeshCore channel's
                                // message from others: MESH_VIA of the first repeater, 0 unknown
    uint32_t mc_time;           // MeshCore: time inside the packet, for sending it again unchanged
    uint32_t reply;             // Meshtastic: packet of the message this answers or reacts to, 0 none
    uint8_t flags;              // MESH_MSG_*
    uint8_t marks;              // SPAM_*: what the filter and the owner's list say
    uint8_t spare[2];
    int16_t rssi;
    int8_t snr;
    uint8_t hops;               // 255 unknown
    uint8_t status;             // mesh_status_t
    bool direct;
    bool unread;
    uint8_t chan;               // channel's hash, for messages of a channel
    char chan_name[24];
    char who[34];               // sender, or the receiver of our own private message
    char text[MESH_TEXT_MAX];
} mesh_msg_t;

// The repeater that heard the sender first, by the first bytes of its key: the only trace of a place in a message
// of a MeshCore channel. It is not signed, so whoever wants to can write something else there.
#define MESH_VIA(bytes, value) ((uint32_t)(bytes) << 24 | (value))

#define MESH_NODE_KEY      1    // public key known
#define MESH_NODE_POS      2
#define MESH_NODE_KEY_DIFF 4    // announced another key later: the first one stays in use
#define MESH_NODE_PATH     8    // MeshCore: way to the node known
#define MESH_NODE_NAMED    16
#define MESH_NODE_MQTT     32   // Meshtastic: its last packet came through the internet (MQTT)
#define MESH_NODE_LICENSED 64   // Meshtastic: a licensed radio amateur (no encryption)

// What of the second part of mesh_node_t is known (info).
#define MESH_INFO_ALT      1    // alt_m
#define MESH_INFO_DEVICE   2    // battery, volt_mv, chan_util, air_util, uptime_s
#define MESH_INFO_TEMP     4
#define MESH_INFO_HUMID    8
#define MESH_INFO_PRESS    16

typedef struct {
    uint32_t id;                // node number, MeshCore: first four bytes of the public key
    uint8_t key[32];
    char name[34];
    char short_name[6];
    uint8_t flags;
    uint8_t type;               // Meshtastic role, MeshCore node type
    uint16_t hw;
    int32_t lat_e7;
    int32_t lon_e7;
    uint32_t heard;             // UTC, 0 = clock was not set
    uint32_t advert;            // MeshCore: time in its last announcement
    int16_t rssi;               // only of packets that came without a relay
    int8_t snr;
    uint8_t hops;               // 255 unknown
    uint8_t path_len;           // MeshCore, as in the packets
    uint8_t path[24];
    // Zero in nodes stored by older versions (mesh_store reads the shorter entries too).
    uint8_t info;               // MESH_INFO_*
    int16_t alt_m;
    uint8_t pos_bits;           // Meshtastic: precision of the position, 32 exact, 0 unknown
    uint8_t battery;            // %, 101 on external power
    uint16_t volt_mv;
    uint32_t first;             // UTC when first heard, 0 unknown
    uint32_t pos_time;          // UTC when the position came
    uint32_t telem;             // UTC of the latest telemetry
    uint32_t uptime_s;
    uint32_t packets;           // heard from it since it is on the list
    uint16_t chan_util;         // tenths of a percent: how busy the channel is where it stands
    uint16_t air_util;          // tenths of a percent: its own transmissions
    int16_t temp_c10;           // tenths of a degree Celsius
    uint16_t press_hpa10;       // tenths of a hectopascal
    uint8_t humid;              // %
    uint8_t user;               // MESH_USER_*: set here, not by the network
    uint8_t relay;              // Meshtastic: last byte of the node we heard its latest packet from
    uint8_t preset;             // Meshtastic: profile it was heard with last, number + 1, 0 unknown
    uint8_t mac[6];             // Meshtastic: address of its chip as it announced it first, 0 unknown
    uint8_t spare[2];
} mesh_node_t;

#define MESH_USER_FAV    1      // a favourite: first in the lists, never pushed out
#define MESH_USER_MUTE   2      // its messages make no note

typedef struct {
    char name[24];              // "" = the network's public channel
    uint8_t key_len;            // Meshtastic 0, 1, 16 or 32; MeshCore 16
    uint8_t key[32];
} mesh_chan_t;

typedef struct {
    char name[34];
    char short_name[6];         // Meshtastic
    uint8_t preset;             // Meshtastic: index of mesh_svc_preset()
    uint8_t hops;               // Meshtastic: relays allowed for our messages
    int8_t power_dbm;
    bool ack;                   // acknowledge private messages
    bool position;              // put our position into the announcement (MeshCore)
    char region[24];            // MeshCore: scope of our floods, "" = none
    uint8_t nchan;
    mesh_chan_t chan[MESH_CHANS_MAX];
    uint8_t announce_h;         // announce ourselves every so many hours, 0 = only by hand
    bool answer;                // Meshtastic: answer when asked who we are, or for a trace
    uint8_t mute;               // bit per channel: its messages make no note
    // Since 0.1.1, stored apart: an older program still reads the part above.
    uint8_t preset2;            // Meshtastic: second profile received at the same time, number + 1, 0 none
    uint8_t mute2;              // like mute, for the channels of the second profile
} mesh_net_cfg_t;

typedef enum {
    MESH_TX_OK,
    MESH_TX_NO_RADIO,
    MESH_TX_COUNTRY,            // the band may not be used this way in the chosen country
    MESH_TX_BUDGET,             // air time of the last hour is used up
    MESH_TX_BUSY,               // something is being sent already
    MESH_TX_NO_KEY,             // the node has not announced its key
    MESH_TX_NO_CLOCK,           // MeshCore needs the time of day
    MESH_TX_TOO_LONG,
    MESH_TX_CHANNEL_BUSY,       // the channel did not get free
    MESH_TX_ERROR,
} mesh_tx_t;

typedef struct {
    bool radio;                 // radio found and receiving
    uint32_t packets[MESH_RXS];         // good packets since start-up
    uint32_t bad[MESH_RXS];             // wrong checksum
    uint32_t sent[MESH_NETS];
    uint32_t last_heard[MESH_RXS];      // seconds ago, UINT32_MAX never
    uint32_t air_ms;            // used in the last hour, both networks
    int nodes[MESH_NETS];
    int unread[MESH_NETS];      // messages not read yet
    uint32_t lost;              // messages that could not be stored
    uint32_t air_limit_ms;
    int32_t crystal_ppb;
} mesh_svc_stat_t;

// What one receiver's reception shows, for the reception status card.
typedef struct {
    uint32_t senders;           // different senders heard in the last hour (MeshCore: by the first
                                // byte of their key, or the name in a group message)
    uint32_t readable;          // packets opened with a key here, or plain ones (announcements)
    uint32_t no_key;            // packets for us or for a channel that no key here opened
    int cfo_count;              // carrier offsets of the latest good packets
    int32_t cfo_hz;             // their median: our error together with that of the senders
    int32_t cfo_min_hz;
    int32_t cfo_max_hz;
    int cal_senders;            // senders gathered for the next correction of the crystal
    uint32_t dropped;           // good packets lost because the service's queue was full
} mesh_svc_rx_t;

// Reads the stored state, then starts the radio, the modems and the service. False when something
// is missing: then nothing of it runs.
bool mesh_svc_start(void);
bool mesh_svc_ready(void);
bool mesh_svc_radio_ok(void);
void mesh_svc_get(mesh_svc_stat_t *out);
void mesh_svc_rx(mesh_rx_t rx, mesh_svc_rx_t *out);
// Air time in ms of a message with this many bytes of text, as sending books it: both networks
// hear nothing for at least that long.
uint32_t mesh_svc_air_ms(mesh_rx_t rx, size_t text_len);
// Goes up with every change of messages, nodes or settings.
uint32_t mesh_svc_version(void);
uint32_t mesh_svc_msg_version(void);

// One message, also one that is no longer in RAM. The name of its channel is filled in.
bool mesh_svc_message(mesh_net_t net, uint32_t uid, mesh_msg_t *out);
void mesh_svc_mark_read(mesh_net_t net, bool direct, uint32_t key);
// Key of a channel's conversation (mesh_store.h).
uint32_t mesh_svc_chan_key(mesh_net_t net, int chan);
// Nodes, heard last first. Returns how many.
int mesh_svc_nodes(mesh_net_t net, mesh_node_t *out, int max);
bool mesh_svc_node(mesh_net_t net, uint32_t id, mesh_node_t *out);
void mesh_svc_forget_node(mesh_net_t net, uint32_t id);
// Sets and clears MESH_USER_* bits.
bool mesh_svc_node_user(mesh_net_t net, uint32_t id, uint8_t set, uint8_t clear);
// MeshCore: forget the way to a node, the next message floods the network.
bool mesh_svc_path_reset(uint32_t id);
// Settings of the spam filter (mesh_store.h has the other half). Switching it on or changing how it looks for spam
// goes through the stored messages too: a few seconds later those are marked as well.
// fn changes a copy and says whether that is to be kept. False when it was not, or could not be stored.
bool mesh_svc_spam_change(bool (*fn)(spam_cfg_t *c, void *arg), void *arg);
// The newest message that came in since the last call, for a note on screen.
bool mesh_svc_take_news(mesh_net_t *net, mesh_msg_t *out);

// Whether a text could be sent now. chan is the index of a channel; peer the node of a private message.
mesh_tx_t mesh_svc_can_send(mesh_net_t net, bool direct, int chan, uint32_t peer, const char *text);
// Queues it; the message shows up at once with MESH_ST_SENDING.
mesh_tx_t mesh_svc_send(mesh_net_t net, bool direct, int chan, uint32_t peer, const char *text);
// The same as an answer to the message whose packet is `reply` (Meshtastic), or as a reaction: then
// the text is one emoji. MeshCore has neither: the text goes as it is.
mesh_tx_t mesh_svc_send_reply(mesh_net_t net, bool direct, int chan, uint32_t peer, const char *text,
                              uint32_t reply, bool reaction);
mesh_tx_t mesh_svc_resend(mesh_net_t net, uint32_t uid);
// Announces our name and public key once (NodeInfo or an advert).
mesh_tx_t mesh_svc_announce(mesh_net_t net);
// How the last transmission ended, for a note: true once per transmission that failed.
bool mesh_svc_take_error(mesh_tx_t *out);
const char *mesh_svc_tx_text(mesh_tx_t err);
// Longest text in bytes; slot: place of Meshtastic's profile.
size_t mesh_svc_text_max(mesh_net_t net, int slot);

void mesh_svc_cfg(mesh_net_t net, mesh_net_cfg_t *out);
void mesh_svc_set_cfg(mesh_net_t net, const mesh_net_cfg_t *cfg);
const char *mesh_svc_chan_name(mesh_net_t net, int chan);
// Hash byte of a channel, what messages are filed under.
uint8_t mesh_svc_chan_hash(mesh_net_t net, int chan);
// Adds a channel. key: base64, hex or empty (MeshCore "#name" makes its own). False when it is not valid.
bool mesh_svc_add_chan(mesh_net_t net, const char *name, const char *key);
// Number of the channel a message belongs to, -1 when it is not set up now.
int mesh_svc_msg_chan(mesh_net_t net, const mesh_msg_t *m);
// The profile (number, -1 none) in place 0 or 1, and the place a node is written to with.
int mesh_svc_slot_preset(int slot);
int mesh_svc_node_slot(const mesh_node_t *n);
#define MESH_PRESETS 9
int mesh_svc_preset_count(void);
// The profile's name on the air and, unless NULL, its settings with a main channel that has no name of its own.
const char *mesh_svc_preset(int i, lr_lora_cfg_t *cfg);
// Number of Meshtastic's profile with these settings, -1 none.
int mesh_svc_preset_of(const lr_lora_cfg_t *cfg);
// Our own address as the network shows it: "!1a2b3c4d" or the start of the public key.
void mesh_svc_own_id(mesh_net_t net, char *buf, size_t len);

bool mesh_svc_del_chan(mesh_net_t net, int chan);

// Questions to a Meshtastic node, one at a time. The answer to a trace is kept for
// mesh_svc_trace(); the others end up in the node's entry.
typedef enum { MESH_ASK_TRACE, MESH_ASK_INFO, MESH_ASK_POSITION, MESH_ASK_TELEMETRY } mesh_ask_t;
mesh_tx_t mesh_svc_ask(mesh_ask_t what, uint32_t node);
typedef struct {
    uint32_t node;              // asked last, 0 none yet
    uint32_t asked;             // UTC
    bool waiting;
    bool done;
    float snr_db;               // of the answer, as we heard it
    mt_route_t route;
} mesh_trace_t;
void mesh_svc_trace(mesh_trace_t *out);
// Sends our position to the main channel (Meshtastic).
mesh_tx_t mesh_svc_send_position(void);
// The same as mesh_svc_announce(), but nobody passes it on.
mesh_tx_t mesh_svc_announce_near(mesh_net_t net);

// --- For the curious: what the radio heard, packet by packet ---

typedef enum { MESH_PK_OPEN, MESH_PK_NO_KEY, MESH_PK_AGAIN, MESH_PK_BAD, MESH_PK_OTHER } mesh_pk_state_t;
typedef struct {
    uint32_t seq;               // counts up from 1
    uint32_t time;              // UTC, 0 unknown
    uint32_t up_ms;             // since start-up
    uint32_t air_ms;
    float snr;
    float cfo_hz;
    int16_t rssi;
    uint16_t preamble;
    uint8_t net;
    uint8_t tx;                 // ours
    uint8_t cr;
    uint8_t state;              // mesh_pk_state_t; OTHER: private between others, or of a profile only scanned
    uint8_t sf;
    int8_t preset;              // Meshtastic: number of the profile, -1 MeshCore
    uint32_t bw_hz;
    int16_t port;               // Meshtastic: port of a packet that could be opened, -1 unknown
    uint8_t len;
    uint8_t data[255];
} mesh_pk_t;
#define MESH_PK_KEEP 160
// Copies packet seq; false when it is gone or not there yet.
bool mesh_svc_packet(uint32_t seq, mesh_pk_t *out);
uint32_t mesh_svc_packet_last(void);

// The last day in steps of ten minutes.
#define MESH_HIST_STEPS 144
#define MESH_HIST_STEP_S 600
typedef struct {
    uint16_t good[MESH_RXS];
    uint16_t bad[MESH_RXS];
    uint32_t air_ms[MESH_RXS];  // others on the air, as far as we heard them
    uint32_t tx_ms;
    int16_t noise_half_dbm;     // quietest level seen, 0 none
} mesh_hist_t;
// Oldest first; the last one is still running. Returns how many.
int mesh_svc_history(mesh_hist_t *out, int max);

// How well a receiver hears now: the strongest readable packet of the last MESH_SIGNAL_MIN minutes
// and the newest one. Every packet counts, whoever sent it last: that is the signal our antenna got.
#define MESH_SIGNAL_MIN 15
typedef struct {
    int packets;                // in those minutes; 0: nothing heard, the rest is not set
    int8_t snr;
    int16_t rssi;
    int8_t last_snr;
    int16_t last_rssi;
} mesh_signal_t;
void mesh_svc_signal(mesh_rx_t rx, mesh_signal_t *out);

// Our keys, for a backup or a move: 32 bytes each, and the Meshtastic node number.
typedef struct {
    uint32_t mt_node;
    uint8_t mt_secret[32];
    uint8_t mc_seed[32];
} mesh_identity_t;
void mesh_svc_identity(mesh_identity_t *out);
bool mesh_svc_set_identity(const mesh_identity_t *id);      // takes effect after a restart
void mesh_svc_public_key(mesh_net_t net, uint8_t key[32]);

// Writes what waits in RAM; before a restart.
void mesh_svc_flush(void);
// Factory reset of the mesh part; nothing is stored afterwards.
void mesh_svc_wipe(void);

// What the service asks the rest of the device (main/).
const char *mesh_host_country(void);
bool mesh_host_position(double *lat, double *lon);
// The owner typed the position in, it did not come from a phone: only then another node that asks
// for it gets an answer.
bool mesh_host_position_typed(void);
// How exactly the position goes out (Meshtastic's precision bits, 32 exact) and how often it does so
// by itself on Meshtastic's main channel, 0 never.
int mesh_host_precision(void);
int mesh_host_share_min(void);
