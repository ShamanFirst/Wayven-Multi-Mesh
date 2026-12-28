// The spam filter: how texts are compared, the owner's list, and what the filter finds by itself.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mesh_spam.h"

static int s_bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); s_bad++; } } while (0)

static spam_state_t S;
static spam_cfg_t C;
static spam_list_t L;
static uint8_t marks[4000];         // of every message sent in a test
static uint32_t uid;

static uint8_t say(uint32_t t, uint32_t peer, const char *who, const char *text)
{
    static spam_hit_t hits[SPAM_RING];
    int n;
    const spam_msg_t m = {.net = peer != 0 ? 0 : 1, .conv = 7, .uid = ++uid, .t = t, .peer = peer, .who = who, .text = text};
    marks[uid] = spam_check(&S, C.level, C.find, &m, false, hits, &n);
    CHECK(n >= 0 && n < SPAM_RING);
    for (int i = 0; i < n; i++) {
        CHECK(hits[i].uid < uid && hits[i].net == m.net);
        marks[hits[i].uid] = hits[i].found;
    }
    return marks[uid];
}

static int hidden(uint32_t from)
{
    int n = 0;
    for (uint32_t i = from; i <= uid; i++) {
        n += spam_hides(&C, marks[i]);
    }
    return n;
}

static void fold(const char *in, const char *want)
{
    char out[128];
    const size_t n = spam_fold(in, out, sizeof(out));
    if (strcmp(out, want) != 0 || n != strlen(want)) {
        printf("\"%s\" became \"%s\" and not \"%s\"\n", in, out, want);
        s_bad++;
    }
}

// Also in the phone app (SpamTest.kt): both have to agree on what is blocked.
static void test_fold(void)
{
    fold("Zażółć GĘŚLĄ jaźń", "zazolc gesla jazn");
    fold("  a \t b\n", "a b");
    fold("S\u200BP\u00ADA\u2060M", "spam");
    fold("\uFF33\uFF30\uFF21\uFF2D", "spam");
    fold("\U0001D412\U0001D429\U0001D41A\U0001D426", "spam");
    fold("\U0001F182\U0001F17F\U0001F170\U0001F17C", "spam");
    fold("\u24C8\u24DF\u24D0\u24DC", "spam");
    fold("\u0421\u0440\u0430\u043C", "cpam");             // Cyrillic
    fold("\u0391\u03B8\u03AE\u03BD\u03B1", "a\u03B8hna");
    fold("\u041C\u043E\u0441\u043A\u0432\u0430 \u0401\u0436", "mockba e\u0436");
    fold("e\u0301e\u0308", "ee");
    fold("\u0162ara \u021Aara", "tara tara");
    fold("👋🏿 hej ❤️", "👋🏿 hej ❤");
    fold("a\xC5", "a");                                   // cut in the middle of a character
    fold("\xFF\xFE\xC0\x80ok", "ok");
    fold("", "");
    char tiny[4];
    CHECK(spam_fold("ab\u0436d", tiny, sizeof(tiny)) == 2 && strcmp(tiny, "ab") == 0);
}

static spam_rule_t rule(int kind, int net, uint32_t id, const char *text)
{
    spam_rule_t r = {.kind = (uint8_t)kind, .net = (uint8_t)net, .id = id};
    strncpy(r.text, text, sizeof(r.text) - 1);
    return r;
}

static spam_put_t put(int kind, int net, uint32_t id, const char *text)
{
    const spam_rule_t r = rule(kind, net, id, text);
    return spam_put(&C, &r);
}

static uint8_t listed(int net, bool direct, uint32_t peer, const char *who, const char *text)
{
    spam_list_make(&L, &C);
    const spam_msg_t m = {.net = (uint8_t)net, .direct = direct, .peer = peer, .who = who, .text = text};
    return spam_listed(&L, &m);
}

