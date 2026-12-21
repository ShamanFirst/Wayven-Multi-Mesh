// Driver of the Semtech LR2021 on the Waveshare Core2021 module, wired to an
// ESP32-S3-Zero (SPI2 on its direct pins). Adapted from the author’s earlier radio driver.
//
// Two jobs: a continuous stream of raw I/Q samples (8-bit pairs read out of the radio's receive
// FIFO, from which mesh/ demodulates both LoRa networks at once) and sending one ordinary LoRa
// packet. The radio has a single owner, the task in mesh_radio.c: nothing here is thread safe.
//
// The raw sample route (opcode 0x0290) is not in Semtech's datasheet. It was found and published by
// SAMS0N1TE/lr2021-sdr and beala/lr2021-re (both MIT, see THIRD_PARTY.md); it is used
// only on the ROM version those projects and our board were tested with (1.24).
// Registers, tuning, the start of the stream and the gain are in lr2021_ctl.c.
// Up to 0.1.1-rc.1 that part was adapted from lr2021-sdr,
// Copyright (c) 2026 SAMS0N1TE.
// The power table s_pa has the values of RadioLib, Copyright (c) 2018 Jan Gromes. Keep the notices.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// Wiring: docs/img/01-s3-zero-core2021.svg. 10 to 13 reach SPI2 without the GPIO matrix.
#define LR_PIN_NSS   10
#define LR_PIN_SCK   12
#define LR_PIN_MOSI  11
#define LR_PIN_MISO  13
#define LR_PIN_BUSY  8
#define LR_PIN_RST   9
#define LR_PIN_DIO11 7

#define LR_FIFO_SIZE 1024
#define LR_READ_MAX  768    // bytes per FIFO read, a multiple of 64 (cache line of the DMA buffer)

typedef struct {
    uint8_t rom_major;
    uint8_t rom_minor;
    uint16_t errors;        // GetErrors after the last set-up
    int spi_hz;             // real clock of the bus
} lr_info_t;

typedef struct {
    uint32_t freq_hz;       // programmed centre, crystal correction already applied
    uint32_t rate_hz;       // complex samples per second
    uint8_t input_code;     // FSK receive filter code: sets the converter rate and the pass band
    uint8_t gain_step;      // 0 = automatic, 1..13
    uint8_t boost;          // 0..7
} lr_iq_cfg_t;

typedef struct {
    uint32_t freq_hz;
    uint32_t bw_hz;         // 62500, 125000 or 250000
    uint8_t sf;             // 7..12
    uint8_t cr;             // 1..4 for 4/5..4/8
    uint8_t sync_word;      // 0x2B Meshtastic, 0x12 MeshCore
    uint16_t preamble;      // symbols
    int8_t power_dbm;       // at the module, -9..22
} lr_lora_cfg_t;

// Bus and pins. Call from the owning task: the SPI interrupt lands on the calling core.
esp_err_t lr2021_bus_init(int spi_hz);
esp_err_t lr2021_set_clock(int spi_hz);
// Load capacitors of the crystal (0..47, 0.47 pF each) that lr2021_setup() programs from now on;
// less capacitance makes the crystal faster. Negative: the radio's own setting.
void lr2021_set_xosc(int xta, int xtb);
// Hardware reset, version check, oscillator and calibration.
esp_err_t lr2021_setup(lr_info_t *info);

// Starts the raw sample stream. Samples are signed 8-bit I, Q pairs; positive frequency is above
// the programmed one.
esp_err_t lr2021_iq_start(const lr_iq_cfg_t *cfg);
// Bytes waiting in the radio's FIFO, or a negative esp_err_t.
int lr2021_fifo_level(void);
// Sticky FIFO flags; bits 0x30 mean that samples were lost.
int lr2021_fifo_flags(void);
// Reads bytes (a multiple of 64, up to LR_READ_MAX) and returns the buffer they are in, NULL on a
// bus error. The buffer stays valid until the next call. The calling task sleeps meanwhile.
const uint8_t *lr2021_fifo_read(size_t bytes);
// GetStatus: stat1 << 8 | stat2 for the command before it, negative on a bus error. Bits 3..1 of
// stat1: 2 done, 3 done with data, 0 and 1 refused.
int lr2021_get_status(void);
// Further reads of BUSY that must all be low before a frame goes out (0: one read, as before).
void lr2021_set_busy_confirm(int reads);
int lr2021_get_busy_confirm(void);
typedef struct {
    uint32_t busy_waits;        // frames that found BUSY high and waited
    uint32_t busy_glitches;     // BUSY read low, then high again within the confirming reads
    uint32_t nomem_waits;       // frames held back a moment for want of internal DMA memory
} lr_bus_stat_t;
void lr2021_bus_stat(lr_bus_stat_t *out, bool reset);
// Code of the last failed bus frame (ESP_ERR_TIMEOUT: BUSY stayed high; ESP_ERR_NO_MEM: the SPI
// driver found no internal DMA memory for its copy of an answer), ESP_OK if none yet.
esp_err_t lr2021_last_error(void);
// The same, and forgets it: what failed since the last call.
esp_err_t lr2021_take_error(void);
// Drive strength (0..3) of the lines the ESP32 drives: NSS, SCK, MOSI, NRESET.
void lr2021_set_drive(int cap);
int lr2021_get_drive(void);
// Gain step in use (1..13) and instantaneous RSSI in half dB below 0 dBm.
esp_err_t lr2021_gain(uint8_t *step, int *rssi_half_db);
esp_err_t lr2021_iq_stop(void);

// Sends one packet with the radio's own LoRa modem and waits for its end. Leaves the radio in
// standby; lr2021_setup() and lr2021_iq_start() bring the stream back.
esp_err_t lr2021_lora_send(const lr_lora_cfg_t *cfg, const uint8_t *data, size_t len, uint32_t timeout_ms);
// Ordinary LoRa receive of the radio's own modem, for comparing with the software one.
esp_err_t lr2021_lora_listen(const lr_lora_cfg_t *cfg);
// 1 = packet copied to buf, 0 = nothing yet, negative on error.
int lr2021_lora_poll(uint8_t *buf, size_t cap, size_t *len, float *snr_db, float *rssi_dbm, int32_t *freq_err_hz);

// Puts the radio to sleep mode until the next lr2021_setup().
esp_err_t lr2021_sleep(void);

// Wiring test with the pins driven by hand: prints what every line does. Frees the bus; call
// lr2021_bus_init() afterwards.
void lr2021_test_pins(void);
// Reads the version registers once, after a reset of low_ms (0 = none) and a pause of wait_ms: the
// four raw bytes and when BUSY was last high in that pause.
esp_err_t lr2021_test_version(int low_ms, int wait_ms, uint8_t raw[4], int *busy_us);

// Frequency to program so that hz is on the air with a crystal that is ppb fast.
uint32_t lr2021_correct_hz(uint32_t hz, int32_t ppb);
