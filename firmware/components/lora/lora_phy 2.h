// LoRa receiver in software: raw I/Q samples in, packets out. Plain C without ESP-IDF, so the same
// code runs in the host test (tests/host/lora_test.c) on simulated packets.
//
// Written for Wayven from the public description of the modulation (chirps, Gray mapping, diagonal
// interleaver, Hamming codes, whitening). The receiver works on samples at two per chip:
//   lora_fe_t   takes the radio's stream to one channel (shift, filter, decimation)
//   lora_rx_t   finds preambles, synchronises, demodulates and checks packets of one profile;
//               several packets that overlap in time are followed at once
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LORA_OS         2       // samples per chip
#define LORA_MAX_SF     12
#define LORA_MAX_LEN    255

typedef struct {
    int16_t re;
    int16_t im;
} lora_s16_t;

typedef struct {
    int8_t re;
    int8_t im;
} lora_s8_t;

typedef struct {
    float re;
    float im;
} lora_cf_t;

// --- Channel front end ---

#define LORA_FE_HB      23      // taps of the half-band filter (every other one is zero)
#define LORA_FE_DEC     24      // taps of the decimating filter
#define LORA_FE_BLOCK   512     // most input pairs per call
#define LORA_FE_NCO     1000    // steps of the oscillator's table

typedef struct {
    int decim;                  // input samples per output sample: 1, 2 or 4
    int16_t hb[16];             // the non-zero taps, the centre one last
    int16_t dec[LORA_FE_DEC] __attribute__((aligned(16)));
    int16_t nco[2 * LORA_FE_NCO];       // the frequency shift: cosine, sine
    int nco_at;
    int nco_len;                // steps after which the table begins again
    int phase;                  // input samples until the next output, when decimating
    union {                     // the shifted input: I and Q apart for a decimation by 4, in pairs for one by 2
        struct {
            int16_t in_i[LORA_FE_BLOCK + LORA_FE_DEC + 8] __attribute__((aligned(16)));
            int16_t in_q[LORA_FE_BLOCK + LORA_FE_DEC + 8] __attribute__((aligned(16)));
        };
        int16_t in[2 * (LORA_FE_BLOCK + LORA_FE_DEC + 8)] __attribute__((aligned(16)));
    };
    int16_t mid[2 * (LORA_FE_BLOCK + LORA_FE_HB + 9)] __attribute__((aligned(16)));
} lora_fe_t;

// rate_hz of the stream, offset_hz of the channel's centre from the stream's (in steps of 500 Hz at
// 500 kS/s), bandwidth. The stream must be 2, 4 or 8 times the bandwidth.
bool lora_fe_init(lora_fe_t *fe, uint32_t rate_hz, int32_t offset_hz, uint32_t bw_hz);
// The shift it really makes for this offset.
int32_t lora_fe_shift(uint32_t rate_hz, int32_t offset_hz);
// Takes up to LORA_FE_BLOCK pairs of int8 I, Q, a multiple of 16; returns how many samples it wrote
// to out (aligned to 16 bytes, room for LORA_FE_BLOCK). A sample value of 1 becomes 256.
size_t lora_fe_run(lora_fe_t *fe, const int8_t *iq, size_t pairs, lora_s16_t *out);

// --- Receiver ---

typedef struct {
    uint8_t sf;
    uint32_t bw_hz;
    uint32_t freq_hz;           // carrier, for the clock error that goes with a carrier error
    uint8_t sync_word;          // 0x2B Meshtastic, 0x12 MeshCore
    float clock_ppm;            // error of our sample clock that the carrier no longer shows
    float off_hz;               // the network's carrier is this far above the centre of our channel
    uint16_t max_preamble;      // symbols to wait for the sync word after a preamble was found
    uint32_t ring;              // samples kept, a power of two
    bool coarse;                // looks for preambles in steps of a bin, not of half a bin: half the memory
                                // and work, for slow profiles, whose preambles stand out all the same
    bool shared;                // no ring of its own (lora_rx_put): several receivers of one channel
                                // read one that the caller fills (lora_rx_share, lora_rx_take)
} lora_rx_cfg_t;

