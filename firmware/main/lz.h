// Packs text for the slow way over Bluetooth, in the LZ4 block format.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define LZ_TABLE 4096
// Returns the packed length, 0 when it does not fit in cap. table has LZ_TABLE entries of work space.
size_t lz_pack(const uint8_t *in, size_t n, uint8_t *out, size_t cap, uint32_t *table);
