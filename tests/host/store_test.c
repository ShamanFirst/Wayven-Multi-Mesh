// Host test of the message and node store against a simple model: many times round the log, with
// restarts, deleted and read conversations, messages written twice. Build: tests/host/run.sh
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flog.h"
#include "mesh_store.h"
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

#define TOP 40000
typedef struct { mesh_msg_t m; bool gone; } model_t;
static model_t *s_model[2]; static uint32_t s_uid[2], s_read[2][8];
static mesh_node_t s_nodes[2 * MESH_NODES_MAX], s_load[2 * MESH_NODES_MAX];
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
static void check(void)
{
    static uint32_t uids[10000]; int total = 0;
    for (int net = 0; net < 2; net++) {
        assert(mesh_store_last_uid(net) == s_uid[net]);
        uint32_t oldest = UINT32_MAX;
        for (int c = 0; c < 8; c++) { const int n = mesh_store_page(net, direct_of(c), key_of(c), 0, uids, 10000); if (n && uids[n - 1] < oldest) oldest = uids[n - 1]; }
        mesh_conv_t conv[20]; const int nc = mesh_store_convs(net, conv, 20);
        for (int c = 0; c < 8; c++) {
            const int n = mesh_store_page(net, direct_of(c), key_of(c), 0, uids, 10000); int k = 0, unread = 0;
            for (uint32_t u = s_uid[net]; u >= oldest && u > 0; u--) {
                model_t *x = &s_model[net][u]; if (x->gone || (x->m.direct ? x->m.peer != key_of(c) || !direct_of(c) : direct_of(c) || mesh_store_conv(&x->m) != key_of(c))) continue;
                // Near the end that is being erased a message may be gone already; everywhere else none is missing.
                if (k < n && uids[k] == u) { mesh_msg_t m; assert(mesh_store_msg(net, u, &m)); assert(!strcmp(m.text, x->m.text) && !strcmp(m.who, x->m.who) && m.status == x->m.status && m.time == x->m.time && m.direct == x->m.direct && m.flags == x->m.flags); k++; unread += x->m.status == MESH_ST_RECEIVED && u > s_read[net][c]; }
                else if (u > oldest + 60) { printf("net %d conv %d: %u missing, oldest %u newest %u\n", net, c, u, oldest, s_uid[net]); abort(); }
            }
            assert(k == n); total += n;
            for (int i = 0; i < nc; i++) if (conv[i].direct == direct_of(c) && conv[i].key == key_of(c)) { if (conv[i].count != n || conv[i].unread != unread) { printf("net %d conv %d count %d/%d unread %d/%d\n", net, c, conv[i].count, n, conv[i].unread, unread); abort(); } }
        }
    }
    mesh_store_stat_t st; mesh_store_stat(&st); if (st.messages != total) { printf("in all %d, by conversation %d, newest %u %u\n", st.messages, total, s_uid[0], s_uid[1]); abort(); }
}
int main(void)
{
    srand(5); memset(s_m, 0xFF, MSGS); memset(s_n, 0xFF, NODES);
    for (int i = 0; i < 2; i++) s_model[i] = calloc(TOP, sizeof(model_t));
    assert(key_of(6) != key_of(7) && (key_of(6) & 255) == (key_of(7) & 255));
    // The key of a channel as older versions made it: the stored conversations are found again.
    assert(mesh_store_chan_key(8, "LongFast", 0) == mesh_store_chan_key(8, "LongFast", MESH_MSG_PRESET_BITS(4)));
    assert(mesh_store_init()); mesh_store_nodes_load(s_nodes); int starts = 0; long puts = 0;
    for (int step = 0; step < 30000; step++) {
        const int net = rand() % 2, r = rand() % 1000, c = rand() % 8;
        if (r < 900) { const uint32_t u = ++s_uid[net]; model_t *x = &s_model[net][u]; make(&x->m, u, c); assert(mesh_store_put(net, &x->m)); puts++; }
        else if (r < 950 && s_uid[net] > 30) { const uint32_t u = s_uid[net] - (uint32_t)(rand() % 30); model_t *x = &s_model[net][u]; if (x->m.status != MESH_ST_RECEIVED && !x->gone) { x->m.status = MESH_ST_DELIVERED; mesh_store_put(net, &x->m); } }
        else if (r < 970) { mesh_conv_t conv[20]; const int n = mesh_store_convs(net, conv, 20); assert(mesh_store_read_mark(net, direct_of(c), key_of(c))); for (int i = 0; i < n; i++) if (conv[i].direct == direct_of(c) && conv[i].key == key_of(c) && conv[i].unread) s_read[net][c] = conv[i].last_uid; }
        else if (r < 972) { mesh_store_delete_conv(net, direct_of(c), key_of(c)); for (uint32_t u = 1; u <= s_uid[net]; u++) { model_t *x = &s_model[net][u]; if (x->m.direct == direct_of(c) && mesh_store_conv(&x->m) == key_of(c)) x->gone = true; } }
        else if (r < 985 && s_uid[net] > 100) { const uint32_t u = s_uid[net] - (uint32_t)(rand() % 100); if (!s_model[net][u].gone && mesh_store_delete_msg(net, u)) s_model[net][u].gone = true; }
        else if (r < 987) { starts++; assert(mesh_store_init()); mesh_store_nodes_load(s_load); assert(!memcmp(s_load, s_nodes, sizeof(s_nodes))); check(); }
        const int p = rand() % (2 * MESH_NODES_MAX); mesh_node_t *n = &s_nodes[p];
        if (rand() % 30 == 0) memset(n, 0, sizeof(*n)); else { memset(n, 0, sizeof(*n)); n->id = (uint32_t)rand() | 1; snprintf(n->name, sizeof(n->name), "wezel %d", step); n->heard = (uint32_t)step; }
        assert(mesh_store_node_put(p, n));
        mesh_store_prepare(s_nodes);
        if (step % 500 == 0) check();
    }
    check(); printf("store: ok, %ld messages, %d restarts, %u erases\n", puts, starts, 0); return 0;
}
