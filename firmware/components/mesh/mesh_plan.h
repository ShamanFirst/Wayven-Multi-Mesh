// Which task decodes which of Meshtastic's profiles. Plain C, so the host test can go through every pair
// of profiles and every round of the scan (tests/host/plan_test.c).
//
// Profiles of the same frequency and bandwidth share one channel: its samples are filtered once and
// kept in one ring for all of its decoders.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lr2021.h"

#define PLAN_LANES 2            // Meshtastic's channels received at the same moment
#define PLAN_DECS  5            // and its decoders

// FRONT is on the core of the radio's own task, which needs 40 % of it; SECOND on the one of MeshCore's
// decoder, of Wi-Fi and of the pages.
enum { PLAN_FRONT, PLAN_SECOND };

typedef struct {
    uint32_t freq_hz;
    uint32_t bw_hz;
    uint32_t ring;              // samples it has to keep
    uint8_t task;               // which runs the front end and with it the decoders of that task
} plan_lane_t;

typedef struct {
    lr_lora_cfg_t cfg;
    uint8_t id;                 // the receiver this is for
    uint8_t lane;
    uint8_t task;
    bool coarse;                // lora_rx_cfg_t.coarse
} plan_dec_t;

typedef struct {
    uint8_t lanes;
    uint8_t decs;
    plan_lane_t lane[PLAN_LANES];
    plan_dec_t dec[PLAN_DECS];
} mesh_plan_t;

// Samples of the two rings: the longer one is for the channel that needs more.
#define PLAN_RING_LONG  131072
#define PLAN_RING_SHORT 65536
#define PLAN_LATE 32000         // samples a decoder may be behind that reads the ring of the other task

// The rounds of the scan (mesh_scan.c): profiles received at the same time, a bit for each number of
// mesh_svc_preset(). Measured with Bluetooth on, which leaves less of the fast memory: then LongModerate
// falls behind next to any other profile, and LongFast next to a second channel.
#define MESH_SCAN_ROUND_1 ((1u << 0) | (1u << 1) | (1u << 2))               // ShortFast, ShortSlow, MediumFast
#define MESH_SCAN_ROUND_2 (1u << 4)                                         // LongFast
#define MESH_SCAN_ROUND_3 ((1u << 3) | (1u << 7))                           // MediumSlow, NarrowFast
#define MESH_SCAN_ROUND_4 ((1u << 6) | (1u << 8))                           // LongSlow, NarrowSlow
#define MESH_SCAN_ROUND_5 (1u << 5)                                         // LongModerate

// Makes the plan for n profiles; false when they are more than it can hold.
bool mesh_plan(const lr_lora_cfg_t *cfg, const uint8_t *id, int n, mesh_plan_t *out);
// Samples the ring must have for a decoder of this spreading factor in the same or in the other task.
uint32_t mesh_plan_ring(uint8_t sf, bool other_task);
