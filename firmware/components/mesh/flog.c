#include "flog.h"

#include <string.h>

#include "esp_log.h"
#include "esp_rom_crc.h"

#define MAGIC 0x474F4C57u           // "WLOG"

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint32_t check;                 // ~seq
    uint32_t spare;
} sector_t;

typedef struct {
    uint16_t len;                   // of the data; 0xFFFF: nothing written from here on
    uint8_t type;
    uint8_t spare;
    uint32_t crc;                   // over len, type and the data
} rec_t;

static const char *TAG = "flog";

static uint32_t crc_of(uint16_t len, uint8_t type, const void *data)
{
    const uint8_t head[3] = {(uint8_t)len, (uint8_t)(len >> 8), type};
    return esp_rom_crc32_le(esp_rom_crc32_le(0, head, 3), data, len);
}

static size_t space_of(size_t len)
{
    return (sizeof(rec_t) + len + 3) & ~(size_t)3;
}

static const sector_t *sector(const flog_t *f, uint32_t i)
{
    const sector_t *s = (const sector_t *)(f->map + i * FLOG_SECTOR);
    return s->magic == MAGIC && s->check == ~s->seq ? s : NULL;
}

static bool is_clean(const flog_t *f, uint32_t i)
{
    const uint32_t *w = (const uint32_t *)(f->map + i * FLOG_SECTOR);
    for (size_t k = 0; k < FLOG_SECTOR / 4; k++) {
        if (w[k] != 0xFFFFFFFFu) {
            return false;
        }
    }
    return true;
}

static uint32_t after(const flog_t *f, uint32_t i)
{
    return i + 1 < f->sectors ? i + 1 : 0;
}

// Starts the log in sector i, which is erased.
static bool begin(flog_t *f, uint32_t i, uint32_t seq)
{
    const sector_t s = {.magic = MAGIC, .seq = seq, .check = ~seq, .spare = 0xFFFFFFFFu};
    if (esp_partition_write(f->part, i * FLOG_SECTOR, &s, sizeof(s)) != ESP_OK) {
        f->failed++;
        return false;
    }
    f->at = i;
    f->seq = seq;
    f->used = sizeof(s);
    f->next_clean = is_clean(f, after(f, i));
    return true;
}

static bool erase(flog_t *f, uint32_t i)
{
    f->erases++;
    if (esp_partition_erase_range(f->part, i * FLOG_SECTOR, FLOG_SECTOR) != ESP_OK) {
        f->failed++;
        return false;
    }
    return true;
}

// Calls cb for the records of one sector from the offset `from` on; returns where they end. What follows a record whose
// length makes no sense cannot be found any more: the sector counts as full then.
static uint32_t walk(const flog_t *f, uint32_t i, uint32_t from, flog_cb cb, void *ctx)
{
    const uint8_t *base = f->map + i * FLOG_SECTOR;
    uint32_t at = sizeof(sector_t);
    while (at + sizeof(rec_t) <= FLOG_SECTOR) {
        rec_t r;
        memcpy(&r, base + at, sizeof(r));
        if (r.len == 0xFFFF) {
            for (uint32_t k = at; k < FLOG_SECTOR; k++) {
                if (base[k] != 0xFF) {
                    return FLOG_SECTOR;         // the head of a record was cut short
                }
            }
            return at;
        }
        if (r.len > FLOG_MAX || at + space_of(r.len) > FLOG_SECTOR) {
            return FLOG_SECTOR;
        }
        if (cb != NULL && at >= from && crc_of(r.len, r.type, base + at + sizeof(r)) == r.crc) {
            cb(ctx, i * FLOG_SECTOR + at, r.type, base + at + sizeof(r), r.len);
        }
        at += space_of(r.len);
    }
    return FLOG_SECTOR;
}

bool flog_open(flog_t *f, const char *label)
{
    memset(f, 0, sizeof(*f));
    f->part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
    if (f->part == NULL || esp_partition_mmap(f->part, 0, f->part->size, ESP_PARTITION_MMAP_DATA, (const void **)&f->map,
                                              &f->handle) != ESP_OK) {
        ESP_LOGE(TAG, "no partition %s", label);
        f->map = NULL;
        return false;
    }
    f->sectors = f->part->size / FLOG_SECTOR;
    bool found = false;
    for (uint32_t i = 0; i < f->sectors; i++) {
        const sector_t *s = sector(f, i);
        if (s != NULL && (!found || (int32_t)(s->seq - f->seq) > 0)) {
            found = true;
            f->at = i;
            f->seq = s->seq;
        }
    }
    if (!found) {
        return flog_wipe(f);
    }
    f->used = walk(f, f->at, 0, NULL, NULL);
    f->next_clean = is_clean(f, after(f, f->at));
    return true;
}