typedef struct {
    uint8_t data[LORA_MAX_LEN];
    uint8_t len;
    uint8_t cr;                 // 1..4
    bool crc_ok;
    float snr_db;
    float level_db;             // power of the signal over a sample value of 1
    float cfo_hz;               // carrier of the sender relative to our channel centre
    uint64_t start;             // sample index (two per chip) of the first data symbol
    uint64_t end;
    uint16_t preamble;          // symbols seen before the sync word
} lora_packet_t;

typedef void (*lora_packet_cb)(const lora_packet_t *p, void *ctx);

typedef struct {
    uint32_t windows;           // symbols searched
    uint32_t candidates;        // preamble suspicions
    uint32_t syncs;             // sync words recognised
    uint32_t headers;           // valid headers
    uint32_t packets;           // good CRC
    uint32_t crc_errors;
    uint32_t dropped;           // candidates with no free decoder
} lora_rx_stat_t;

typedef struct lora_rx lora_rx_t;

typedef void *(*lora_alloc_fn)(size_t bytes);
typedef void (*lora_free_fn)(void *p);          // NULL: the memory is not given back (an arena)

// NULL without memory; what it had taken by then is given back through release.
lora_rx_t *lora_rx_new(const lora_rx_cfg_t *cfg, lora_alloc_fn alloc, lora_free_fn release);
void lora_rx_delete(lora_rx_t *rx, lora_free_fn release);
// Changes the profile without new memory; only for an SF up to the one given to lora_rx_new().
void lora_rx_config(lora_rx_t *rx, const lora_rx_cfg_t *cfg);
// Forgets everything received so far (samples were lost).
void lora_rx_reset(lora_rx_t *rx);
// Adds samples, then processes what is complete.
void lora_rx_put(lora_rx_t *rx, const lora_s16_t *s, size_t n);
void lora_rx_run(lora_rx_t *rx, lora_packet_cb cb, void *ctx);
// Writes the front end's samples to a ring, size a power of two, from sample number head on. Rings
// hold them as exactly as the radio gave them, in one byte for each part: slow memory is the limit here.
void lora_ring_put(lora_s8_t *ring, uint32_t size, uint64_t head, const lora_s16_t *s, size_t n);
// The ring for a receiver with cfg.shared, and how many samples were written to it so far: sample i is
// at i modulo size. A new ring, or a jump, needs lora_rx_reset() after it.
void lora_rx_share(lora_rx_t *rx, const lora_s8_t *ring, uint32_t size);
void lora_rx_take(lora_rx_t *rx, uint64_t head);
// Samples behind the newest one the receiver still reads, at most.
uint32_t lora_rx_depth(uint8_t sf);
// The ring for a receiver that reads every block at once, in samples.
uint32_t lora_ring_size(uint8_t sf);
// Samples taken so far; packets give their times in this count.
uint64_t lora_rx_position(const lora_rx_t *rx);
// A packet of this network is on the air now (for listening before talking).
bool lora_rx_busy(const lora_rx_t *rx);
// Packets past their sync word now: the earliest start of their preambles and the latest end known
// (after the header the real one, before it the header's end), in samples as lora_rx_position().
// Only reads the state.
bool lora_rx_active(const lora_rx_t *rx, uint64_t *from, uint64_t *to);
const lora_rx_stat_t *lora_rx_stat(const lora_rx_t *rx);

// Time on the air in microseconds of a packet with explicit header and CRC.
uint32_t lora_airtime_us(uint8_t sf, uint32_t bw_hz, uint8_t cr, uint16_t preamble, size_t len);

// Symbol values of a packet after the sync word, for the host test's modulator. Returns the count.
size_t lora_encode(uint8_t sf, uint32_t bw_hz, uint8_t cr, const uint8_t *data, size_t len, uint16_t *symbols,
                   size_t cap);

#ifdef __cplusplus
}
#endif
