// Host test of the message and node store against a simple model: many times round the log, with
// restarts, deleted and read conversations, messages written twice. Build: tests/host/run.sh
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flog.h"
#include "mesh_store.h"
#include "nvs.h"
// One record of NVS that is really kept: the settings of the spam filter.
static uint8_t s_blob[8192]; static size_t s_blob_len;
static int blob_set(const void *d, size_t n) { assert(n <= sizeof(s_blob)); memcpy(s_blob, d, n); s_blob_len = n; return 0; }
static int blob_get(void *d, size_t *n) { if (s_blob_len == 0) return ESP_ERR_NVS_NOT_FOUND; if (d != NULL) { assert(*n >= s_blob_len); memcpy(d, s_blob, s_blob_len); } *n = s_blob_len; return 0; }
#undef nvs_open
#undef nvs_set_blob
#undef nvs_get_blob
#define nvs_open(a, b, c) (*(c) = 1, 0)
#define nvs_set_blob(a, b, c, d) blob_set(c, d)
#define nvs_get_blob(a, b, c, d) blob_get(c, d)
#include "../../firmware/components/mesh/mesh_store.c"     // whole, to start it again like after a restart
#define MSGS (64 * 4096)
#define NODES (64 * 4096)
static uint8_t s_m[MSGS], s_n[NODES];
static esp_partition_t s_pm = {.size = MSGS}, s_pn = {.size = NODES};
static uint8_t *mem(const esp_partition_t *p) { return p == &s_pm ? s_m : s_n; }
const esp_partition_t *esp_partition_find_first(int t, int s, const char *l) { return strcmp(l, "msgs") == 0 ? &s_pm : &s_pn; }
int esp_partition_mmap(const esp_partition_t *p, size_t o, size_t n, int m, const void **out, esp_partition_mmap_handle_t *h) { *out = mem(p); return 0; }
int esp_partition_write(const esp_partition_t *p, size_t at, const void *d, size_t n) { for (size_t i = 0; i < n; i++) mem(p)[at + i] &= ((const uint8_t *)d)[i]; return 0; }
int esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t n) { memset(mem(p) + at, 0xFF, n); return 0; }
uint32_t esp_rom_crc32_le(uint32_t c, const uint8_t *b, uint32_t n) { static uint32_t t[256]; if (!t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v & 1 ? v >> 1 ^ 0xEDB88320u : v >> 1; t[i] = v; } c = ~c; while (n--) c = t[(c ^ *b++) & 255] ^ c >> 8; return ~c; }

size_t mesh_text_cut(const char *s, size_t max) { const size_t n = strlen(s); return n < max ? n : max; }       // the test writes plain letters only

