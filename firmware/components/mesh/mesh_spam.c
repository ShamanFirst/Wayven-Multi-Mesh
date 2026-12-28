#include "mesh_spam.h"

#include <string.h>

// --- Text ---

// Next character of a text; 0 at its end. Bytes that are no UTF-8 are left out.
static uint32_t next_char(const uint8_t **p)
{
    while (**p != 0) {
        const uint8_t c = *(*p)++;
        if (c < 0x80) {
            return c;
        }
        const int more = c >= 0xF0 && c < 0xF8 ? 3 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : 0;
        uint32_t v = c & (0x3Fu >> more);
        int k = 0;
        while (k < more && ((*p)[k] & 0xC0) == 0x80) {
            v = v << 6 | ((*p)[k++] & 0x3F);
        }
        if (more > 0 && k == more) {
            *p += more;
            return v;
        }
    }
    return 0;
}

// U+00C0 to U+017F without their marks.
static const char LATIN[] = "aaaaaaaceeeeiiiidnoooooxouuuuyts"
                            "aaaaaaaceeeeiiiidnooooo-ouuuuyty"
                            "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllllnnnnnnnnnoooooooorrrrrr"
                            "ssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
_Static_assert(sizeof(LATIN) == 192 + 1, "one letter for each");
// U+03B1 to U+03C9 and U+0430 to U+045F: the Latin letter they are taken for, '.' none.
static const char GREEK[] = "ab.." "ezh." "ik." "mn.o.p..ty.x..";
static const char CYRILLIC[] = "a.b..e....k.mho.pcty.x.........." ".e...sii" "j.......";
_Static_assert(sizeof(GREEK) == 25 + 1 && sizeof(CYRILLIC) == 48 + 1, "one letter for each");

