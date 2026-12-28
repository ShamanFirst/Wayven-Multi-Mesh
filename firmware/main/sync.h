// What the phone app has not got yet. The app keeps messages and nodes itself and asks only for news,
// so the device neither draws pages nor sends the same thing twice (GET /api/sync, docs/bluetooth.md).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mesh_svc.h"

typedef struct {
    uint32_t ver;               // of the change: counts up, one for each
    uint32_t id;
    uint8_t net;
    bool gone;                  // no longer on the list
} sync_node_t;

// Nodes that changed after `since` (0: all there are), the oldest change first, at most max. *full:
// the list begins anew, since 0 or too long ago to know; *more: ask again from the last one's ver.
int sync_nodes(uint32_t since, sync_node_t *out, int max, bool *full, bool *more);