void flog_scan(const flog_t *f, flog_cb cb, void *ctx)
{
    if (f->map == NULL) {
        return;
    }
    // The sectors follow one another, so the oldest is the first valid one after the newest.
    for (uint32_t k = 1; k <= f->sectors; k++) {
        const uint32_t i = (f->at + k) % f->sectors;
        const sector_t *s = sector(f, i);
        if (s != NULL && (int32_t)(f->seq - s->seq) >= 0) {
            walk(f, i, 0, cb, ctx);
        }
    }
}

bool flog_walk(const flog_t *f, uint32_t *at, flog_cb cb, void *ctx)
{
    if (f->map == NULL) {
        return false;
    }
    const uint32_t oldest = f->seq > f->sectors ? f->seq - f->sectors + 1 : 1;
    uint32_t seq = *at / FLOG_SECTOR;
    uint32_t from = *at % FLOG_SECTOR;
    if (seq < oldest) {
        seq = oldest;
        from = 0;
    }
    if (seq < f->seq || (seq == f->seq && from < f->used)) {
        const uint32_t i = (f->at + f->sectors - (f->seq - seq)) % f->sectors;
        const sector_t *s = sector(f, i);
        if (s != NULL && s->seq == seq) {
            walk(f, i, from, cb, ctx);
        }
    }
    const bool more = seq < f->seq;
    *at = more ? (seq + 1) * FLOG_SECTOR : f->seq * FLOG_SECTOR + f->used;
    return more;
}

uint32_t flog_append(flog_t *f, uint8_t type, const void *data, size_t len)
{
    if (f->map == NULL || len > FLOG_MAX) {
        return FLOG_NONE;
    }
    const size_t n = space_of(len);
    if (f->used + n > FLOG_SECTOR) {
        const uint32_t next = after(f, f->at);
        if (!f->next_clean && !erase(f, next)) {
            return FLOG_NONE;
        }
        if (!begin(f, next, f->seq + 1)) {
            f->next_clean = false;
            return FLOG_NONE;
        }
    }
    uint8_t buf[sizeof(rec_t) + FLOG_MAX + 4];
    const rec_t r = {.len = (uint16_t)len, .type = type, .spare = 0xFF, .crc = crc_of((uint16_t)len, type, data)};
    memset(buf, 0xFF, n);
    memcpy(buf, &r, sizeof(r));
    memcpy(buf + sizeof(r), data, len);
    const uint32_t pos = f->at * FLOG_SECTOR + f->used;
    const bool ok = esp_partition_write(f->part, pos, buf, n) == ESP_OK;
    f->used += n;                   // also after a failure: the place is no longer clean
    if (!ok) {
        f->failed++;
        return FLOG_NONE;
    }
    return pos;
}

const void *flog_get(const flog_t *f, uint32_t pos, uint8_t type, size_t *len)
{
    if (f->map == NULL || pos >= f->sectors * FLOG_SECTOR || pos % FLOG_SECTOR < sizeof(sector_t) || pos % 4 != 0) {
        return NULL;
    }
    rec_t r;
    memcpy(&r, f->map + pos, sizeof(r));
    if (r.type != type || r.len > FLOG_MAX || pos % FLOG_SECTOR + space_of(r.len) > FLOG_SECTOR ||
        crc_of(r.len, r.type, f->map + pos + sizeof(r)) != r.crc) {
        return NULL;
    }
    *len = r.len;
    return f->map + pos + sizeof(r);
}

void flog_next(const flog_t *f, uint32_t *from, uint32_t *to)
{
    *from = after(f, f->at) * FLOG_SECTOR;
    *to = *from + FLOG_SECTOR;
}

bool flog_prepare(flog_t *f)
{
    if (f->map == NULL) {
        return false;
    }
    if (!f->next_clean) {
        f->next_clean = erase(f, after(f, f->at));
    }
    return f->next_clean;
}

bool flog_wipe(flog_t *f)
{
    if (f->map == NULL) {
        return false;
    }
    for (uint32_t i = 0; i < f->sectors; i++) {
        if (!is_clean(f, i) && !erase(f, i)) {
            return false;
        }
    }
    return begin(f, 0, 1);
}

int flog_fill(const flog_t *f)
{
    if (f->map == NULL) {
        return 0;
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < f->sectors; i++) {
        n += sector(f, i) != NULL;
    }
    return (int)(n * 100 / f->sectors);
}
