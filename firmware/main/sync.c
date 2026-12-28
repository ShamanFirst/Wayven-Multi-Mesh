#include "sync.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// A fingerprint of every node, compared with the lists when somebody asks: the lists themselves need
// not know about it. Open addressing; a node that left keeps its place until the table is made anew.
#define SLOTS 1024                      // more than twice MESH_NODES_MAX, a power of two
#define ROOM  (SLOTS * 3 / 4 - MESH_NODES_MAX / 2)

typedef struct {
    uint32_t id;                        // 0: free
    uint32_t crc;
    uint32_t ver;
    uint16_t pass;                      // the comparison that saw it last
    bool gone;
} seen_t;

static seen_t *s_seen[MESH_NETS];
static int s_used[MESH_NETS];
static uint32_t s_ver;                  // newest change
static uint32_t s_floor;                // what left up to it is forgotten
static uint32_t s_at;                   // mesh_svc_version() of the last comparison
static uint16_t s_pass;

static seen_t *place(mesh_net_t net, uint32_t id)
{
    uint32_t i = (id * 2654435761u) >> 22;
    while (s_seen[net][i].id != 0 && s_seen[net][i].id != id) {
        i = (i + 1) % SLOTS;
    }
    return &s_seen[net][i];
}

static void compare(mesh_net_t net, mesh_node_t *list)
{
    const int n = mesh_svc_nodes(net, list, MESH_NODES_MAX);
    s_pass++;
    for (int i = 0; i < n; i++) {
        seen_t *e = place(net, list[i].id);
        const uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)&list[i], sizeof(list[i]));
        if (e->id == 0) {
            e->id = list[i].id;
            s_used[net]++;
        }
        if (e->ver == 0 || e->gone || e->crc != crc) {
            e->crc = crc;
            e->ver = ++s_ver;
            e->gone = false;
        }
        e->pass = s_pass;
    }
    for (int i = 0; i < SLOTS; i++) {
        seen_t *e = &s_seen[net][i];
        if (e->id != 0 && !e->gone && e->pass != s_pass) {
            e->gone = true;
            e->ver = ++s_ver;
        }
    }
}

static int by_ver(const void *a, const void *b)
{
    const uint32_t x = ((const sync_node_t *)a)->ver;
    const uint32_t y = ((const sync_node_t *)b)->ver;
    return x < y ? -1 : x > y;
}

static bool refresh(void)
{
    const uint32_t now = mesh_svc_version();
    if (s_seen[0] == NULL) {
        s_seen[0] = heap_caps_calloc(MESH_NETS * SLOTS, sizeof(seen_t), MALLOC_CAP_SPIRAM);
        if (s_seen[0] == NULL) {
            return false;
        }
        s_seen[1] = s_seen[0] + SLOTS;
    } else if (now == s_at) {
        return true;
    }
    mesh_node_t *list = heap_caps_malloc(MESH_NODES_MAX * sizeof(*list), MALLOC_CAP_SPIRAM);
    if (list == NULL) {
        return false;
    }
    s_at = now;
    // Room for all that may come now. Both networks begin anew together: nodes of the other one would
    // stay below the floor, and an app that reads the list in parts would start over again and again.
    if (s_used[0] > ROOM || s_used[1] > ROOM) {
        memset(s_seen[0], 0, MESH_NETS * SLOTS * sizeof(seen_t));
        memset(s_used, 0, sizeof(s_used));
        s_floor = s_ver;
    }
    for (int net = 0; net < MESH_NETS; net++) {
        compare((mesh_net_t)net, list);
    }
    free(list);
    return true;
}

int sync_nodes(uint32_t since, sync_node_t *out, int max, bool *full, bool *more)
{
    static StaticSemaphore_t buf;
    static SemaphoreHandle_t lock;
    static portMUX_TYPE once = portMUX_INITIALIZER_UNLOCKED;
    taskENTER_CRITICAL(&once);
    if (lock == NULL) {
        lock = xSemaphoreCreateMutexStatic(&buf);
    }
    taskEXIT_CRITICAL(&once);
    *full = false;
    *more = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    int n = 0;
    sync_node_t *all = NULL;
    if (refresh()) {
        if (since <= s_floor || since > s_ver) {
            since = 0;
            *full = true;
        }
        if (since != s_ver) {
            all = heap_caps_malloc(MESH_NETS * SLOTS * sizeof(*all), MALLOC_CAP_SPIRAM);
        }
        for (int i = 0; all != NULL && i < MESH_NETS * SLOTS; i++) {
            const seen_t *e = &s_seen[0][i];
            if (e->id != 0 && e->ver > since && !(*full && e->gone)) {
                all[n++] = (sync_node_t){.ver = e->ver, .id = e->id, .net = (uint8_t)(i / SLOTS), .gone = e->gone};
            }
        }
    }
    xSemaphoreGive(lock);
    if (n > 0) {
        qsort(all, (size_t)n, sizeof(*all), by_ver);
        *more = n > max;
        n = n > max ? max : n;
        memcpy(out, all, (size_t)n * sizeof(*out));
    }
    free(all);
    return n;
}
