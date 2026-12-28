// Which of Meshtastic's profiles are used around here: for a while the receivers listen to all of them in
// turns, several at a time, and count what they hear. Nothing is sent, and MeshCore is received all along.
// The owner's own profiles have their turns too; between them their messages may be missed.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lora_phy.h"
#include "mesh_svc.h"

#define MESH_SCAN_ROWS  (MESH_PRESETS + 1)      // the last one is MeshCore
#define MESH_SCAN_NODES 64                      // most senders told apart per profile

typedef struct {
    uint32_t listened_s;
    uint32_t packets;           // with a good checksum
    uint32_t bad;
    uint32_t air_ms;            // of both
    uint32_t open;              // packets on the profile's public channel, which everybody can read
    uint16_t nodes;             // different senders (not told for MeshCore)
    uint16_t direct;            // of those, heard without a relay
    uint8_t chans;              // other channels
    int8_t snr;                 // of the strongest packet
    int16_t rssi;
    int32_t last_s;             // seconds since the latest packet, -1 none yet
    bool now;                   // listened to at the moment
} mesh_scan_row_t;

typedef struct {
    bool on;
    bool held;                  // interrupted: the owner is writing
    uint32_t run_s;             // since the start, or how long it ran
    uint32_t left_s;
    mesh_scan_row_t row[MESH_SCAN_ROWS];
} mesh_scan_t;

bool mesh_scan_init(void);
// Forgets the last scan and begins one of so many minutes; 0 ends it. The results stay until the next one.
void mesh_scan_start(int minutes);
bool mesh_scan_on(void);
void mesh_scan_get(mesh_scan_t *out);
// The owner's profiles come back for a while: a message goes out and wants its answer.
void mesh_scan_hold(void);

// From the service's task: at least twice a second, and for every packet.
void mesh_scan_tick(void);
void mesh_scan_packet(const lr_lora_cfg_t *cfg, const lora_packet_t *p, float rssi, uint32_t air_ms);
