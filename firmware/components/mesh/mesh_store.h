// Where the mesh service keeps its data on the ESP32-S3: settings and keys in NVS, messages and
// nodes in two logs of their own (flog.c, partitions "msgs" and "nodes").
//
// Messages: the log holds them all, an index in PSRAM finds them by conversation. A message whose
// state changes is written again; the newest copy counts.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mesh_svc.h"

bool mesh_store_init(void);

// Runs fn on a stack in internal RAM and waits for it: whatever writes flash has to.
void mesh_store_run(void (*fn)(void *arg), void *arg);

// Records of NVS. Read returns the length, 0 when it is missing; write with len 0 removes it.
size_t mesh_store_read(const char *key, void *buf, size_t cap);
bool mesh_store_write(const char *key, const void *data, size_t len);

// --- Messages ---

// Conversation of a message: the peer, or for a channel its hash byte with a hash of its name, and of
// the profile when the message is marked MESH_MSG_SECOND (flags as in the message).
uint32_t mesh_store_chan_key(uint8_t hash, const char *name, uint8_t flags);
uint32_t mesh_store_conv(const mesh_msg_t *m);

// Newest message of a network, 0 none yet.
uint32_t mesh_store_last_uid(mesh_net_t net);
bool mesh_store_put(mesh_net_t net, const mesh_msg_t *m);
bool mesh_store_msg(mesh_net_t net, uint32_t uid, mesh_msg_t *out);

typedef struct {
    bool direct;
    uint32_t key;
    uint32_t last_uid;
    uint32_t read_uid;
    int count;
    int unread;
} mesh_conv_t;
// Conversations of a network, the one with the newest message first. Returns how many.
int mesh_store_convs(mesh_net_t net, mesh_conv_t *out, int max);
// Uids of a conversation older than `before` (0: from the newest), newest first. Returns how many.
int mesh_store_page(mesh_net_t net, bool direct, uint32_t key, uint32_t before, uint32_t *uids, int max);
// Messages of any conversation that contain the text (case ignored for a-z), newest first.
int mesh_store_search(mesh_net_t net, const char *text, uint32_t before, uint32_t *uids, int max);
// Everything in the conversation up to its newest message is read.
bool mesh_store_read_mark(mesh_net_t net, bool direct, uint32_t key);
bool mesh_store_delete_conv(mesh_net_t net, bool direct, uint32_t key);
bool mesh_store_delete_msg(mesh_net_t net, uint32_t uid);
// A change of anything above.
uint32_t mesh_store_version(void);

// Use of air time, kept in the message log: stored before every transmission.
bool mesh_store_air_put(const void *rec, size_t len);
size_t mesh_store_air_get(void *rec, size_t cap);

// --- Nodes ---

// Fills both lists (2 x MESH_NODES_MAX); place i is network * MESH_NODES_MAX + i.
void mesh_store_nodes_load(mesh_node_t *nodes);
// Writes one node; an entry with id 0 takes the place's stored node away.
bool mesh_store_node_put(int place, const mesh_node_t *n);
// Writes due nodes out of the way of the next erase, then erases. Call in a quiet moment, with
// the node lists locked. True when it erased something (reception was interrupted).
bool mesh_store_prepare(const mesh_node_t *nodes);

typedef struct {
    int messages;               // in the log, both networks
    int msg_fill;               // percent
    int node_fill;
    uint32_t msg_bytes;         // size of the partition
    uint32_t oldest;            // UTC of the oldest message, 0 unknown
    uint32_t erases;
    uint32_t failed;
} mesh_store_stat_t;
void mesh_store_stat(mesh_store_stat_t *out);
// Messages, nodes, settings and keys: everything goes.
void mesh_store_wipe(void);
