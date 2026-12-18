#include "lora_replay.h"

#include <math.h>
#include <string.h>

#include "lora_simd.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// --- Band-pass front end ---

bool lora_bp_init(lora_bp_t *bp, uint32_t rate_hz, int32_t low_hz, int32_t high_hz)
{
    memset(bp, 0, sizeof(*bp));
    const double step = (double)rate_hz / LORA_FE_NCO;
    const double centre = round((low_hz + high_hz) / 2.0 / step);      // in steps of the oscillator
    const double cut = (high_hz - low_hz) / 2.0;
    if (high_hz <= low_hz || cut >= rate_hz / 2.0) {
        return false;
    }
    // Low-pass of the analysis (docs/hardware/core2021-meshtastic-meshcore-rx.md): windowed sinc,
    // Hamming, -6 dB at the cut-off.
    const double c = 2.0 * cut / rate_hz;
    const int m = LORA_BP_HIST / 2;
    double h[LORA_BP_TAPS];
    double sum = 0;
    for (int k = -m; k <= m; k++) {
        const double w = 0.54 + 0.46 * cos(M_PI * k / m);
        const double f = k == 0 ? c : sin(M_PI * c * k) / (M_PI * k);
        h[k + m] = w * f;
        sum += w * f;
    }
    for (int k = 0; k < LORA_BP_TAPS; k++) {
        bp->h[k] = (int16_t)lround(h[k] / sum * 32768.0);
    }
    // up: e^(-j 2 pi centre t), which takes the band's centre to 0; down the other way.
    for (int i = 0; i < LORA_FE_NCO; i++) {
        const double a = -2 * M_PI * fmod(centre * i, LORA_FE_NCO) / LORA_FE_NCO;
        bp->up[2 * i] = (int16_t)lround(32767 * cos(a));
        bp->up[2 * i + 1] = (int16_t)lround(32767 * sin(a));
        bp->down[2 * i] = bp->up[2 * i];
        bp->down[2 * i + 1] = (int16_t)-bp->up[2 * i + 1];
    }
    return true;
}

void lora_bp_clear(lora_bp_t *bp)
{
    memset(bp->mid, 0, sizeof(bp->mid));
}

// y = x times the table from the oscillator's place on, n complex samples (a multiple of 8).
static void shift(const lora_bp_t *bp, const int16_t *x, const int16_t *table, int16_t *y, size_t n)
{
    size_t done = 0;
    int at = bp->at;
    while (done < n) {
        size_t k = (size_t)(LORA_FE_NCO - at);
        k = k < n - done ? k : n - done;
        lk_cmul(x + 2 * done, table + 2 * at, y + 2 * done, (int)k / 4);
        done += k;
        at = (at + (int)k) % LORA_FE_NCO;
    }
}

size_t lora_bp_run(lora_bp_t *bp, const int8_t *iq, size_t pairs, lora_s16_t *out)
{
    // The new samples go after the filter's history (48 samples, 192 bytes: still aligned). Scale:
    // a sample value of 1 becomes 256 as in lora_fe_run(); the largest input (32 sqrt 2 = 45) is
    // 11585, which the low-pass (sum of |taps| about 1.3) and the shift back keep within 16 bits.
    int16_t *fresh = bp->mid + 2 * LORA_BP_HIST;
    lk_widen(iq, bp->wide, (int)pairs / 8);
    shift(bp, bp->wide, bp->up, fresh, pairs);
    lk_fir(bp->mid, bp->low, (int)pairs / 4, bp->h, LORA_BP_TAPS);
    memmove(bp->mid, bp->mid + 2 * pairs, 2 * LORA_BP_HIST * sizeof(int16_t));
    shift(bp, bp->low, bp->down, (int16_t *)out, pairs);
    bp->at = (int)((bp->at + pairs) % LORA_FE_NCO);
    return pairs;
}

