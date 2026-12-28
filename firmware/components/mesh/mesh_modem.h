// Both LoRa networks received at once: tasks run software modems (lora_phy.c) over the radio's sample
// stream (mesh_radio.c). Meshtastic has up to two receivers, for two profiles; while the surroundings are
// scanned, more decoders take their place. MeshCore has one, which is never interrupted.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lora_phy.h"
#include "lr2021.h"

typedef enum { MESH_MT, MESH_MC, MESH_NETS } mesh_net_t;
// The receivers; the first two stand for their networks. MT2 is Meshtastic's second profile, off
// unless the owner chose one. SCAN: a decoder for a profile that is not the owner's.
typedef enum { MESH_RX_MT = MESH_MT, MESH_RX_MC = MESH_MC, MESH_RX_MT2, MESH_RXS, MESH_RX_SCAN = MESH_RXS } mesh_rx_t;

#define MESH_WORKERS 3
// Called in a modem's task for every packet, also those with a wrong checksum: be quick. cfg: what it was
// received with. worker: number of the task, below MESH_WORKERS.
typedef void (*mesh_modem_cb)(int worker, mesh_rx_t rx, const lr_lora_cfg_t *cfg, const lora_packet_t *p, float rssi_dbm);

typedef struct {
    lora_rx_stat_t rx[MESH_RXS];
    float load[MESH_RXS];       // share of its core, averaged over a few seconds
    uint32_t lag_ms[MESH_RXS];  // how far behind the radio, now
    uint32_t max_lag_ms[MESH_RXS];
    uint32_t skipped_ms;        // samples given up because a modem was too late
    uint32_t resets;            // gaps in the stream
    bool ready[MESH_RXS];       // the receiver's decoder runs
    bool scan;                  // other profiles are received now, and those decoders run
    int64_t pair_us;            // when two packets last overlapped in time, 0 never
    uint32_t pairs;             // two good packets whose times on the air overlapped
    uint32_t pairs_mixed;       // of those, one of each network
} mesh_modem_stat_t;

// False when its memory or task could not be had: then nothing of the modem runs.
bool mesh_modem_start(mesh_modem_cb cb);
// Radio profiles of Meshtastic's receivers and of MeshCore's, also those for sending. They take effect
// with the next samples. A spreading factor of 0 switches the second one off and gives its memory back.
void mesh_modem_set_mt(const lr_lora_cfg_t *first, const lr_lora_cfg_t *second);
void mesh_modem_set_mc(const lr_lora_cfg_t *cfg);
void mesh_modem_get(mesh_rx_t rx, lr_lora_cfg_t *cfg);
// Receives these profiles of Meshtastic (at most PLAN_DECS) in place of the owner's; packets of one that
// is the owner's still come for its receiver. n = 0: the owner's again. False: they do not fit.
bool mesh_modem_scan(const lr_lora_cfg_t *cfg, int n);
// A decoder of Meshtastic for this profile runs now.
bool mesh_modem_hears(const lr_lora_cfg_t *cfg);
// Someone is sending on the channel of either network.
bool mesh_modem_busy(void);
// Internal RAM the decoders leave free. Another number later makes the decoders of Meshtastic anew.
void mesh_modem_reserve(size_t bytes);
// Everybody has started and taken what they need: until then the decoders leave even more.
void mesh_modem_settled(void);
void mesh_modem_stat(mesh_modem_stat_t *out, bool reset_peaks);