static void test_list(void)
{
    spam_defaults(&C);
    CHECK(!C.on && C.find == SPAM_AUTO && C.level == 1 && C.count == 0);
    CHECK(spam_cfg_ok(&C, SPAM_CFG_SIZE(0)) && !spam_cfg_ok(&C, 3));
    CHECK(listed(1, false, 0, "Jan", "hej") == 0);

    CHECK(put(SPAM_BLOCK, 0, 0x1a2b3c4d, "Zły") == SPAM_PUT);
    CHECK(put(SPAM_BLOCK, 1, 0, "Natręt 1") == SPAM_PUT);
    CHECK(put(SPAM_BLOCK, 0, 0, "bez numeru") == SPAM_PUT_BAD);
    CHECK(put(SPAM_BLOCK, 1, 0, "\u200B") == SPAM_PUT_BAD);
    CHECK(put(SPAM_BLOCK_WORD, 0, 0, "ab") == SPAM_PUT_BAD);
    CHECK(put(9, 0, 1, "x") == SPAM_PUT_BAD);
    CHECK(C.count == 2);
    // Meshtastic: the number, whatever the name. Private messages too.
    CHECK(listed(0, false, 0x1a2b3c4d, "Inna nazwa", "x") == SPAM_SENDER);
    CHECK(listed(0, true, 0x1a2b3c4d, "Inna nazwa", "x") == SPAM_SENDER);
    CHECK(listed(0, false, 0x1a2b3c4e, "Zły", "x") == 0);
    // MeshCore: the name, also when dressed up. A private message has a key: there the name says nothing.
    CHECK(listed(1, false, 0, "natret\u200B 1", "x") == SPAM_SENDER);
    CHECK(listed(1, true, 5, "Natręt 1", "x") == 0);
    CHECK(listed(0, false, 9, "Natręt 1", "x") == 0);

    // The same sender once: trusted now, then blocked again with a key.
    CHECK(put(SPAM_ALLOW, 1, 0, "natret 1") == SPAM_PUT && C.count == 2);
    CHECK(listed(1, false, 0, "natret 1", "x") == SPAM_TRUST);
    CHECK(listed(1, false, 0, "Natręt 1", "x") == 0);           // letter by letter
    CHECK(put(SPAM_BLOCK, 1, 77, "natret 1") == SPAM_PUT && C.count == 2);
    CHECK(listed(1, true, 77, "", "x") == SPAM_SENDER);
    CHECK(put(SPAM_BLOCK, 1, 78, "natret 1") == SPAM_PUT && C.count == 3);        // another node of that name

    CHECK(put(SPAM_BLOCK_NAME, 0, 0, "SPAM-NODE") == SPAM_PUT);
    CHECK(put(SPAM_BLOCK_WORD, 0, 0, "Kup  TERAZ") == SPAM_PUT);
    CHECK(listed(1, false, 0, "spam-node-17", "x") == SPAM_WORD);
    CHECK(listed(0, false, 3, "SPAM-NODE-17", "x") == SPAM_WORD);
    CHECK(listed(1, false, 0, "to SPAM-NODE", "x") == 0);
    CHECK(listed(1, false, 0, "Ala", "a wy kup teraz!") == SPAM_WORD);
    CHECK(listed(1, true, 4, "Ala", "a wy kup teraz!") == 0);     // never in private
    CHECK(put(SPAM_ALLOW, 1, 0, "SPAM-NODE-17") == SPAM_PUT);
    CHECK(listed(1, false, 0, "SPAM-NODE-17", "kup teraz") == SPAM_TRUST);
    CHECK(put(SPAM_ALLOW_NAME, 0, 0, "spam-node") == SPAM_PUT);     // takes the place of the blocked beginning
    CHECK(listed(1, false, 0, "SPAM-NODE-18", "x") == SPAM_TRUST);
    const int count = C.count;
    const spam_rule_t gone = rule(SPAM_ALLOW_NAME, 0, 0, "SPAM-node"), never = rule(SPAM_BLOCK_NAME, 0, 0, "SPAM-node");
    CHECK(!spam_drop(&C, &never) && spam_drop(&C, &gone) && C.count == count - 1);
    CHECK(spam_cfg_ok(&C, SPAM_CFG_SIZE(C.count)) && !spam_cfg_ok(&C, SPAM_CFG_SIZE(C.count) - 1));

    // Full. What is on it can still be changed.
    char name[24];
    for (int i = 0; C.count < SPAM_RULES_MAX; i++) {
        snprintf(name, sizeof(name), "osoba %d", i);
        CHECK(put(SPAM_BLOCK, 1, 0, name) == SPAM_PUT);
    }
    CHECK(put(SPAM_BLOCK, 1, 0, "jeszcze jedna") == SPAM_PUT_FULL && put(SPAM_ALLOW, 1, 0, "osoba 3") == SPAM_PUT);
    CHECK(listed(1, false, 0, "osoba 3", "x") == SPAM_TRUST && listed(1, false, 0, "osoba 4", "x") == SPAM_SENDER);
    CHECK(spam_cfg_ok(&C, sizeof(C)));
    C.rule[4].text[0] = 'x';
    memset(C.rule[4].text, 'x', sizeof(C.rule[4].text));
    CHECK(!spam_cfg_ok(&C, sizeof(C)));                           // a text without an end
}