bool lora_replay_band(int32_t a_hz, uint32_t a_bw, int32_t b_hz, uint32_t b_bw, int32_t *low_hz, int32_t *high_hz)
{
    const int32_t a_lo = a_hz - (int32_t)a_bw / 2;
    const int32_t a_hi = a_hz + (int32_t)a_bw / 2;
    const int32_t b_lo = b_hz - (int32_t)b_bw / 2;
    const int32_t b_hi = b_hz + (int32_t)b_bw / 2;
    const int32_t edge = (int32_t)(a_bw * 3 / 250);         // 3 kHz of 250 kHz
    const int32_t guard = (int32_t)(b_bw * 47 / 250);       // 11.75 kHz of 62.5 kHz
    if (b_bw * 2 > a_bw) {
        return false;
    }
    if (b_lo >= a_hz && b_lo < a_hi) {
        *low_hz = a_lo + edge;
        *high_hz = b_lo - guard;
    } else if (b_hi <= a_hz && b_hi > a_lo) {
        *low_hz = b_hi + guard;
        *high_hz = a_hi - edge;
    } else {
        return false;
    }
    // Rounded to the oscillator's steps of 500 Hz (centre) at 500 kS/s.
    *low_hz = *low_hz / 500 * 500;
    *high_hz = *high_hz / 500 * 500;
    return *high_hz - *low_hz >= (int32_t)(a_bw * 3 / 5);
}

// --- Replay ---

typedef struct {
    uint64_t start;
    uint32_t hash;
    uint8_t len;
} seen_t;

struct lora_replay {
    lora_bp_t bp;
    lora_s16_t out[LORA_FE_BLOCK] __attribute__((aligned(16)));
    lora_rx_t *rx;
    lora_rx_cfg_t cfg;
    uint8_t max_sf;             // of the decoder's memory
    bool usable;
    bool on;
    bool fresh;                 // the cursor means nothing (no replay yet or the last one gave up)
    uint64_t cursor;
    uint64_t until;             // B is on the air up to here
    uint64_t tail;              // samples after that for an A packet still in progress
    int64_t shift;              // stream sample of the decoder's sample 0
    uint64_t near;              // samples within which two packets with the same bytes are one
    seen_t seen[LORA_SEEN];
    int seen_at;
    lora_packet_t pkt;
    lora_packet_cb cb;
    void *ctx;
    lora_replay_stat_t stat;
};

static uint32_t hash_of(const lora_packet_t *p)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < p->len; i++) {
        h = (h ^ p->data[i]) * 16777619u;
    }
    return h;
}

static bool known(const lora_replay_t *r, const lora_packet_t *p, uint64_t start, uint32_t hash)
{
    for (int i = 0; i < LORA_SEEN; i++) {
        const seen_t *s = &r->seen[i];
        const uint64_t d = s->start > start ? s->start - start : start - s->start;
        if (s->len == p->len && s->hash == hash && s->len != 0 && d <= r->near) {
            return true;
        }
    }
    return false;
}

static void remember(lora_replay_t *r, const lora_packet_t *p, uint64_t start, uint32_t hash)
{
    seen_t *s = &r->seen[r->seen_at];
    r->seen_at = (r->seen_at + 1) % LORA_SEEN;
    s->start = start;
    s->hash = hash;
    s->len = p->len;
}

lora_replay_t *lora_replay_new(const lora_rx_cfg_t *cfg, lora_alloc_fn alloc, lora_free_fn release)
{
    lora_replay_t *r = alloc(sizeof(*r));
    if (r == NULL) {
        return NULL;
    }
    memset(r, 0, sizeof(*r));
    r->rx = lora_rx_new(cfg, alloc, release);
    if (r->rx == NULL) {
        if (release != NULL) {
            release(r);         // the caller does without the replay and may try again later
        }
        return NULL;
    }
    r->cfg = *cfg;
    r->max_sf = cfg->sf;
    r->fresh = true;
    return r;
}

void lora_replay_config(lora_replay_t *r, const lora_rx_cfg_t *a, uint32_t rate_hz, int32_t low_hz, int32_t high_hz,
                        bool usable)
{
    r->on = false;
    r->fresh = true;
    r->usable = false;
    if (!usable || a->sf > r->max_sf || a->bw_hz * LORA_OS != rate_hz || !lora_bp_init(&r->bp, rate_hz, low_hz, high_hz)) {
        return;
    }
    r->cfg = *a;
    lora_rx_config(r->rx, a);
    const uint64_t symbol = (uint64_t)LORA_OS << a->sf;
    r->near = 2 * symbol;
    // The longest packet of A, to finish one that began while B was on the air; at most a second.
    const uint64_t longest = (uint64_t)lora_airtime_us(a->sf, a->bw_hz, 4, a->max_preamble, LORA_MAX_LEN) * rate_hz / 1000000;
    r->tail = longest < rate_hz ? longest : rate_hz;
    r->usable = true;
}