#define TOP 40000
typedef struct { mesh_msg_t m; bool gone; uint8_t found; } model_t;
static model_t *s_model[2]; static uint32_t s_last[2], s_read[2][8];
static mesh_node_t s_now[2 * MESH_NODES_MAX], s_load[2 * MESH_NODES_MAX];
static bool direct_of(int c) { return c < 5; }
// Conversation 7 is channel 6 once more, heard with Meshtastic's second profile.
static int chan_of(int c) { return c == 7 ? 6 : c; }
static uint8_t flags_of(int c) { return c == 7 ? MESH_MSG_PRESET_BITS(4) | MESH_MSG_SECOND : 0; }
static uint32_t key_of(int c) { return direct_of(c) ? 0x1000u + (uint32_t)c : mesh_store_chan_key((uint8_t)(chan_of(c) * 9), c == 5 ? "Public" : "#test", flags_of(c)); }
static void make(mesh_msg_t *m, uint32_t uid, int c)
{
    memset(m, 0, sizeof(*m)); m->uid = uid; m->time = 1700000000 + uid; m->direct = direct_of(c); m->hops = 3; m->snr = -5; m->rssi = -99;
    if (m->direct) m->peer = key_of(c); else { m->chan = (uint8_t)(chan_of(c) * 9); m->flags = flags_of(c); strcpy(m->chan_name, c == 5 ? "Public" : "#test"); }
    m->status = uid % 4 == 0 ? MESH_ST_SENT : MESH_ST_RECEIVED; snprintf(m->who, sizeof(m->who), "n%u", uid % 50); snprintf(m->text, sizeof(m->text), "wiadomosc %u %.*s", uid, (int)(uid * 7 % 180), "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghij");
}
// The spam filter as the test knows it: names of a MeshCore channel, nodes, and a word, each blocked or not.
static struct { bool on, name, node, word, trust; uint8_t find; } s_f = {.find = SPAM_AUTO};
static bool model_hidden(int net, const model_t *x)
{
    if (x->m.status != MESH_ST_RECEIVED) return false;
    const uint32_t n = x->m.uid % 50; const bool chan = !x->m.direct;
    if ((s_f.name && net == 1 && chan && n == 7) || (s_f.node && net == 0 && x->m.direct && x->m.peer == 0x1002)) return true;
    if (s_f.trust && net == 1 && chan && n == 8) return false;
    return (s_f.word && chan && strstr(x->m.text, "sc 3") != NULL) || (s_f.on && (x->found & s_f.find));
}
static void filter(void)
{
    static spam_cfg_t c; const int r = rand(); s_f.on = r & 1; s_f.name = r & 2; s_f.node = r & 4; s_f.word = r & 8; s_f.trust = r & 16; s_f.find = r & 32 ? SPAM_AUTO : SPAM_ALIKE | SPAM_WAVE;
    spam_defaults(&c); c.on = s_f.on; c.find = s_f.find; spam_rule_t a = {.kind = SPAM_BLOCK, .net = 1, .text = "N7"}, b = {.kind = SPAM_BLOCK, .id = 0x1002}, d = {.kind = SPAM_BLOCK_WORD, .text = "\u015bc 3"}, e = {.kind = SPAM_ALLOW, .net = 1, .text = "n8"};
    if (s_f.name) assert(spam_put(&c, &a) == SPAM_PUT); if (s_f.node) assert(spam_put(&c, &b) == SPAM_PUT); if (s_f.word) assert(spam_put(&c, &d) == SPAM_PUT); if (s_f.trust) assert(spam_put(&c, &e) == SPAM_PUT);
    const uint32_t was = mesh_store_spam_crc(); assert(mesh_store_spam_set(&c)); mesh_store_spam_get(&c); assert(c.on == s_f.on && (mesh_store_spam_crc() != was || c.count == s_list->cfg.count));
}
static void check(void)
{
    static uint32_t uids[10000]; int total = 0;
    for (int net = 0; net < 2; net++) {
        assert(mesh_store_last_uid(net) == s_last[net]);
        uint32_t oldest = UINT32_MAX;
        for (int c = 0; c < 8; c++) { const int n = mesh_store_page(net, direct_of(c), key_of(c), 0, uids, 10000); if (n && uids[n - 1] < oldest) oldest = uids[n - 1]; }
        mesh_conv_t conv[20]; const int nc = mesh_store_convs(net, conv, 20);
        for (int c = 0; c < 8; c++) {
            const int n = mesh_store_page(net, direct_of(c), key_of(c), 0, uids, 10000); int k = 0, unread = 0; uint32_t shown = 0;
            for (uint32_t u = s_last[net]; u >= oldest && u > 0; u--) {
                model_t *x = &s_model[net][u]; if (x->gone || (x->m.direct ? x->m.peer != key_of(c) || !direct_of(c) : direct_of(c) || mesh_store_conv(&x->m) != key_of(c))) continue;
                // Near the end that is being erased a message may be gone already; everywhere else none is missing.
                if (k < n && uids[k] == u) { mesh_msg_t m; assert(mesh_store_msg(net, u, &m)); assert(!strcmp(m.text, x->m.text) && !strcmp(m.who, x->m.who) && m.status == x->m.status && m.time == x->m.time && m.direct == x->m.direct && m.flags == x->m.flags); k++; const bool hid = model_hidden(net, x); if ((m.marks & SPAM_AUTO) != x->found || mesh_store_hides(m.marks) != hid) { printf("net %d message %u marks %d found %d hidden %d\n", net, u, m.marks, x->found, hid); abort(); } unread += x->m.status == MESH_ST_RECEIVED && u > s_read[net][c] && !hid; shown = shown == 0 && !hid ? u : shown; }
                else if (u > oldest + 60) { printf("net %d conv %d: %u missing, oldest %u newest %u\n", net, c, u, oldest, s_last[net]); abort(); }
            }
            assert(k == n); total += n;
            for (int i = 0; i < nc; i++) if (conv[i].direct == direct_of(c) && conv[i].key == key_of(c)) { if (conv[i].count != n || conv[i].unread != unread) { printf("net %d conv %d count %d/%d unread %d/%d\n", net, c, conv[i].count, n, conv[i].unread, unread); abort(); } if (conv[i].show_uid != shown && (mesh_store_msg(net, conv[i].show_uid, &(mesh_msg_t){0}) || shown > conv[i].show_uid)) { printf("net %d conv %d shown %u/%u\n", net, c, conv[i].show_uid, shown); abort(); } }
        }
    }
    mesh_store_stat_t st; mesh_store_stat(&st); if (st.messages != total) { printf("in all %d, by conversation %d, newest %u %u\n", st.messages, total, s_last[0], s_last[1]); abort(); }
}
// Phones keep messages for good. One asks often, one so seldom that the log goes round more than once meanwhile.
// Whatever a phone ever got must still be there, unless the owner deleted it: then it must be gone.
typedef struct { uint8_t *has[2], *got[2], *found[2]; uint32_t top[2], since; long lost, news, spam; bool often; } phone_t;
static void phone_sync(phone_t *p)
{
    static mesh_gone_t gone[2 * MESH_GONE_SECTOR]; mesh_msg_t m; bool more = true;
    for (int net = 0; net < 2; net++) { for (uint32_t u = p->top[net] + 1; u <= s_last[net]; u++) { if (mesh_store_msg(net, u, &m)) p->has[net][u] = p->got[net][u] = 1; else p->lost++; } p->top[net] = s_last[net]; }
    while (more) { const int n = mesh_store_gone(&p->since, gone, 2 * MESH_GONE_SECTOR, &more); p->news += n; for (int i = 0; i < n; i++) { const mesh_gone_t *g = &gone[i]; if (g->spam) { p->found[g->net][g->uid] = g->found; p->spam++; p->news--; continue; }
        if (!g->conv) { if (g->uid <= p->top[g->net]) p->has[g->net][g->uid] = 0; continue; }
        for (uint32_t u = 1; u <= g->uid; u++) { const mesh_msg_t *x = &s_model[g->net][u].m; if (x->direct == g->direct && mesh_store_conv(x) == g->key) p->has[g->net][u] = 0; } } }
    for (int net = 0; net < 2; net++) for (uint32_t u = 1; u <= p->top[net]; u++) if (p->has[net][u] != (p->got[net][u] && !s_model[net][u].gone)) { printf("phone: net %d message %u of %u: %s\n", net, u, p->top[net], p->has[net][u] ? "deleted, but still there" : "lost, though nobody deleted it"); abort(); }
    for (int net = 0; net < 2; net++) for (uint32_t u = 1; u <= p->top[net]; u++) if (p->has[net][u] && p->found[net][u] != s_model[net][u].found && (p->often || mesh_store_msg(net, u, &m))) { printf("phone: net %d message %u of %u: found %d, not %d\n", net, u, p->top[net], p->found[net][u], s_model[net][u].found); abort(); }
}
static void restart(void) { free(s_list); free(s_index); free(s_convs); free(s_node_pos); s_done = false; assert(mesh_store_init()); }

