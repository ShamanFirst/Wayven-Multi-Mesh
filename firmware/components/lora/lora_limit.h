// Two networks on the air at once: the fast chirp of a wide channel runs through a narrow channel beside it
// for a part of every symbol, and is far louder there than the narrow channel's own packet. This turns
// such short stretches down to the usual level before the decoder sums them up. Found and measured on
// recordings of a SX1262 (2026-12-23): of MeshCore packets 11 dB under Meshtastic 46 of 48 pass instead of none.
#pragma once

#include <stddef.h>

#include "lora_phy.h"

#define LORA_LIMIT_N 4          // samples weighed together: a single peak of noise must not count

typedef struct {
    float usual;                // power the channel usually has
    float before, now;          // powers of the last two stretches
    lora_s16_t held[LORA_LIMIT_N], next[LORA_LIMIT_N];
    int n;
    int begun;                  // stretches seen, up to those of the start
} lora_limit_t;                 // starts as zeros

// Takes and gives back n samples, late by one stretch; out may be in.
size_t lora_limit(lora_limit_t *l, const lora_s16_t *in, size_t n, lora_s16_t *out);
