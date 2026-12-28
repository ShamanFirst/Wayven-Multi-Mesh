// Which messages are spam. Pure: no clock, no storage and no tasks in here (tests/host/spam_test.c).
//
// Two things decide. The owner's list names senders, beginnings of names and words. And, only when switched
// on, the filter looks for spam itself, in channels: the same text again and again, one name with ever new
// numbers, one sender who does not stop, and many senders at once whom nobody has heard before.
//
// On a MeshCore channel a sender is nothing but the name in front of the text: there is no key and no number
// in the packet, and whoever wants to can change the name with every message. That is why the filter looks at
// what messages have in common and not only at who sent them.
//
// Nothing is deleted. What is found is marked, and the marks count only while the filter is on.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Why a message is not shown. The first four are found by the filter, the others come from the owner's list.
#define SPAM_ALIKE  1       // nearly the same text as others
#define SPAM_SERIES 2       // one name with changing numbers
#define SPAM_FLOOD  4       // too many from one sender
#define SPAM_WAVE   8       // many unknown senders at once
#define SPAM_AUTO   15
#define SPAM_TRUST  16      // on the white list: shown whatever was found
#define SPAM_WORD   32      // a blocked word or beginning of a name
#define SPAM_SENDER 64      // a blocked sender

#define SPAM_RULES_MAX 100
#define SPAM_TEXT_MAX  36   // bytes with the end; a name has up to 33
#define SPAM_WORD_MIN  3    // letters: a shorter one would hide half of all messages

typedef enum {
    SPAM_BLOCK = 1,         // a sender: by number or key, on a MeshCore channel by name
    SPAM_ALLOW,
    SPAM_BLOCK_NAME,        // names that begin like this
    SPAM_ALLOW_NAME,
    SPAM_BLOCK_WORD,        // messages of a channel with this in them
} spam_kind_t;

typedef struct {
    uint8_t kind;           // spam_kind_t
    uint8_t net;            // of a sender; 0 for names and words, which count in both networks
    uint8_t mac[6];         // Meshtastic, 0 unknown: the same device under a new number is found by it
    uint32_t id;            // node number or first four bytes of the key, 0: only the name is known
    char text[SPAM_TEXT_MAX];
} spam_rule_t;

typedef struct {
    uint8_t version;        // SPAM_VERSION
    uint8_t on;             // looks for spam itself
    uint8_t find;           // SPAM_AUTO bits
    uint8_t level;          // 0 careful, 1 usual, 2 strict
    uint16_t count;
    uint16_t spare;
    spam_rule_t rule[SPAM_RULES_MAX];
} spam_cfg_t;
#define SPAM_VERSION 1
#define SPAM_CFG_SIZE(count) (offsetof(spam_cfg_t, rule) + (size_t)(count) * sizeof(spam_rule_t))

// The settings together with the texts of the rules as they are compared.
typedef struct {
    spam_cfg_t cfg;
    char fold[SPAM_RULES_MAX][SPAM_TEXT_MAX];
} spam_list_t;

typedef struct {
    uint8_t net;
    bool direct;
    uint32_t conv;          // the conversation
    uint32_t uid;
    uint32_t t;             // seconds, never less than in the message before
    uint32_t peer;          // node number, 0 unknown
    const char *who;
    const char *text;
} spam_msg_t;

// Off, everything it can find, the usual level, nothing on the list.
void spam_defaults(spam_cfg_t *c);
// False when the settings make no sense, as after an interrupted write.
bool spam_cfg_ok(const spam_cfg_t *c, size_t len);
void spam_list_make(spam_list_t *l, const spam_cfg_t *c);

typedef enum { SPAM_PUT, SPAM_PUT_FULL, SPAM_PUT_BAD } spam_put_t;
// Adds a rule or changes one about the same. A sender is either blocked or trusted: the opposite rule goes.
spam_put_t spam_put(spam_cfg_t *c, const spam_rule_t *r);
bool spam_drop(spam_cfg_t *c, const spam_rule_t *r);
// The rule about exactly this sender, -1 none.
int spam_rule_of(const spam_cfg_t *c, uint8_t net, bool direct, uint32_t peer, const char *who);
// A device that is blocked came back with another number: true when a rule was added for it.
bool spam_follow(spam_cfg_t *c, uint8_t net, uint32_t id, const uint8_t mac[6], const char *name);

// What the list says about a message: SPAM_SENDER, SPAM_TRUST, SPAM_WORD or 0.
uint8_t spam_listed(const spam_list_t *l, const spam_msg_t *m);
// Which of a message's marks hide it now, 0: it is shown.
static inline uint8_t spam_why(const spam_cfg_t *c, uint8_t marks)
{
    const uint8_t own = marks & (SPAM_SENDER | SPAM_WORD);
    return own != 0 ? own : c->on && !(marks & SPAM_TRUST) ? marks & c->find & SPAM_AUTO : 0;
}
static inline bool spam_hides(const spam_cfg_t *c, uint8_t marks)
{
    return spam_why(c, marks) != 0;
}

// --- Looking for spam ---

#define SPAM_WINDOW_S 600       // what is compared with each other
#define SPAM_NEW_S    3600      // so long a sender counts as unknown
#define SPAM_SETTLE_S 86400     // so long a new device learns who is around before it reports a wave
#define SPAM_RING     128
#define SPAM_KNOWN    1024      // senders remembered, in sets of four

typedef struct {
    uint32_t uid;
    uint32_t conv;
    uint32_t t;
    uint32_t who;
    uint32_t root;              // the name without its numbers, 0: it has none
    uint32_t set[32];           // the text in groups of three characters
    uint16_t size;              // bits in it, 0: too short to compare
    uint8_t net;
    uint8_t found;
    bool strange;               // from somebody not known then
    bool trusted;
} spam_seen_t;

typedef struct {
    uint32_t who;
    uint32_t first;             // time of the first message that was no spam
    uint32_t last;
    uint32_t good;              // such messages, 0: free
} spam_known_t;

typedef struct {
    spam_seen_t ring[SPAM_RING];    // the messages of the last ten minutes: count of them from first on
    uint32_t first;
    uint32_t count;
    spam_known_t known[SPAM_KNOWN];
    uint32_t since[2];          // time of the network's first message, 0 none yet
} spam_state_t;

typedef struct {
    uint8_t net;
    uint8_t found;              // all marks of that message now
    uint32_t uid;
} spam_hit_t;

// How many messages of one sender in ten minutes are still fine.
int spam_flood(int level);
void spam_reset(spam_state_t *s);
// A message from before that was no spam: its sender is known.
void spam_learn(spam_state_t *s, const spam_msg_t *m);
// Judges a message of a channel and returns its marks; level and find as in the settings. Earlier ones that turn
// out to belong to the same spam are written to hits (SPAM_RING places); *n tells how many.
uint8_t spam_check(spam_state_t *s, int level, uint8_t find, const spam_msg_t *m, bool trusted, spam_hit_t *hits, int *n);

// Text as it is compared: small letters without marks, look-alikes of other alphabets as the Latin letter,
// nothing invisible, single spaces. Never longer than the text. Returns the length.
size_t spam_fold(const char *in, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