int main(void)
{
    phone_t often = {.often = true}, seldom = {0};
    for (int i = 0; i < 2; i++) { often.has[i] = calloc(TOP, 1); often.got[i] = calloc(TOP, 1); seldom.has[i] = calloc(TOP, 1); seldom.got[i] = calloc(TOP, 1); often.found[i] = calloc(TOP, 1); seldom.found[i] = calloc(TOP, 1); }
    srand(5); memset(s_m, 0xFF, MSGS); memset(s_n, 0xFF, NODES);
    for (int i = 0; i < 2; i++) s_model[i] = calloc(TOP, sizeof(model_t));
    assert(key_of(6) != key_of(7) && (key_of(6) & 255) == (key_of(7) & 255));
    // The key of a channel as older versions made it: the stored conversations are found again.
    assert(mesh_store_chan_key(8, "LongFast", 0) == mesh_store_chan_key(8, "LongFast", MESH_MSG_PRESET_BITS(4)));
    assert(mesh_store_init()); mesh_store_nodes_load(s_now); int starts = 0; long puts = 0;
    for (int step = 0; step < 30000; step++) {
        const int net = rand() % 2, r = rand() % 1000, c = rand() % 8;
        if (r < 900) { const uint32_t u = ++s_last[net]; model_t *x = &s_model[net][u]; make(&x->m, u, c); if (!x->m.direct && x->m.status == MESH_ST_RECEIVED && rand() % 6 == 0) x->m.marks = x->found = (uint8_t)(1 + rand() % 15); assert(mesh_store_put(net, &x->m)); puts++; }
        else if (r < 950 && s_last[net] > 30) { const uint32_t u = s_last[net] - (uint32_t)(rand() % 30); model_t *x = &s_model[net][u]; if (x->m.status != MESH_ST_RECEIVED && !x->gone) { x->m.status = MESH_ST_DELIVERED; mesh_store_put(net, &x->m); } }
        else if (r < 970) { mesh_conv_t conv[20]; const int n = mesh_store_convs(net, conv, 20); assert(mesh_store_read_mark(net, direct_of(c), key_of(c))); for (int i = 0; i < n; i++) if (conv[i].direct == direct_of(c) && conv[i].key == key_of(c) && conv[i].unread) s_read[net][c] = conv[i].last_uid; }
        else if (r < 972) { mesh_store_delete_conv(net, direct_of(c), key_of(c), 0); for (uint32_t u = 1; u <= s_last[net]; u++) { model_t *x = &s_model[net][u]; if (x->m.direct == direct_of(c) && mesh_store_conv(&x->m) == key_of(c)) x->gone = true; } }
        else if (r < 985 && s_last[net] > 100) { const uint32_t u = s_last[net] - (uint32_t)(rand() % 100); if (!s_model[net][u].gone && mesh_store_delete_msg(net, u)) s_model[net][u].gone = true; }
        else if (r < 986 && s_last[net] > 100) filter();
        else if (r < 987) { starts++; restart(); mesh_store_nodes_load(s_load); assert(!memcmp(s_load, s_now, sizeof(s_now))); check(); }
        // The filter thinks again about a message that came in a while ago.
        if (rand() % 25 == 0 && s_last[net] > 100) { const uint32_t u = s_last[net] - (uint32_t)(rand() % 90); model_t *x = &s_model[net][u]; if (!x->gone && !x->m.direct && x->m.status == MESH_ST_RECEIVED) { const uint8_t f = (uint8_t)(rand() % 16); assert(mesh_store_mark(net, u, f)); x->found = f; } }
        const int p = rand() % (2 * MESH_NODES_MAX); mesh_node_t *n = &s_now[p];
        if (rand() % 30 == 0) memset(n, 0, sizeof(*n)); else { memset(n, 0, sizeof(*n)); n->id = (uint32_t)rand() | 1; snprintf(n->name, sizeof(n->name), "wezel %d", step); n->heard = (uint32_t)step; }
        assert(mesh_store_node_put(p, n));
        mesh_store_prepare(s_now);
        if (step % 500 == 0) check();
        if (rand() % 20 == 0) phone_sync(&often);
        if (step % 7000 == 6999) phone_sync(&seldom);
    }
    check(); phone_sync(&often); phone_sync(&seldom);
    // Who was hidden: the numbers fit, the newest comes first, and a short list drops only the rest.
    filter(); s_f.on = true; { static spam_cfg_t c; mesh_store_spam_get(&c); c.on = 1; assert(mesh_store_spam_set(&c)); }
    { static mesh_caught_t g[200]; int all = 0, sum = 0, few; const int n = mesh_store_caught(g, 200, &all); mesh_msg_t x; uint32_t at = 0; mesh_net_t w; int want = 0, seen_all = 0; uint32_t before[2] = {0};
      while (mesh_store_next(&at, &w, &x)) { seen_all++; assert(x.uid > before[w]); before[w] = x.uid; want += mesh_store_hides(x.marks); }
      for (int i = 0; i < n; i++) { sum += g[i].count; assert(g[i].count > 0 && g[i].marks != 0 && mesh_store_msg(g[i].net, g[i].uid, &x) && !strcmp(x.who, g[i].who) && mesh_store_hides(x.marks)); }
      mesh_store_stat_t t; mesh_store_stat(&t); assert(n > 20 && n < 200 && sum == all && all == want && seen_all == t.messages && mesh_store_caught(g, 3, &few) == 3 && few == all); }
    assert(!mesh_store_mark(0, s_last[0] + 5, 1));
    // Settings that were cut short hide nothing and do not stop the start.
    s_blob_len = 5; restart(); spam_cfg_t *d = malloc(sizeof(*d)); mesh_store_spam_get(d); assert(!d->on && d->count == 0); free(d);
    // What came in after the owner looked stays, also when the conversation goes.
    const uint32_t seen = s_last[0]; mesh_msg_t m; make(&m, ++s_last[0], 1); assert(mesh_store_put(0, &m)); assert(mesh_store_delete_conv(0, true, key_of(1), seen)); assert(mesh_store_msg(0, s_last[0], &m)); assert(mesh_store_page(0, true, key_of(1), 0, (uint32_t[4]){0}, 4) == 1);
    assert(!mesh_store_delete_msg(0, s_last[0] + 1) && !mesh_store_delete_msg(0, 0));
    mesh_store_stat_t st; mesh_store_stat(&st);
    printf("store: ok, %ld messages, %d restarts, %u erases; phones: %ld and %ld deletions and %ld and %ld findings told, %ld messages gone before the second asked, none lost or left over\n", puts, starts, (unsigned)st.erases, often.news, seldom.news, often.spam, seldom.spam, seldom.lost); return 0;
}
