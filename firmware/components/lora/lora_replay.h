// Second pass of a wide LoRa channel (A, Meshtastic) over a filtered copy of the stream, for when a
// much stronger packet of a narrow channel (B, MeshCore) inside A's band covers it. The filter keeps
// A's band less the part B takes: each chirp of A loses that part of its sweep, B loses most of its
// power. Plain C like lora_phy.c, for the P4 (mesh_modem.c) and the host test (tools/mesh/lora_host.c).
//
// The replay is asked for with the span of a B packet. It starts some time before (an A packet that
// began earlier is covered too), goes through the span with its own decoder and cursor, and stops
// when nothing of A is left in progress. The normal decoders are not touched. Packets the normal pass
// of A gave too are not passed on again: the caller reports those with lora_replay_seen().
#pragma once

#include "lora_phy.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LORA_BP_TAPS    49
#define LORA_BP_HIST    (LORA_BP_TAPS - 1)
#define LORA_BP_DELAY   (LORA_BP_HIST / 2)      // samples the filter's output is late
#define LORA_SEEN       32

// --- Band-pass front end: shift, real low-pass, shift back, all at the stream's rate ---

typedef struct {
    int16_t h[LORA_BP_TAPS + 7] __attribute__((aligned(16)));
    int16_t up[2 * LORA_FE_NCO] __attribute__((aligned(16)));       // moves the band's centre to 0
    int16_t down[2 * LORA_FE_NCO] __attribute__((aligned(16)));     // and back
    int at;
    int16_t wide[2 * LORA_FE_BLOCK] __attribute__((aligned(16)));
    int16_t mid[2 * (LORA_BP_HIST + LORA_FE_BLOCK)] __attribute__((aligned(16)));
    int16_t low[2 * LORA_FE_BLOCK] __attribute__((aligned(16)));
} lora_bp_t;

// Keeps low_hz to high_hz around the stream's centre (-6 dB points, 500 Hz steps at 500 kS/s).
bool lora_bp_init(lora_bp_t *bp, uint32_t rate_hz, int32_t low_hz, int32_t high_hz);
// Forgets the filter's history.
void lora_bp_clear(lora_bp_t *bp);
// Like lora_fe_run() with decim 1: up to LORA_FE_BLOCK pairs, a multiple of 16, as many samples out,
// at the same scale. The output is late by LORA_BP_DELAY samples.
size_t lora_bp_run(lora_bp_t *bp, const int8_t *iq, size_t pairs, lora_s16_t *out);

// The band the replay keeps for A when B lies inside it at one edge (the tested case: Meshtastic
// 250 kHz and MeshCore 62.5 kHz at +93 kHz gives -122 to +50 kHz). Frequencies relative to the
// stream's centre. False when B is elsewhere or too much of A would go.
bool lora_replay_band(int32_t a_hz, uint32_t a_bw, int32_t b_hz, uint32_t b_bw, int32_t *low_hz, int32_t *high_hz);

// --- Replay ---

typedef struct {
    uint32_t runs;              // replays started
    uint32_t given_up;          // ended early: the modem lagged or the samples were gone
    uint32_t packets;           // packets of A with a good checksum only the replay gave
    uint32_t repeats;           // packets the normal pass had given too
    uint64_t pairs;             // stream samples gone through
} lora_replay_stat_t;

typedef struct lora_replay lora_replay_t;

// cfg: the largest profile of A it will see (memory).
// NULL without memory; what it had taken by then is given back through release.
lora_replay_t *lora_replay_new(const lora_rx_cfg_t *cfg, lora_alloc_fn alloc, lora_free_fn release);
// A's profile and the band to keep; usable false (or a profile it cannot follow) switches it off.
// Stops a replay under way.
void lora_replay_config(lora_replay_t *r, const lora_rx_cfg_t *a, uint32_t rate_hz, int32_t low_hz, int32_t high_hz,
                        bool usable);
bool lora_replay_usable(const lora_replay_t *r);
// B is on the air up to stream sample to (as far as known); the replay should cover from on. grid: a
// stream sample the caller reads from, the replay keeps to its grid of 16.
void lora_replay_want(lora_replay_t *r, uint64_t from, uint64_t to, uint64_t grid);
bool lora_replay_on(const lora_replay_t *r);
// Next stream sample the replay needs.
uint64_t lora_replay_cursor(const lora_replay_t *r);
// The samples from the cursor on: a multiple of 16, at most LORA_FE_BLOCK. Packets go to cb with start
// and end in stream samples; only those with a good checksum that were not seen before.
void lora_replay_feed(lora_replay_t *r, const int8_t *iq, size_t pairs, lora_packet_cb cb, void *ctx);
// Ends a replay under way; given_up when it could not keep up (the next one then starts afresh).
void lora_replay_stop(lora_replay_t *r, bool given_up);
// The stream had a gap: ends a replay under way without counting it, the next one starts afresh.
void lora_replay_forget(lora_replay_t *r);
// After B's decoder took new samples: asks for a replay while a packet of B is past its sync word.
// b_base: stream sample of B's channel sample 0, b_ratio: stream samples per channel sample, lead:
// stream samples to start before B's preamble, oldest: first stream sample still there to read.
void lora_replay_watch(lora_replay_t *r, const lora_rx_t *b, uint64_t b_base, unsigned b_ratio, uint64_t lead,
                       uint64_t oldest, uint64_t grid);
// How far the replay may read when the normal decoders have read up to tail: it stays far enough
// behind for the normal pass of A to give its packets first (the repeats are then known).
uint64_t lora_replay_limit(const lora_replay_t *r, uint64_t tail);
// A packet of A from the normal pass, start in stream samples.
void lora_replay_seen(lora_replay_t *r, const lora_packet_t *p, uint64_t start);
const lora_replay_stat_t *lora_replay_stat(const lora_replay_t *r);

#ifdef __cplusplus
}
#endif
