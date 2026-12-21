// Both LoRa networks received at once: one task for each receiver runs a software modem (lora_phy.c)
// over the radio's sample stream (mesh_radio.c). Meshtastic has up to two receivers: the same channel
// with another spreading factor. One core cannot carry them all next to Wi-Fi.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lora_phy.h"
#include "lr2021.h"

typedef enum { MESH_MT, MESH_MC, MESH_NETS } mesh_net_t;
// The receivers; the first two stand for their networks. MT2 is Meshtastic's second profile, off
// unless the owner chose one.
typedef enum { MESH_RX_MT = MESH_MT, MESH_RX_MC = MESH_MC, MESH_RX_MT2, MESH_RXS } mesh_rx_t;

// Called in the receiver's modem task for every packet, also those with a wrong checksum: be quick.
// sf: the spreading factor it was received with.
typedef void (*mesh_modem_cb)(mesh_rx_t rx, uint8_t sf, const lora_packet_t *p, float rssi_dbm);

typedef struct {
    lora_rx_stat_t rx[MESH_RXS];
    float load[MESH_RXS];       // share of its core, averaged over a few seconds
    uint32_t lag_ms[MESH_RXS];  // how far behind the radio, now
    uint32_t max_lag_ms[MESH_RXS];
    uint32_t skipped_ms;        // samples given up because a modem was too late
    uint32_t resets;            // gaps in the stream
    bool ready[MESH_RXS];       // the receiver's decoder runs
    int64_t pair_us;            // when two packets last overlapped in time, 0 never
    uint32_t pairs;             // two good packets whose times on the air overlapped
    uint32_t pairs_mixed;       // of those, one of each network
} mesh_modem_stat_t;

// False when its memory or task could not be had: then nothing of the modem runs.
bool mesh_modem_start(mesh_modem_cb cb);
// Radio profile of a receiver, also the one for sending. Takes effect with the next samples. A
// spreading factor of 0 switches the receiver off and gives its memory back.
void mesh_modem_set(mesh_rx_t rx, const lr_lora_cfg_t *cfg);
void mesh_modem_get(mesh_rx_t rx, lr_lora_cfg_t *cfg);
// Someone is sending on the channel of either network.
bool mesh_modem_busy(void);
// Internal RAM the decoders leave free: much until Wi-Fi has taken its share, little afterwards.
void mesh_modem_reserve(size_t bytes);
void mesh_modem_stat(mesh_modem_stat_t *out, bool reset_peaks);