static bool invisible(uint32_t c)
{
    return c == 0xAD || (c >= 0x300 && c <= 0x36F) || c == 0x61C || c == 0x115F || c == 0x1160 || c == 0x180E ||
           (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) || c == 0x3164 ||
           (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || c >= 0xE0000;
}

// One character as it is compared, 0: left out.
static uint32_t fold_char(uint32_t c)
{
    if (invisible(c)) {
        return 0;
    }
    if (c <= 0x20 || c == 0x7F || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000) {
        return ' ';
    }
    if (c >= 0xFF01 && c <= 0xFF5E) {
        c -= 0xFEE0;                                    // wide letters
    } else if (c >= 0x1D400 && c < 0x1D6A4) {
        c = 'a' + (c - 0x1D400) % 26;                   // letters of formulas: bold, script, double
    } else if (c >= 0x1D7CE && c <= 0x1D7FF) {
        c = '0' + (c - 0x1D7CE) % 10;
    } else if (c >= 0x24B6 && c <= 0x24E9) {
        c = 'a' + (c - 0x24B6) % 26;                    // letters in circles and boxes
    } else if ((c >= 0x1F130 && c <= 0x1F149) || (c >= 0x1F150 && c <= 0x1F169) || (c >= 0x1F170 && c <= 0x1F189)) {
        c = 'a' + (c - 0x1F130) % 32;
    }
    if (c < 0x80) {
        return c >= 'A' && c <= 'Z' ? c + 32 : c;
    }
    if (c >= 0xC0 && c <= 0x17F) {
        return (uint8_t)LATIN[c - 0xC0];
    }
    if (c >= 0x218 && c <= 0x21B) {
        return c < 0x21A ? 's' : 't';
    }
    if (c >= 0x386 && c <= 0x3CE) {
        switch (c) {
        case 0x386: case 0x3AC: c = 0x3B1; break;
        case 0x388: case 0x3AD: c = 0x3B5; break;
        case 0x389: case 0x3AE: c = 0x3B7; break;
        case 0x38A: case 0x390: case 0x3AA: case 0x3AF: case 0x3CA: c = 0x3B9; break;
        case 0x38C: case 0x3CC: c = 0x3BF; break;
        case 0x38E: case 0x3AB: case 0x3B0: case 0x3CB: case 0x3CD: c = 0x3C5; break;
        case 0x38F: case 0x3CE: c = 0x3C9; break;
        case 0x3C2: c = 0x3C3; break;
        default: c += c >= 0x391 && c <= 0x3A9 ? 32 : 0;
        }
        return c >= 0x3B1 && c <= 0x3C9 && GREEK[c - 0x3B1] != '.' ? (uint8_t)GREEK[c - 0x3B1] : c;
    }
    if (c >= 0x400 && c <= 0x45F) {
        c += c < 0x410 ? 80 : c < 0x430 ? 32 : 0;
        return CYRILLIC[c - 0x430] != '.' ? (uint8_t)CYRILLIC[c - 0x430] : c;
    }
    return c;
}

static size_t put_char(uint32_t c, char *out)
{
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    out[0] = (char)((more == 1 ? 0xC0 : more == 2 ? 0xE0 : 0xF0) | c >> (6 * more));
    for (int k = 1; k <= more; k++) {
        out[k] = (char)(0x80 | (c >> (6 * (more - k)) & 0x3F));
    }
    return (size_t)more + 1;
}

size_t spam_fold(const char *in, char *out, size_t cap)
{
    const uint8_t *p = (const uint8_t *)in;
    size_t n = 0;
    for (uint32_t c; (c = next_char(&p)) != 0;) {
        c = fold_char(c);
        if (c == 0 || (c == ' ' && (n == 0 || out[n - 1] == ' '))) {
            continue;
        }
        char one[4];
        const size_t k = put_char(c, one);
        if (n + k >= cap) {
            break;
        }
        memcpy(out + n, one, k);
        n += k;
    }
    n -= n > 0 && out[n - 1] == ' ';
    out[n] = '\0';
    return n;
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

static uint32_t hash(uint32_t h, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len-- > 0) {
        h = (h ^ *p++) * 16777619u;
    }
    return h;
}

// The groups of three characters in a text, without its numbers and without the names it answers to. Returns
// how many different ones, 0 when they are too few to tell two texts apart.
static uint16_t text_set(const char *text, uint32_t set[32])
{
    char t[256];
    const size_t len = spam_fold(text, t, sizeof(t));
    size_t n = 0;
    for (size_t i = 0; i < len;) {
        const char *end;
        if (t[i] == '@' && t[i + 1] == '[' && (end = strchr(t + i, ']')) != NULL) {
            i = (size_t)(end - t) + 1;
        } else if (digit(t[i]) || ((t[i] == '-' || t[i] == '+') && digit(t[i + 1]))) {
            i++;
            while (digit(t[i]) || ((t[i] == '.' || t[i] == ',') && digit(t[i + 1]))) {
                i++;
            }
            t[n++] = '#';
        } else {
            t[n++] = t[i++];
        }
    }
    memset(set, 0, 32 * sizeof(set[0]));
    uint16_t bits = 0;
    for (size_t i = 0; i + 3 <= n; i++) {
        const uint32_t h = hash(2166136261u, t + i, 3);
        const uint32_t bit = (h ^ h >> 15) & 1023;
        bits += !(set[bit / 32] >> (bit % 32) & 1);
        set[bit / 32] |= 1u << (bit % 32);
    }
    return bits >= 8 ? bits : 0;
}

static bool alike(const spam_seen_t *a, const spam_seen_t *b)
{
    const uint32_t lo = a->size < b->size ? a->size : b->size;
    const uint32_t hi = a->size < b->size ? b->size : a->size;
    if (lo == 0 || lo * 3 < hi) {
        return false;
    }
    uint32_t both = 0;
    for (int i = 0; i < 32; i++) {
        both += (uint32_t)__builtin_popcount(a->set[i] & b->set[i]);
    }
    return both * 2 >= lo;
}

// "LoudNode108" and "loudnode 9" are the same; 0 for a name without a number or with hardly a letter.
static uint32_t name_root(const char *who)
{
    char f[64];
    const size_t len = spam_fold(who, f, sizeof(f));
    size_t n = 0;
    bool number = false;
    for (size_t i = 0; i < len; i++) {
        number = number || digit(f[i]);
        if ((f[i] >= 'a' && f[i] <= 'z') || (uint8_t)f[i] >= 0x80) {
            f[n++] = f[i];
        }
    }
    return number && n >= 4 && who[0] != '!' ? hash(2166136261u, f, n) | 1 : 0;       // "!1a2b3c4d" is no name
}

// --- The owner's list ---

void spam_defaults(spam_cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->version = SPAM_VERSION;
    c->find = SPAM_AUTO;
    c->level = 1;
}

bool spam_cfg_ok(const spam_cfg_t *c, size_t len)
{
    if (len < SPAM_CFG_SIZE(0) || c->version != SPAM_VERSION || c->count > SPAM_RULES_MAX || len < SPAM_CFG_SIZE(c->count) || c->level > 2) {
        return false;
    }
    for (int i = 0; i < c->count; i++) {
        const spam_rule_t *r = &c->rule[i];
        if (r->kind < SPAM_BLOCK || r->kind > SPAM_BLOCK_WORD || r->net > 1 || memchr(r->text, '\0', sizeof(r->text)) == NULL) {
            return false;
        }
    }
    return true;
}

void spam_list_make(spam_list_t *l, const spam_cfg_t *c)
{
    memset(l, 0, sizeof(*l));
    memcpy(&l->cfg, c, SPAM_CFG_SIZE(c->count));
    for (int i = 0; i < c->count; i++) {
        spam_fold(c->rule[i].text, l->fold[i], sizeof(l->fold[i]));
    }
}

static bool of_sender(const spam_rule_t *r)
{
    return r->kind == SPAM_BLOCK || r->kind == SPAM_ALLOW;
}

static bool same_text(const char *a, const char *b)
{
    char x[SPAM_TEXT_MAX];
    char y[SPAM_TEXT_MAX];
    spam_fold(a, x, sizeof(x));
    spam_fold(b, y, sizeof(y));
    return strcmp(x, y) == 0;
}

// Whether two rules are about the same, so that one takes the place of the other.
static bool same(const spam_rule_t *a, const spam_rule_t *b)
{
    if (of_sender(a) != of_sender(b) || (a->kind == SPAM_BLOCK_WORD) != (b->kind == SPAM_BLOCK_WORD)) {
        return false;
    }
    if (!of_sender(a)) {
        return same_text(a->text, b->text);
    }
    return a->net == b->net && (a->id != 0 && b->id != 0 ? a->id == b->id : a->net == 1 && same_text(a->text, b->text));
}

spam_put_t spam_put(spam_cfg_t *c, const spam_rule_t *r)
{
    char f[SPAM_TEXT_MAX];
    const size_t len = spam_fold(r->text, f, sizeof(f));
    if (r->kind < SPAM_BLOCK || r->kind > SPAM_BLOCK_WORD || r->net > 1 ||
        (of_sender(r) ? r->id == 0 && (r->net == 0 || len == 0) : len < SPAM_WORD_MIN)) {
        return SPAM_PUT_BAD;
    }
    int at = 0;
    while (at < c->count && !same(&c->rule[at], r)) {
        at++;
    }
    if (at == SPAM_RULES_MAX) {
        return SPAM_PUT_FULL;
    }
    spam_rule_t add = *r;
    if (at == c->count) {
        c->count++;
    } else {                                        // what the old one knew and the new one does not
        const spam_rule_t *old = &c->rule[at];
        static const uint8_t none[6];
        add.id = add.id != 0 ? add.id : old->id;
        if (memcmp(add.mac, none, 6) == 0) {
            memcpy(add.mac, old->mac, 6);
        }
        if (add.text[0] == '\0') {
            memcpy(add.text, old->text, sizeof(add.text));
        }
    }
    c->rule[at] = add;
    return SPAM_PUT;
}

bool spam_drop(spam_cfg_t *c, const spam_rule_t *r)
{
    int n = 0;
    for (int i = 0; i < c->count; i++) {
        if (c->rule[i].kind != r->kind || !same(&c->rule[i], r)) {
            c->rule[n++] = c->rule[i];
        }
    }
    const bool any = n < c->count;
    memset(&c->rule[n], 0, (size_t)(c->count - n) * sizeof(c->rule[0]));
    c->count = (uint16_t)n;
    return any;
}

int spam_rule_of(const spam_cfg_t *c, uint8_t net, bool direct, uint32_t peer, const char *who)
{
    for (int i = 0; i < c->count; i++) {
        const spam_rule_t *r = &c->rule[i];
        if (of_sender(r) && r->net == net && ((peer != 0 && r->id == peer) || (net == 1 && !direct && same_text(r->text, who)))) {
            return i;
        }
    }
    return -1;
}

bool spam_follow(spam_cfg_t *c, uint8_t net, uint32_t id, const uint8_t mac[6], const char *name)
{
    static const uint8_t none[6];
    if (id == 0 || memcmp(mac, none, 6) == 0) {
        return false;
    }
    const spam_rule_t *was = NULL;
    for (int i = 0; i < c->count; i++) {
        spam_rule_t *r = &c->rule[i];
        if (of_sender(r) && r->net == net && r->id == id) {
            const bool news = memcmp(r->mac, none, 6) == 0;
            memcpy(r->mac, news ? mac : r->mac, 6);
            return news;
        }
        was = r->kind == SPAM_BLOCK && r->net == net && memcmp(r->mac, mac, 6) == 0 ? r : was;
    }
    if (was == NULL || c->count == SPAM_RULES_MAX) {
        return false;
    }
    spam_rule_t *r = &c->rule[c->count++];
    *r = *was;
    r->id = id;
    if (name[0] != '\0') {
        memset(r->text, 0, sizeof(r->text));
        strncpy(r->text, name, sizeof(r->text) - 1);
    }
    return true;
}

uint8_t spam_listed(const spam_list_t *l, const spam_msg_t *m)
{
    char who[64];
    char text[256];
    const size_t whos = l->cfg.count > 0 ? spam_fold(m->who, who, sizeof(who)) : 0;
    bool words = false;
    uint8_t out = 0;
    for (int i = 0; i < l->cfg.count; i++) {
        const spam_rule_t *r = &l->cfg.rule[i];
        const char *f = l->fold[i];
        switch (r->kind) {
        case SPAM_BLOCK:
            if (r->net == m->net && ((r->id != 0 && r->id == m->peer) || (m->net == 1 && !m->direct && whos > 0 && strcmp(f, who) == 0))) {
                return SPAM_SENDER;
            }
            break;
        case SPAM_ALLOW:                            // letter by letter: nobody gets in with a name that only looks alike
            out |= r->net == m->net && ((r->id != 0 && r->id == m->peer) || (m->net == 1 && !m->direct && strcmp(r->text, m->who) == 0)) ? SPAM_TRUST : 0;
            break;
        case SPAM_ALLOW_NAME:
        case SPAM_BLOCK_NAME:
            if (!m->direct && strncmp(who, f, strlen(f)) == 0) {
                out |= r->kind == SPAM_ALLOW_NAME ? SPAM_TRUST : SPAM_WORD;
            }
            break;
        case SPAM_BLOCK_WORD:
            if (!m->direct && !words) {
                spam_fold(m->text, text, sizeof(text));
                words = true;
            }
            out |= !m->direct && strstr(text, f) != NULL ? SPAM_WORD : 0;
            break;
        default:
            break;
        }
    }
    return out & SPAM_TRUST ? SPAM_TRUST : out;
}

// --- Looking for spam ---

static uint32_t who_of(const spam_msg_t *m)
{
    const uint32_t h = m->peer != 0 ? hash(2166136261u ^ m->net, &m->peer, 4) : hash(84696351u ^ m->net, m->who, strlen(m->who));
    return h != 0 ? h : 1;
}

static spam_known_t *known_find(spam_state_t *s, uint32_t who)
{
    spam_known_t *k = &s->known[(who * 2654435761u >> 24) % (SPAM_KNOWN / 4) * 4];
    for (int i = 0; i < 4; i++) {
        if (k[i].good != 0 && k[i].who == who) {
            return &k[i];
        }
    }
    return NULL;
}

static void known_add(spam_state_t *s, uint32_t who, uint32_t t)
{
    spam_known_t *k = known_find(s, who);
    if (k == NULL) {
        spam_known_t *set = &s->known[(who * 2654435761u >> 24) % (SPAM_KNOWN / 4) * 4];
        k = set;
        for (int i = 0; i < 4; i++) {               // a free place, else whoever has been silent for longest
            if (set[i].good == 0) {
                k = &set[i];
                break;
            }
            k = set[i].last < k->last ? &set[i] : k;
        }
        *k = (spam_known_t){.who = who, .first = t};
    }
    k->last = t;
    k->good++;
}

// The message counted for its sender turned out to be spam.
static void known_drop(spam_state_t *s, uint32_t who)
{
    spam_known_t *k = known_find(s, who);
    if (k != NULL) {
        k->good--;
    }
}

static const uint8_t FLOOD[3] = {12, 8, 6};

int spam_flood(int level)
{
    return FLOOD[level >= 0 && level < 3 ? level : 1];
}

void spam_reset(spam_state_t *s)
{
    memset(s, 0, sizeof(*s));
}

void spam_learn(spam_state_t *s, const spam_msg_t *m)
{
    const int net = m->net & 1;
    s->since[net] = s->since[net] == 0 ? m->t : s->since[net];
    if (m->who[0] != '\0' || m->peer != 0) {
        known_add(s, who_of(m), m->t);
    }
}

static spam_seen_t *seen(spam_state_t *s, uint32_t i)
{
    return &s->ring[(s->first + i) % SPAM_RING];
}

// How many different senders are in a group of the messages in the ring.
static int senders(spam_state_t *s, const uint8_t *in)
{
    int n = 0;
    for (uint32_t i = 0; i < s->count; i++) {
        bool first = in[i];
        for (uint32_t k = 0; k < i && first; k++) {
            first = !in[k] || seen(s, k)->who != seen(s, i)->who;
        }
        n += first;
    }
    return n;
}

uint8_t spam_check(spam_state_t *s, int level, uint8_t find, const spam_msg_t *m, bool trusted, spam_hit_t *hits, int *n)
{
    static const uint8_t ALIKE[3] = {5, 4, 3}, SERIES[3] = {4, 3, 3}, WAVE[3] = {8, 6, 4};
    level = level >= 0 && level < 3 ? level : 1;
    const int net = m->net & 1;
    // What is too old goes. Also when the clock went back: then all of it.
    while (s->count > 0 && (s->count == SPAM_RING || m->t - seen(s, 0)->t > SPAM_WINDOW_S)) {
        s->first = (s->first + 1) % SPAM_RING;
        s->count--;
    }
    spam_seen_t *e = seen(s, s->count++);
    memset(e, 0, sizeof(*e));
    e->uid = m->uid;
    e->conv = m->conv;
    e->t = m->t;
    e->who = who_of(m);
    e->net = m->net;
    e->trusted = trusted;
    e->root = name_root(m->who);
    e->size = text_set(m->text, e->set);
    const spam_known_t *k = known_find(s, e->who);
    e->strange = k == NULL || m->t - k->first < SPAM_NEW_S;
    const bool settled = s->since[net] != 0 && m->t - s->since[net] >= SPAM_SETTLE_S;
    spam_learn(s, m);

    uint8_t text[SPAM_RING] = {0};                  // the same text from strangers or from this sender
    uint8_t name[SPAM_RING] = {0};
    uint8_t odd[SPAM_RING] = {0};                   // from strangers
    int texts = 0;
    int own_texts = 0;
    int own = 0;
    bool wave = false;
    for (uint32_t i = 0; i < s->count && !trusted; i++) {
        const spam_seen_t *h = seen(s, i);
        if (h->net != e->net || h->conv != e->conv || h->trusted) {
            continue;
        }
        const bool mine = h->who == e->who;
        text[i] = (h->strange || mine) && alike(h, e);
        texts += text[i];
        own_texts += text[i] && mine;
        name[i] = h->strange && e->root != 0 && h->root == e->root;
        odd[i] = h->strange;
        own += mine;
        wave = wave || (h->found & SPAM_WAVE);
    }
    const bool by_text = e->strange ? texts >= ALIKE[level] : own_texts >= ALIKE[level] + 2;
    const bool by_name = e->strange && senders(s, name) >= SERIES[level];
    const int strangers = settled && e->strange ? senders(s, odd) : 0;
    const bool by_wave = strangers >= WAVE[level] || (wave && strangers > WAVE[level] / 2);
    *n = 0;
    for (uint32_t i = 0; i < s->count; i++) {
        spam_seen_t *h = seen(s, i);
        const uint8_t was = h->found;
        h->found |= (by_text && text[i] && (e->strange || h->who == e->who) ? SPAM_ALIKE : 0) | (by_name && name[i] ? SPAM_SERIES : 0) |
                    (by_wave && odd[i] ? SPAM_WAVE : 0) | (h == e && own > FLOOD[level] ? SPAM_FLOOD : 0);
        if ((h->found & find) && !(was & find)) {
            known_drop(s, h->who);
        }
        if (h->found != was && h != e) {
            hits[(*n)++] = (spam_hit_t){.net = h->net, .uid = h->uid, .found = h->found};
        }
    }
    return e->found;
}
