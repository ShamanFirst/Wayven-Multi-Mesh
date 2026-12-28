// Host test of what the phone app is told about nodes: an app that asks now and then, in small parts,
// must always end up with the same list as the device, however nodes come, change and leave.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sync.h"

uint32_t esp_rom_crc32_le(uint32_t c, const uint8_t *b, uint32_t n) { c = ~c; while (n--) { c ^= *b++; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1; } return ~c; }

static mesh_node_t s_list[2][MESH_NODES_MAX];
static int s_n[2];
static uint32_t s_version = 1;
uint32_t mesh_svc_version(void) { return s_version; }
int mesh_svc_nodes(mesh_net_t net, mesh_node_t *out, int max) { assert(max >= s_n[net]); memcpy(out, s_list[net], (size_t)s_n[net] * sizeof(*out)); return s_n[net]; }

// The app: which nodes it has, and which state of each.
typedef struct { uint32_t id, crc; } mine_t;
typedef struct { mine_t a[2][4 * 1024]; int n[2]; uint32_t since; int fulls, asked, told; } app_t;
static uint32_t state(int net, uint32_t id) { for (int i = 0; i < s_n[net]; i++) if (s_list[net][i].id == id) return esp_rom_crc32_le(0, (const uint8_t *)&s_list[net][i], sizeof(mesh_node_t)); return 0; }
static void ask(app_t *p, int part)
{
    sync_node_t out[64]; bool full, more = true; int rounds = 0;
    while (more) {
        const int n = sync_nodes(p->since, out, part, &full, &more);
        assert(n <= part && ++rounds < 5000 && (!more || n == part)); p->asked++; p->told += n;
        if (full) { p->n[0] = p->n[1] = 0; p->fulls++; p->since = 0; }
        for (int i = 0; i < n; i++) {
            const int net = out[i].net; int k = 0; assert(net < 2 && out[i].id != 0 && out[i].ver > p->since && (i == 0 || out[i].ver > out[i - 1].ver));
            while (k < p->n[net] && p->a[net][k].id != out[i].id) k++;
            if (out[i].gone) { if (k < p->n[net]) p->a[net][k] = p->a[net][--p->n[net]]; }
            else { if (k == p->n[net]) { assert(k < 4096); p->n[net]++; } p->a[net][k] = (mine_t){out[i].id, state(net, out[i].id)}; }
        }
        if (n) p->since = out[n - 1].ver;
    }
    for (int net = 0; net < 2; net++) {
        if (p->n[net] != s_n[net]) { printf("net %d: the app has %d, the device %d\n", net, p->n[net], s_n[net]); abort(); }
        for (int k = 0; k < p->n[net]; k++) assert(p->a[net][k].crc == state(net, p->a[net][k].id));
    }
}
static void change(int times)
{
    for (int t = 0; t < times; t++) {
        const int net = rand() & 1, what = rand() % 10; int *n = &s_n[net];
        if (what < 4 || *n == 0) {                          // a new one; a full list drops somebody
            const int at = *n < MESH_NODES_MAX ? (*n)++ : rand() % MESH_NODES_MAX; mesh_node_t x; memset(&x, 0, sizeof(x));
            do x.id = rand() % 7 ? 1 + (uint32_t)rand() : 1 + (uint32_t)rand() % 3000; while (state(net, x.id)); x.packets = 1; s_list[net][at] = x;
        } else if (what < 9) s_list[net][rand() % *n].packets++;
        else { const int at = rand() % *n; s_list[net][at] = s_list[net][--*n]; }
    }
    s_version++;
}
int main(void)
{
    srand(7); static app_t often, seldom, small; bool full, more; sync_node_t one[4];
    assert(sync_nodes(0, one, 4, &full, &more) == 0 && full && !more);          // nobody heard yet
    for (int i = 0; i < 1500; i++) {
        change(1 + rand() % (i % 50 == 0 ? 400 : 6)); ask(&often, 64);
        if (i % 3 == 0) ask(&small, 5);
        if (i % 97 == 0) ask(&seldom, 48);
        if (i % 500 == 499) { memset(&small, 0, sizeof(small)); small.since = 0xF0000000u; ask(&small, 5); assert(small.fulls == 1); }     // from before a restart of the device
    }
    const int told = often.told; const uint32_t since = often.since; ask(&often, 64); assert(often.told == told && often.since == since);   // no news, nothing said
    s_version++; ask(&often, 64); assert(often.told == told);                   // something changed, but no node
    printf("sync: %d questions, %d nodes told, the list anew %d times, ok\n", often.asked, often.told, often.fulls);
    return 0;
}