// A blocked device with a new number is found by its MAC address.
static void test_follow(void)
{
    const uint8_t mac[6] = {1, 2, 3, 4, 5, 6}, other[6] = {1, 2, 3, 4, 5, 7}, none[6] = {0};
    spam_defaults(&C);
    put(SPAM_BLOCK, 0, 100, "Zły");
    CHECK(!spam_follow(&C, 0, 100, none, "Zły"));
    CHECK(spam_follow(&C, 0, 100, mac, "Zły") && !spam_follow(&C, 0, 100, other, "Zły"));
    CHECK(memcmp(C.rule[0].mac, mac, 6) == 0);
    CHECK(!spam_follow(&C, 0, 200, other, "Ktoś") && !spam_follow(&C, 1, 200, mac, "Ktoś"));
    CHECK(spam_follow(&C, 0, 200, mac, "Nowy") && C.count == 2 && C.rule[1].id == 200 && strcmp(C.rule[1].text, "Nowy") == 0);
    CHECK(listed(0, false, 200, "?", "x") == SPAM_SENDER && !spam_follow(&C, 0, 200, mac, "Nowy"));
    put(SPAM_ALLOW, 0, 100, "");
    put(SPAM_ALLOW, 0, 200, "");
    CHECK(C.count == 2 && strcmp(C.rule[0].text, "Zły") == 0 && !spam_follow(&C, 0, 300, mac, "x"));
}

static const char *const TOWNS[] = {"Riverton", "Lakeside", "Hill", "Old Harbour", "Greenfield-on-Sea"};
static uint32_t T;

// A device that has been listening for two days, with ten people who write now and then.
static void quiet_days(void)
{
    spam_reset(&S);
    spam_defaults(&C);
    C.on = 1;
    uid = 0;
    T = 1000000;
    char who[16];
    char text[64];
    for (int i = 0; i < 200; i++, T += 900) {
        snprintf(who, sizeof(who), "Osoba %c", 'A' + i % 10);
        snprintf(text, sizeof(text), i % 3 ? "Dzien dobry wszystkim" : "Antena %d na dachu, odbior %d", i, i * 7);
        CHECK(say(T, i % 2 ? 0 : 1000 + (uint32_t)i % 10, who, text) == 0);
    }
}

static void test_attack(int kind)
{
    for (int level = 0; level < 3; level++) {
        quiet_days();
        C.level = (uint8_t)level;
        const uint32_t from = uid + 1;
        int wrong = 0;
        for (int i = 0; i < 100; i++, T += 15) {
            char who[34];
            char text[80];
            snprintf(who, sizeof(who), kind == 0 ? "SOME-NODE-%02d" : "x%c%c%c%c", kind == 0 ? i % 30 : 'a' + i * 7 % 26, 'a' + i * 5 % 26, 'a' + i / 26, 'a' + i % 26);
            if (kind == 2) {                        // words that have nothing in common
                for (int k = 0; k < 30; k++) {
                    text[k] = (char)(k % 6 == 5 ? ' ' : 'a' + rand() % 26);
                }
                text[30] = '\0';
            } else {
                snprintf(text, sizeof(text), "%s: %d.%d C, breeze %d m/s", TOWNS[i % 5], i % 40 - 20, i % 10, i * 3);
            }
            say(T, 0, who, text);
            if (i % 10 == 5) {                      // people go on talking
                snprintf(who, sizeof(who), "Osoba %c", 'B' + i / 10 % 5 * 2);
                wrong += say(T + 5, 0, who, "Co tu sie dzieje?") != 0;
            }
        }
        const int n = hidden(from);
        if (n < 95 || wrong != 0) {
            printf("attack %d, level %d: %d of 100 hidden, %d of 10 others\n", kind, level, n, wrong);
            s_bad++;
        }
        // Off: the marks stay, but hide nothing. One reason less: the others still count.
        C.on = 0;
        CHECK(hidden(from) == 0);
        C.on = 1;
        // Quiet again: a new face is welcome after the attack.
        T += 2 * SPAM_WINDOW_S;
        CHECK(say(T, 0, "Nowa Osoba", "Hej, jestem tu nowa") == 0);
    }
}

