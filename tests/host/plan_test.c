// Host test of mesh_plan.c: every profile alone, every pair in both orders and the rounds of the scan.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lora_phy.h"
#include "mesh_plan.h"

// As in mesh_svc.c (s_presets, with the frequencies its names give) and mesh_scan.h.
static const struct { int sf; uint32_t bw, freq; } P[9] = {
    {7, 250000, 869525000}, {8, 250000, 869525000}, {9, 250000, 869525000}, {10, 250000, 869525000}, {11, 250000, 869525000},
    {11, 125000, 869587500}, {12, 125000, 869462500}, {7, 62500, 869441650}, {8, 62500, 869441650}};
static const unsigned ROUNDS[5] = {MESH_SCAN_ROUND_1, MESH_SCAN_ROUND_2, MESH_SCAN_ROUND_3, MESH_SCAN_ROUND_4, MESH_SCAN_ROUND_5};

// Percent of a core, as measured on the board with quiet decoders (2026-12-24), rounded up.
static int lane_cost(uint32_t bw) { return bw == 250000 ? 16 : bw == 125000 ? 16 : 14; }
static int dec_cost(int sf, uint32_t bw, bool coarse)
{
    static const int wide[] = {12, 13, 14, 20, 32};
    if (coarse && sf == 11) {
        return bw == 250000 ? 18 : 8;
    }
    return bw == 250000 ? wide[sf - 7] : bw == 125000 ? (sf == 11 ? 12 : 16) : 4;
}

static int s_worst[2];
static unsigned s_rings[PLAN_LANES];    // the longest ones, sorted within a plan

static void fail(const char *why, int k, int n)
{
    printf("plan %d of %d profiles: %s\n", k, n, why);
    exit(1);
}

static void look(const int *which, int n, int k)
{
    lr_lora_cfg_t cfg[PLAN_DECS];
    uint8_t id[PLAN_DECS];
    for (int i = 0; i < n; i++) {
        cfg[i] = (lr_lora_cfg_t){.sf = (uint8_t)P[which[i]].sf, .bw_hz = P[which[i]].bw, .freq_hz = P[which[i]].freq, .sync_word = 0x2B, .preamble = 16};
        id[i] = (uint8_t)i;
    }
    mesh_plan_t p;
    if (!mesh_plan(cfg, id, n, &p) || p.decs != n || p.lanes < 1) {
        fail("refused", k, n);
    }
    int load[2] = {40, 24};         // the radio's task; MeshCore
    unsigned seen = 0;
    unsigned ring[PLAN_LANES] = {0};
    for (int i = 0; i < p.lanes; i++) {
        load[p.lane[i].task] += lane_cost(p.lane[i].bw_hz);
        for (unsigned j = 0, r = p.lane[i].ring; j < PLAN_LANES; j++) {
            const unsigned was = ring[j];
            ring[j] = r > was ? r : was;
            r = r > was ? was : r;
        }
        if ((p.lane[i].ring & (p.lane[i].ring - 1)) != 0 || (p.lane[i].bw_hz == 250000 && (i != 0 || p.lane[i].task != PLAN_FRONT))) {
            fail("bad channel", k, n);
        }
        for (int j = 0; j < i; j++) {
            if (p.lane[i].freq_hz == p.lane[j].freq_hz && p.lane[i].bw_hz == p.lane[j].bw_hz) {
                fail("a channel twice", k, n);
            }
        }
    }
    for (int i = 0; i < n; i++) {
        const plan_dec_t *d = &p.dec[i];
        const plan_lane_t *l = &p.lane[d->lane];
        const lr_lora_cfg_t *want = &cfg[d->id];
        seen |= 1u << d->id;
        load[d->task] += dec_cost(d->cfg.sf, d->cfg.bw_hz, d->coarse);
        if (d->lane >= p.lanes || memcmp(&d->cfg, want, sizeof(*want)) != 0 || l->freq_hz != want->freq_hz || l->bw_hz != want->bw_hz) {
            fail("a decoder on the wrong channel", k, n);
        }
        if (l->ring < lora_rx_depth(d->cfg.sf) + (d->task != l->task ? PLAN_LATE : 0)) {
            fail("the ring is too short", k, n);
        }
        // The slowest profile, always with the light search, has SECOND and its own channel to itself.
        if (d->cfg.sf == 12) {
            for (int j = 0; j < n; j++) {
                if (d->task != PLAN_SECOND || !d->coarse || (j != i && p.dec[j].task == PLAN_SECOND)) {
                    fail("no room for LongSlow", k, n);
                }
            }
        } else if (d->coarse && d->cfg.sf != 11) {
            fail("a light search for nothing", k, n);
        }
        // SECOND can read FRONT's ring, never the other way round.
        if (d->task != l->task && l->task != PLAN_FRONT) {
            fail("FRONT would follow SECOND", k, n);
        }
    }
    if (ring[0] > PLAN_RING_LONG || ring[1] > PLAN_RING_SHORT) {
        fail("longer rings than there are", k, n);
    }
    if (seen != (1u << n) - 1) {
        fail("a profile is missing", k, n);
    }
    for (int i = 0; i < 2; i++) {
        s_worst[i] = load[i] > s_worst[i] ? load[i] : s_worst[i];
        if (load[i] > 92) {
            printf("load %d %%: ", load[i]);
            fail("too much for a core", k, n);
        }
    }
    for (int i = 0; i < PLAN_LANES; i++) {
        s_rings[i] = ring[i] > s_rings[i] ? ring[i] : s_rings[i];
    }
}

int main(void)
{
    int plans = 0;
    for (int a = 0; a < 9; a++) {
        look(&a, 1, a);
        plans++;
        for (int b = 0; b < 9; b++) {
            if (a != b) {
                look((const int[]){a, b}, 2, 10 * a + b);
                plans++;
            }
        }
    }
    unsigned all = 0;
    for (int r = 0; r < 5; r++) {
        int which[9];
        int n = 0;
        for (int i = 0; i < 9; i++) {
            if (ROUNDS[r] >> i & 1) {
                which[n++] = i;
            }
        }
        look(which, n, r);
        all |= ROUNDS[r];
        plans++;
    }
    mesh_plan_t p;
    const lr_lora_cfg_t odd = {.sf = 6, .bw_hz = 250000, .freq_hz = 869525000};
    const uint8_t id = 0;
    if (all != 0x1FF || mesh_plan(&odd, &id, 1, &p) || !mesh_plan(NULL, NULL, 0, &p) || p.lanes != 0) {
        fail("odd cases", 0, 0);
    }
    printf("plan: ok, %d plans, cores up to %d and %d %%, rings up to %u and %u samples\n", plans, s_worst[0], s_worst[1], s_rings[0], s_rings[1]);
    return 0;
}