bool lora_replay_usable(const lora_replay_t *r)
{
    return r->usable;
}

void lora_replay_want(lora_replay_t *r, uint64_t from, uint64_t to, uint64_t grid)
{
    if (!r->usable) {
        return;
    }
    if (r->on) {
        r->until = to > r->until ? to : r->until;
        return;
    }
    from = from >= grid ? grid : grid - ((grid - from + 15) & ~(uint64_t)15);
    if (!r->fresh && r->cursor >= from && r->cursor <= grid) {
        // The last replay stopped inside this one's span: go on from there, its state still fits.
        from = r->cursor;
    } else {
        lora_rx_reset(r->rx);
        lora_bp_clear(&r->bp);
        r->shift = (int64_t)from - (int64_t)lora_rx_position(r->rx) - LORA_BP_DELAY;
        r->cursor = from;
    }
    r->fresh = false;
    r->on = true;
    r->until = to;
    r->stat.runs++;
}

bool lora_replay_on(const lora_replay_t *r)
{
    return r->on;
}

uint64_t lora_replay_cursor(const lora_replay_t *r)
{
    return r->cursor;
}

static void on_packet(const lora_packet_t *p, void *ctx)
{
    lora_replay_t *r = ctx;
    if (!p->crc_ok) {
        return;                 // the normal pass counts those
    }
    const uint64_t start = (uint64_t)((int64_t)p->start + r->shift);
    const uint32_t hash = hash_of(p);
    if (known(r, p, start, hash)) {
        r->stat.repeats++;
        return;
    }
    remember(r, p, start, hash);
    r->stat.packets++;
    r->pkt = *p;
    r->pkt.start = start;
    r->pkt.end = (uint64_t)((int64_t)p->end + r->shift);
    r->cb(&r->pkt, r->ctx);
}

void lora_replay_feed(lora_replay_t *r, const int8_t *iq, size_t pairs, lora_packet_cb cb, void *ctx)
{
    const size_t n = lora_bp_run(&r->bp, iq, pairs, r->out);
    lora_rx_put(r->rx, r->out, n);
    r->cb = cb;
    r->ctx = ctx;
    lora_rx_run(r->rx, on_packet, r);
    r->cursor += pairs;
    r->stat.pairs += pairs;
    // Past B: on while a packet of A is still in progress, for at most the longest one.
    if (r->cursor >= r->until && (!lora_rx_busy(r->rx) || r->cursor >= r->until + r->tail)) {
        r->on = false;
    }
}

void lora_replay_stop(lora_replay_t *r, bool given_up)
{
    if (r->on && given_up) {
        r->stat.given_up++;
        r->fresh = true;
    }
    r->on = false;
}

void lora_replay_forget(lora_replay_t *r)
{
    r->on = false;
    r->fresh = true;
}

void lora_replay_watch(lora_replay_t *r, const lora_rx_t *b, uint64_t b_base, unsigned b_ratio, uint64_t lead,
                       uint64_t oldest, uint64_t grid)
{
    uint64_t from;
    uint64_t to;
    if (!r->usable || !lora_rx_active(b, &from, &to)) {
        return;
    }
    from = b_base + from * b_ratio;
    to = b_base + to * b_ratio;
    from = from > lead ? from - lead : 0;
    from = from > oldest ? from : oldest;
    lora_replay_want(r, from, to, grid);
}

uint64_t lora_replay_limit(const lora_replay_t *r, uint64_t tail)
{
    // The normal pass gives a packet at most two symbols and a block after its last sample, the
    // replay at least one symbol after.
    const uint64_t back = 3 * ((uint64_t)LORA_OS << r->cfg.sf) + 2 * 256;
    return tail > back ? tail - back : 0;
}

void lora_replay_seen(lora_replay_t *r, const lora_packet_t *p, uint64_t start)
{
    if (p->crc_ok) {
        remember(r, p, start, hash_of(p));
    }
}

const lora_replay_stat_t *lora_replay_stat(const lora_replay_t *r)
{
    return &r->stat;
}