static void test_flood(void)
{
    quiet_days();
    const uint32_t from = uid + 1;
    char text[64];
    for (int i = 0; i < 40; i++) {
        snprintf(text, sizeof(text), "%c%c%c odpowiedz bota %c%c", 'a' + i % 26, 'a' + i * 7 % 26, 'a' + i * 3 % 26, 'z' - i % 26, 'a' + i / 3);
        say(T += 10, 0, "Osoba B", text);
    }
    CHECK(hidden(from) >= 30);
    CHECK(say(T += 1, 0, "Osoba D", "Ale gada") == 0);
    CHECK(say(T += 2 * SPAM_WINDOW_S, 0, "Osoba B", "Juz dobrze") == 0);
}

// What must not be taken for spam.
static void test_people(void)
{
    quiet_days();
    char who[16];
    // Ten people say good morning at once: all known, so the same words are fine.
    for (int i = 0; i < 10; i++) {
        snprintf(who, sizeof(who), "Osoba %c", 'A' + i);
        CHECK(say(T += 20, i % 2 ? 0 : 1000 + (uint32_t)i, who, "Dzien dobry wszystkim") == 0);
    }
    // Two newcomers in a lively talk.
    static const char *const talk[] = {"proba z nowa antena", "slychac cie dobrze", "super, a skad piszesz?", "z doliny, a ty?", "Zalesie, 3h", "to calkiem ladnie",
                                       "no, dach robi swoje", "jaki masz maszt?", "6 metrow, stary po CB", "zazdroszcze", "dobra, uciekam", "pa, 73"};
    for (int i = 0; i < 12; i++) {
        CHECK(say(T += 40, 0, i % 2 ? "Nowy B" : "Nowy A", talk[i]) == 0);
    }
    // Short answers are alike by nature.
    T += 3000;
    for (int i = 0; i < 5; i++) {
        snprintf(who, sizeof(who), "Gosc %c", 'A' + i);
        CHECK(say(T += 100, 0, who, "5h") == 0);
    }
    // A new device knows nobody: that alone is no attack.
    spam_reset(&S);
    for (int i = 0; i < 40; i++) {
        snprintf(who, sizeof(who), "Ktos %c%c", 'A' + i % 26, 'a' + i / 26);
        char text[40];
        for (int k = 0; k < 24; k++) {
            text[k] = (char)('a' + rand() % 26);
        }
        text[24] = '\0';
        CHECK(say(T += 30, 0, who, text) == 0);
    }
}

static void test_clock(void)
{
    quiet_days();
    CHECK(say(T, 0, "Osoba B", "x") == 0);
    CHECK(say(5, 0, "Osoba B", "x") == 0);                  // the clock went back by years
    CHECK(say(4000000000u, 0, "Osoba B", "x") == 0);
    CHECK(say(6, 0, "", "") == 0);
}

static void test_noise(void)
{
    srand(5);
    spam_reset(&S);
    spam_defaults(&C);
    C.on = 1;
    uid = 0;
    char who[35];
    char text[240];
    uint32_t t = 1;
    for (int i = 0; i < 3900; i++) {
        const int a = rand() % (int)sizeof(who), b = rand() % (int)sizeof(text);
        for (int k = 0; k < (int)sizeof(who); k++) {
            who[k] = (char)(1 + rand() % 255);
        }
        for (int k = 0; k < (int)sizeof(text); k++) {
            text[k] = (char)(rand() % 4 ? '@' + rand() % 30 : 1 + rand() % 255);
        }
        who[a] = text[b] = '\0';
        t += (uint32_t)rand() % 60;
        C.level = (uint8_t)(rand() % 3);
        say(t, rand() % 2 ? (uint32_t)rand() : 0, who, text);
        const spam_rule_t r = rule(1 + rand() % 5, rand() % 2, (uint32_t)rand() % 9, who);
        if (rand() % 3) {
            spam_put(&C, &r);
        } else {
            spam_drop(&C, &r);
        }
        CHECK(spam_cfg_ok(&C, SPAM_CFG_SIZE(C.count)));
        listed(rand() % 2, rand() % 2, (uint32_t)rand() % 9, who, text);
    }
    uint32_t good = 0;
    for (int i = 0; i < SPAM_KNOWN; i++) {
        good += S.known[i].good > 100000;                   // counted below zero
    }
    CHECK(good == 0);
}

int main(void)
{
    test_fold();
    test_list();
    test_follow();
    test_attack(0);
    test_attack(1);
    test_attack(2);
    test_flood();
    test_people();
    test_clock();
    test_noise();
    printf(s_bad ? "spam filter: %d faults\n" : "spam filter: good\n", s_bad);
    return s_bad != 0;
}
