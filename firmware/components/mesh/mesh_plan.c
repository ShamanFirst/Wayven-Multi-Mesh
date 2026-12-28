#include "mesh_plan.h"

#include <string.h>

#include "lora_phy.h"

#define WIDE_HZ  250000
#define SLOW_SF  10             // does not keep up in FRONT with the samples of the wide channel
#define HUGE_SF  12             // following a preamble takes it two thirds of a core: SECOND's, and that alone

uint32_t mesh_plan_ring(uint8_t sf, bool other_task)
{
    uint32_t ring = lora_ring_size(sf);
    while (other_task && ring < lora_rx_depth(sf) + PLAN_LATE) {
        ring *= 2;
    }
    return ring;
}

bool mesh_plan(const lr_lora_cfg_t *cfg, const uint8_t *id, int n, mesh_plan_t *out)
{
    memset(out, 0, sizeof(*out));
    if (n < 0 || n > PLAN_DECS) {
        return false;
    }
    // The wide channel first, then the one with the longest ring: the memory of the first ring stays, whatever
    // the plan. In each channel the fast profiles come before the slow ones.
    static const uint32_t BW[] = {WIDE_HZ, 125000, 62500};
    for (int k = 0; k < 3; k++) {
        for (int step = 0; step <= LORA_MAX_SF - 7; step++) {
            const int sf = BW[k] == 125000 ? LORA_MAX_SF - step : 7 + step;
            for (int i = 0; i < n; i++) {
                if (cfg[i].sf != sf || cfg[i].bw_hz != BW[k]) {
                    continue;
                }
                int at = 0;
                while (at < out->lanes && (out->lane[at].freq_hz != cfg[i].freq_hz || out->lane[at].bw_hz != cfg[i].bw_hz)) {
                    at++;
                }
                if (at == PLAN_LANES) {
                    return false;
                }
                if (at == out->lanes) {
                    out->lane[out->lanes++] = (plan_lane_t){.freq_hz = cfg[i].freq_hz, .bw_hz = cfg[i].bw_hz};
                }
                out->dec[out->decs++] = (plan_dec_t){.cfg = cfg[i], .id = id[i], .lane = (uint8_t)at};
            }
        }
    }
    if (out->decs != n) {
        return false;               // a profile nobody can decode
    }
    // The wide channel is filtered in FRONT, which has time for one fast decoder more. Next to a second slow
    // profile it takes a slow one too, the faster of two; one of another channel needs SECOND for itself.
    // LongFast then gets the lighter search, which costs it one packet in twenty.
    bool wide = false;
    bool front = false;
    int slow_wide = 0;
    int slow_narrow = 0;
    for (int i = 0; i < n; i++) {
        slow_wide += cfg[i].sf >= SLOW_SF && cfg[i].bw_hz == WIDE_HZ;
        slow_narrow += cfg[i].sf >= SLOW_SF && cfg[i].bw_hz != WIDE_HZ;
        out->dec[i].coarse = out->dec[i].cfg.sf >= HUGE_SF;
    }
    const bool slow = slow_narrow > 0;
    for (int i = 0; i < n && slow_narrow > 1; i++) {
        // LongModerate and LongSlow, one in each task: with Bluetooth on, the full search is too much.
        out->dec[i].coarse = out->dec[i].cfg.sf >= SLOW_SF && out->dec[i].cfg.bw_hz != WIDE_HZ;
    }
    const bool two_slow = slow || slow_wide > 1;
    for (int i = 0; i < n; i++) {
        plan_dec_t *d = &out->dec[i];
        if (d->cfg.bw_hz == WIDE_HZ) {
            wide = true;
            d->task = (d->cfg.sf < SLOW_SF || two_slow) && !front ? PLAN_FRONT : PLAN_SECOND;
            d->coarse = two_slow && d->cfg.sf > SLOW_SF;
            front = front || d->task == PLAN_FRONT;
        }
    }
    // A narrower channel is light work, so its decoders stay with its front end: in the task that has less to
    // do. Without the wide one, FRONT takes the first of them that is not the slowest profile's.
    bool idle = !wide;
    for (int k = 0; k < out->lanes; k++) {
        plan_lane_t *l = &out->lane[k];
        if (l->bw_hz != WIDE_HZ) {
            bool slowest = false;
            for (int i = 0; i < n; i++) {
                slowest = slowest || (out->dec[i].lane == k && out->dec[i].cfg.sf >= HUGE_SF);
            }
            l->task = !slowest && (idle || (wide && !front)) ? PLAN_FRONT : PLAN_SECOND;
            idle = idle && slowest;
        }
        for (int i = 0; i < n; i++) {
            plan_dec_t *d = &out->dec[i];
            if (d->lane == k) {
                d->task = l->bw_hz == WIDE_HZ ? d->task : l->task;
                const uint32_t ring = mesh_plan_ring(d->cfg.sf, d->task != l->task);
                l->ring = ring > l->ring ? ring : l->ring;
            }
        }
    }
    return true;
}
