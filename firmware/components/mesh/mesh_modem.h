// Both LoRa networks received at once: two tasks, one on each core, run the software modems
// (lora_phy.c) over the radio's sample stream (mesh_radio.c). One core cannot carry both next to Wi-Fi.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lora_phy.h"
#include "lr2021.h"

typedef enum { MESH_MT, MESH_MC, MESH_NETS } mesh_net_t;

// Called in the network's modem task for every packet, also those with a wrong checksum: be quick.
typedef void (*mesh_modem_cb)(mesh_net_t net, const lora_packet_t *p, float rssi_dbm);

typedef struct {
    lora_rx_stat_t rx[MESH_NETS];
    float load[MESH_NETS];      // share of its core, averaged over a few seconds
    uint32_t lag_ms[MESH_NETS]; // how far behind the radio, now
    uint32_t max_lag_ms[MESH_NETS];
    uint32_t skipped_ms;        // samples given up because a modem was too late
    uint32_t resets;            // gaps in the stream
    bool ready[MESH_NETS];      // the network's decoder runs
    int64_t pair_us;            // when two packets last overlapped in time, 0 never
    uint32_t pairs;             // two good packets whose times on the air overlapped
    uint32_t pairs_mixed;       // of those, one of each network
} mesh_modem_stat_t;

// False when its memory or task could not be had: then nothing of the modem runs.
bool mesh_modem_start(mesh_modem_cb cb);
// Radio profile of a network, also the one for sending. Takes effect with the next samples.
void mesh_modem_set(mesh_net_t net, const lr_lora_cfg_t *cfg);
void mesh_modem_get(mesh_net_t net, lr_lora_cfg_t *cfg);
// Someone is sending on the channel of either network.
bool mesh_modem_busy(void);
// Internal RAM the decoders leave free: much until Wi-Fi has taken its share, little afterwards.
void mesh_modem_reserve(size_t bytes);
void mesh_modem_stat(mesh_modem_stat_t *out, bool reset_peaks);
