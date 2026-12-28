// Where the mesh service keeps its data on the ESP32-S3: settings and keys in NVS, messages and
// nodes in two logs of their own (flog.c, partitions "msgs" and "nodes").
//
// Messages: the log holds them all, an index in PSRAM finds them by conversation. A message whose
// state changes is written again; the newest copy counts.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mesh_spam.h"
#include "mesh_svc.h"

bool mesh_store_init(void);

// Runs fn on a stack in internal RAM and waits for it: whatever writes flash has to.
void mesh_store_run(void (*fn)(void *arg), void *arg);

// Records of NVS. Read returns the length, of a longer record its beginning, 0 when there is none or it cannot
// be read: only mesh_store_missing() tells these two apart. Write with len 0 removes it.
size_t mesh_store_read(const char *key, void *buf, size_t cap);
bool mesh_store_missing(const char *key);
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
    uint32_t show_uid;              // the newest one that is not hidden, 0: all of them are
    uint32_t read_uid;
    int count;
    int unread;                     // without the hidden ones
} mesh_conv_t;
// Conversations of a network, the one with the newest message first. Returns how many.
int mesh_store_convs(mesh_net_t net, mesh_conv_t *out, int max);
// Uids of a conversation older than `before` (0: from the newest), newest first. Returns how many.
int mesh_store_page(mesh_net_t net, bool direct, uint32_t key, uint32_t before, uint32_t *uids, int max);
// Messages of any conversation that contain the text (case ignored for a-z), newest first; "" finds all.
int mesh_store_search(mesh_net_t net, const char *text, uint32_t before, uint32_t *uids, int max);
// Everything in the conversation up to its newest message is read.
bool mesh_store_read_mark(mesh_net_t net, bool direct, uint32_t key);
// What the owner deletes. A conversation goes up to the message `upto` (0: all of it), so that what came in after
// the owner looked stays. A message may be one that this log no longer has: phones may.
bool mesh_store_delete_conv(mesh_net_t net, bool direct, uint32_t key, uint32_t upto);
bool mesh_store_delete_msg(mesh_net_t net, uint32_t uid);

// The same for phones, which keep messages longer than this log: only what the owner deleted is on this list,
// never what made room for newer messages. What the spam filter found is on it as well.
typedef struct {
    uint32_t uid;                   // this message, or everything in the conversation up to it
    uint32_t key;
    uint8_t net;
    bool conv;
    bool direct;
    bool spam;                      // not deleted: `found` is what the filter thinks of the message now
    uint8_t found;                  // SPAM_AUTO bits
} mesh_gone_t;
#define MESH_GONE_SECTOR 210        // more than one sector of the log can hold
// What was deleted or found after *since (0: ever), oldest first. Moves *since to where to go on; *more: call again.
// The same may come twice. max: at least MESH_GONE_SECTOR.
int mesh_store_gone(uint32_t *since, mesh_gone_t *out, int max, bool *more);
// A change of anything above.
uint32_t mesh_store_version(void);

// --- Spam (mesh_spam.h) ---

// The owner's list and the marks are kept here, because they decide what counts as unread. The marks of a message
// are in mesh_msg_t.marks. Nothing is deleted.
void mesh_store_spam_get(spam_cfg_t *out);
// Without the list.
void mesh_store_spam_mode(bool *on, uint8_t *find, int *level);
// Stores the settings and goes through all messages again with the new list.
bool mesh_store_spam_set(const spam_cfg_t *c);
// Another number after every change of the settings, also after a restart the same one for the same settings.
uint32_t mesh_store_spam_crc(void);
// What the list says about a message that just came in.
uint8_t mesh_store_listed(const spam_msg_t *m);
bool mesh_store_hides(uint8_t marks);
uint8_t mesh_store_why(uint8_t marks);
// The marks of a message of the log, 0 when it is not there.
uint8_t mesh_store_marks(mesh_net_t net, uint32_t uid);
// Notes what the filter found (SPAM_AUTO bits) in a message of the log.
bool mesh_store_mark(mesh_net_t net, uint32_t uid, uint8_t found);
// All messages in the order they came in; *at begins with 0. False after the last one.
bool mesh_store_next(uint32_t *at, mesh_net_t *net, mesh_msg_t *out);

// Who sent the hidden messages, whoever was hidden last first.
typedef struct {
    uint8_t net;
    uint8_t marks;                  // of all these messages together
    bool direct;
    uint32_t id;                    // node number or beginning of the key, 0: there was only a name
    uint32_t uid;                   // the newest one
    uint32_t time;
    uint32_t via;                   // mesh_msg_t.packet of the newest one: where it entered a MeshCore network
    int count;
    char who[34];
    char text[72];                  // its beginning
} mesh_caught_t;
int mesh_store_caught(mesh_caught_t *out, int max, int *messages);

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
