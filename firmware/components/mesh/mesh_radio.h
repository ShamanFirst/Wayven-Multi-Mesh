// Owner of the LR2021: one task that keeps the raw I/Q stream running, hands the samples to the
// software LoRa modems and interrupts them only to send a packet.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "lr2021.h"

#define MESH_IQ_RATE      500000
#define MESH_RING_PAIRS   (1u << 18)      // 524 ms of samples, 512 kB of PSRAM; the decoder is up to 230 ms late at times

typedef struct {
    bool present;               // the radio answered and runs the expected ROM
    bool streaming;
    lr_info_t info;
    uint64_t pairs;             // samples taken since the stream started
    uint32_t epoch;             // goes up whenever samples were lost or the stream restarted
    uint32_t losses;            // the radio's FIFO overflowed (flag) or was found full
    uint32_t underruns;         // read past what the FIFO held (flag)
    uint32_t bus_errors;
    uint32_t restarts;
    int max_level;              // highest FIFO level read from the radio, of 1024
    int max_level_est;          // highest level reckoned between two reads
    uint32_t max_gap_us;        // longest pause between two visits to the FIFO
    uint8_t gain_step;
    float rssi_dbm;
    uint64_t mark_pairs;        // samples the radio had made at mark_us: their rate is its clock
    int64_t mark_us;
    char error[64];             // why there is no radio
} mesh_radio_stat_t;

// Why the decoders got no samples. A gap runs from the last samples vouched for before a stop to
// the start of the stream that brings the next ones.
typedef enum {
    MESH_GAP_TX,                // our own transmission
    MESH_GAP_FIFO,              // the radio's FIFO overflowed or was read past its end
    MESH_GAP_SPI,               // the bus or the BUSY line failed
    MESH_GAP_OTHER,             // start-up, new crystal setting, radio not answering, console
    MESH_GAP_CAUSES
} mesh_gap_t;

typedef struct {
    uint32_t window_ms;                 // the last minute, or less since start-up
    uint32_t gap_ms[MESH_GAP_CAUSES];   // without samples in that window; a gap going on counts up to now
    int open;                           // mesh_gap_t of the gap going on now, -1 none
    uint32_t tx_gap_ms;                 // reception lost to our last transmission, 0 none yet
    uint32_t sample_age_ms;             // since samples last reached the decoders
} mesh_radio_gaps_t;

// False when its memory or task could not be had: then nothing of the radio runs.
bool mesh_radio_start(void);
void mesh_radio_get(mesh_radio_stat_t *out, bool reset_peaks);
void mesh_radio_gaps(mesh_radio_gaps_t *out);

// The stream as its consumer sees it: samples are numbered from the start of the program.
uint64_t mesh_radio_head(void);
uint32_t mesh_radio_epoch(void);
// Both at once: a new epoch and the samples it brought, never one without the other.
void mesh_radio_where(uint64_t *head, uint32_t *epoch);
// Address of sample at, and in *pairs how many follow it in one piece. NULL when it is gone or not
// there yet.
const int8_t *mesh_radio_samples(uint64_t at, size_t *pairs);
// Strongest signal at the antenna between two samples in dBm, 0 when unknown.
float mesh_radio_rssi(uint64_t from, uint64_t to);
// Interrupts the stream, sends one packet and starts the stream again. Blocks until done.
esp_err_t mesh_radio_send(const lr_lora_cfg_t *cfg, const uint8_t *data, size_t len, uint32_t timeout_ms);
// Crystal of the module: load capacitors and what is left of its error, which the carrier
// frequency then corrects.
void mesh_radio_set_crystal(int xta, int xtb, int32_t ppb);
// The same with the capacitors the firmware uses; also before mesh_radio_start().
void mesh_radio_tune(int32_t ppb);
int32_t mesh_radio_crystal_ppb(void);
// Refreshes gain_step and rssi_dbm of the statistics.
void mesh_radio_measure(void);
