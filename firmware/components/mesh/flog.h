// A log in a flash partition: records are only ever added, and when the partition is full the
// oldest sector goes. Adding a record takes well under a millisecond, which the radio's FIFO
// bridges; only erasing a sector (16 ms) interrupts reception, so that is done ahead of time, in a
// quiet moment (flog_prepare). Every record has a checksum: one cut short by a power failure is
// left out when the log is read.
//
// Writing and erasing must run on a stack in internal RAM (see mesh_store.c). Reading goes through
// the cache, from any task. One writer at a time.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_partition.h"

#define FLOG_SECTOR  4096u
#define FLOG_MAX     1024u          // longest record
#define FLOG_NONE    UINT32_MAX

typedef struct {
    const esp_partition_t *part;
    const uint8_t *map;             // the partition through the cache
    esp_partition_mmap_handle_t handle;
    uint32_t sectors;
    uint32_t seq;                   // of the sector being filled
    uint32_t at;                    // sector being filled
    uint32_t used;                  // bytes used in it
    bool next_clean;                // the sector after it is erased
    uint32_t erases;                // since start-up
    uint32_t failed;
} flog_t;

typedef void (*flog_cb)(void *ctx, uint32_t pos, uint8_t type, const void *data, size_t len);

// Finds the partition and the end of the log; erases it when it holds something else.
bool flog_open(flog_t *f, const char *label);
// Every good record, oldest first. data points into flash.
void flog_scan(const flog_t *f, flog_cb cb, void *ctx);
// The records of one sector, for whoever comes back for what is new. *at counts on through the whole life of the
// log, also when it goes round and after a restart: 0 is the oldest there is. It is moved to where to go on;
// false: that was the newest sector.
bool flog_walk(const flog_t *f, uint32_t *at, flog_cb cb, void *ctx);
// Adds a record and returns its place, FLOG_NONE when it could not be written. Erases the next
// sector itself when nobody prepared it.
uint32_t flog_append(flog_t *f, uint8_t type, const void *data, size_t len);
// Data of the record at pos, NULL when it is not a good one of this type.
const void *flog_get(const flog_t *f, uint32_t pos, uint8_t type, size_t *len);
// The sector that the next erase removes: places from *from up to *to.
void flog_next(const flog_t *f, uint32_t *from, uint32_t *to);
// Erases the sector after the one being filled, if that is still to do.
bool flog_prepare(flog_t *f);
bool flog_wipe(flog_t *f);
// Share of the log in use, in percent: 100 once it has gone round.
int flog_fill(const flog_t *f);
