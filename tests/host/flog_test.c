// Host test of the flash log: wrap-around, damaged records, power cuts in the middle of a write.
//   cc -I tests/host/stub -I firmware/components/mesh -o /tmp/flog_test tests/host/flog_test.c firmware/components/mesh/flog.c && /tmp/flog_test
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flog.h"
static uint8_t s_mem[8 * 4096];
static esp_partition_t s_part = {.size = sizeof(s_mem)};
static long s_budget = -1;                                  // bytes that still reach the flash, -1: all
const esp_partition_t *esp_partition_find_first(int t, int s, const char *l) { return &s_part; }
int esp_partition_mmap(const esp_partition_t *p, size_t o, size_t n, int m, const void **out, esp_partition_mmap_handle_t *h) { *out = s_mem; return 0; }
int esp_partition_write(const esp_partition_t *p, size_t at, const void *d, size_t n)
{
    for (size_t i = 0; i < n; i++) { if (s_budget == 0) return 1; if (s_budget > 0) s_budget--; assert((s_mem[at + i] & ((const uint8_t *)d)[i]) == ((const uint8_t *)d)[i] || s_budget >= 0); s_mem[at + i] &= ((const uint8_t *)d)[i]; }
    return 0;
}
int esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t n) { if (s_budget == 0) return 1; memset(s_mem + at, 0xFF, n); return 0; }
uint32_t esp_rom_crc32_le(uint32_t c, const uint8_t *b, uint32_t n) { c = ~c; while (n--) { c ^= *b++; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1; } return ~c; }
typedef struct { uint32_t first, last, n; bool order; } seen_t;
static void cb(void *x, uint32_t pos, uint8_t type, const void *d, size_t len)
{
    seen_t *s = x; uint32_t v; memcpy(&v, d, 4); assert(type == 7 && len >= 4);
    for (size_t i = 4; i < len; i++) assert(((const uint8_t *)d)[i] == (uint8_t)(v + i));
    if (s->n && v < s->last) s->order = false;
    if (!s->n) s->first = v;
    s->last = v; s->n++;
}
static size_t make(uint8_t *b, uint32_t v) { size_t n = 4 + v * 37 % 300; memcpy(b, &v, 4); for (size_t i = 4; i < n; i++) b[i] = (uint8_t)(v + i); return n; }
int main(void)
{
    uint8_t b[1024]; flog_t f; srand(1);
    memset(s_mem, 0x5A, sizeof(s_mem));                     // something else was there
    assert(flog_open(&f, "x"));
    for (uint32_t v = 1; v <= 2000; v++) {
        const size_t n = make(b, v); const uint32_t pos = flog_append(&f, 7, b, n); assert(pos != FLOG_NONE);
        size_t got; const void *d = flog_get(&f, pos, 7, &got); assert(d && got == n && !memcmp(d, b, n));
        if (v % 3 == 0) flog_prepare(&f);
        if (v % 97 == 0) { assert(flog_open(&f, "x")); seen_t s = {.order = true}; flog_scan(&f, cb, &s); assert(s.order && s.last == v && s.n == s.last - s.first + 1); }
    }
    int cuts = 0;
    for (uint32_t v = 2001; v < 6000; v++) {                // power fails somewhere in this write
        const size_t n = make(b, v); s_budget = rand() % 400; const bool ok = flog_append(&f, 7, b, n) != FLOG_NONE; s_budget = -1;
        if (!ok) { cuts++; assert(flog_open(&f, "x")); }
        seen_t s = {.order = true}; flog_scan(&f, cb, &s); if (!s.order || s.n < 30) { printf("v %u ok %d order %d n %u first %u last %u\n", v, ok, s.order, s.n, s.first, s.last); return 1; } if (ok) assert(s.last == v);
        const uint32_t pos = flog_append(&f, 7, b, n); if (!ok) assert(pos != FLOG_NONE); else { /* the same value twice */ flog_wipe(&f); for (uint32_t k = v - 150; k <= v; k++) { const size_t m = make(b, k); flog_append(&f, 7, b, m); } }
    }
    printf("flog: ok, %d power cuts survived, fill %d%%\n", cuts, flog_fill(&f)); return 0;
}
