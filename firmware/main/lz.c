#include "lz.h"

#include <string.h>

#define MIN_MATCH 4
#define TAIL      5             // the format wants the last bytes as they are
#define NO_START  12            // and no match starting this close to the end

static uint32_t four(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static size_t put_len(uint8_t *out, size_t o, size_t n)
{
    for (; n >= 255; n -= 255) {
        out[o++] = 255;
    }
    out[o++] = (uint8_t)n;
    return o;
}

// One sequence: literals, then a match of len bytes from back (len 0: none, the end). 0: no room.
static size_t sequence(uint8_t *out, size_t o, size_t cap, const uint8_t *lit, size_t nlit, size_t back, size_t len)
{
    if (o + 1 + nlit / 255 + 1 + nlit + 2 + len / 255 + 1 > cap) {
        return 0;
    }
    const size_t m = len != 0 ? len - MIN_MATCH : 0;
    out[o++] = (uint8_t)((nlit < 15 ? nlit : 15) << 4 | (m < 15 ? m : 15));
    if (nlit >= 15) {
        o = put_len(out, o, nlit - 15);
    }
    memcpy(out + o, lit, nlit);
    o += nlit;
    if (len != 0) {
        out[o++] = (uint8_t)back;
        out[o++] = (uint8_t)(back >> 8);
        if (m >= 15) {
            o = put_len(out, o, m - 15);
        }
    }
    return o;
}

size_t lz_pack(const uint8_t *in, size_t n, uint8_t *out, size_t cap, uint32_t *table)
{
    memset(table, 0, LZ_TABLE * sizeof(*table));
    const size_t end = n > NO_START ? n - NO_START : 0;
    size_t o = 0;
    size_t lit = 0;             // where the bytes not written yet begin
    size_t i = 0;
    while (i < end) {
        const uint32_t v = four(in + i);
        uint32_t *t = &table[v * 2654435761u >> 20];
        const size_t at = *t;   // place + 1
        *t = (uint32_t)i + 1;
        if (at == 0 || i + 1 - at > 65535 || four(in + at - 1) != v) {
            i += 1 + (i - lit) / 64;
            continue;
        }
        const uint8_t *from = in + at - 1;
        size_t len = MIN_MATCH;
        while (i + len < n - TAIL && from[len] == in[i + len]) {
            len++;
        }
        o = sequence(out, o, cap, in + lit, i - lit, i + 1 - at, len);
        if (o == 0) {
            return 0;
        }
        i += len;
        lit = i;
    }
    return sequence(out, o, cap, in + lit, n - lit, 0, 0);
}
