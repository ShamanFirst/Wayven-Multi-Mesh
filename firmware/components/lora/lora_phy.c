#include "lora_phy.h"

#include <math.h>
#include <string.h>

#include "lora_simd.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SLOTS        4          // packets followed at once
#define SUM_WINDOWS  6          // symbols added up when looking for a preamble
#define SUM_CAP      9.0f       // most one symbol may add, so a strong data symbol is no preamble
#define SUM_LIMIT    27.0f      // about 1 false alarm in 7 s at 1000 symbols a second
#define SUM_ONE      256        // fixed-point value of 1 in those sums
#define PRE_HIST     32         // windows remembered while waiting for the sync word
#define PRE_USE      16         // preamble symbols used for the carrier estimate
#define SYNC_CAP     14.0f      // most each of the four sync symbols may add, so one alone is no sync
#define SYNC_LIMIT   30.0f
#define DOWN_LIMIT   13.0f

static const float PI2 = (float)(2.0 * M_PI);

// --- Small complex helpers ---

static inline lora_cf_t cmul(lora_cf_t a, lora_cf_t b)
{
    return (lora_cf_t){a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
}

static inline float power(lora_cf_t a)
{
    return a.re * a.re + a.im * a.im;
}

static inline lora_cf_t unit(float turns)
{
    return (lora_cf_t){cosf(PI2 * turns), sinf(PI2 * turns)};
}

// --- Front end ---

static double sinc(double x)
{
    return fabs(x) < 1e-9 ? 1.0 : sin(M_PI * x) / (M_PI * x);
}

// Rounds taps to integers that add up to 1 << 15.
static void to_q15(const double *h, int16_t *out, int n)
{
    double sum = 0;
    for (int i = 0; i < n; i++) {
        sum += h[i];
    }
    for (int i = 0; i < n; i++) {
        out[i] = (int16_t)lround(h[i] / sum * 32768.0);
    }
}

bool lora_fe_init(lora_fe_t *fe, uint32_t rate_hz, int32_t offset_hz, uint32_t bw_hz)
{
    memset(fe, 0, sizeof(*fe));
    const uint32_t ratio = rate_hz / (bw_hz * LORA_OS);
    if ((ratio != 1 && ratio != 4) || ratio * bw_hz * LORA_OS != rate_hz) {
        return false;
    }
    fe->decim = (int)ratio;
    // Half-band low-pass: -6 dB at a quarter of the output rate, which is the edge of the channel.
    double h[LORA_FE_DEC];
    int k = 0;
    for (int i = -11; i <= 11; i += 2) {
        h[k++] = 0.5 * sinc(i / 2.0) * (0.54 + 0.46 * cos(M_PI * i / 12));
    }
    h[k++] = 0.5;
    to_q15(h, fe->hb, k);
    for (int i = 0; i < LORA_FE_DEC; i++) {
        const double x = i - (LORA_FE_DEC - 1) / 2.0;
        h[i] = sinc(x / 4) * (0.54 + 0.46 * cos(M_PI * x / (LORA_FE_DEC / 2.0)));
    }
    to_q15(h, fe->dec, LORA_FE_DEC);
    const double cycles = round((double)offset_hz * LORA_FE_NCO / rate_hz);
    for (int i = 0; i < LORA_FE_NCO; i++) {
        const double a = -2 * M_PI * fmod(cycles * i, LORA_FE_NCO) / LORA_FE_NCO;
        fe->nco[2 * i] = (int16_t)lround(32767 * cos(a));
        fe->nco[2 * i + 1] = (int16_t)lround(32767 * sin(a));
    }
    return true;
}

size_t lora_fe_run(lora_fe_t *fe, const int8_t *iq, size_t pairs, lora_s16_t *out)
{
    // New samples go after the filter's history. The history starts one sample later than the
    // array, which puts the new ones on a multiple of 16 bytes.
    const int keep = LORA_FE_HB - 1;
    int16_t *mid = fe->mid + 2 * (keep + 2);
    size_t n = 0;
    if (fe->decim == 1) {
        lk_widen(iq, mid, (int)pairs / 8);
        n = pairs;
    } else {
        const int old = LORA_FE_DEC;
        int16_t *i1 = fe->in_i + old;
        int16_t *q1 = fe->in_q + old;
        size_t done = 0;
        int at = fe->nco_at;
        while (done < pairs) {
            size_t k = (size_t)(LORA_FE_NCO - at);
            k = k < pairs - done ? k : pairs - done;
            const int16_t *w = fe->nco + 2 * at;
            for (size_t j = 0; j < k; j++) {
                const int a = iq[2 * j];
                const int b = iq[2 * j + 1];
                const int c = w[2 * j];
                const int d = w[2 * j + 1];
                i1[j] = (int16_t)((a * c - b * d) >> 7);
                q1[j] = (int16_t)((a * d + b * c) >> 7);
            }
            iq += 2 * k;
            i1 += k;
            q1 += k;
            done += k;
            at += (int)k;
            at = at == LORA_FE_NCO ? 0 : at;
        }
        fe->nco_at = at;
        // Blocks of a multiple of 4 samples: the outputs always fall on the same places.
        n = pairs / 4;
        lk_decimate(fe->in_i + 4, mid, (int)n, fe->dec);
        lk_decimate(fe->in_q + 4, mid + 1, (int)n, fe->dec);
        memmove(fe->in_i, fe->in_i + pairs, (size_t)old * sizeof(int16_t));
        memmove(fe->in_q, fe->in_q + pairs, (size_t)old * sizeof(int16_t));
    }
    lk_halfband(mid - 2 * keep, (int16_t *)out, ((int)n + 3) / 4, fe->hb);
    memmove(mid - 2 * keep, mid - 2 * keep + 2 * n, (size_t)keep * 2 * sizeof(int16_t));
    return n;
}

// --- FFT: radix 4 with a radix 2 step when the size asks for it, decimation in frequency ---

typedef struct {
    int n;
    lora_cf_t *tw;              // n entries
    uint16_t *rev;
} fft_t;

static void fft_init(fft_t *f, int n)
{
    f->n = n;
    int bits = 0;
    while ((1 << bits) < n) {
        bits++;
    }
    for (int i = 0; i < n; i++) {
        f->tw[i] = (lora_cf_t){(float)cos(-2.0 * M_PI * i / n), (float)sin(-2.0 * M_PI * i / n)};
        // Output order: digits of the steps as taken below (radix 4 while possible, then radix 2).
        int left = bits;
        int v = i;
        int at = 0;
        int weight = 1;
        while (left > 0) {
            const int d = left >= 2 ? 2 : 1;
            left -= d;
            at += ((v >> left) & ((1 << d) - 1)) * weight;
            weight <<= d;
        }
        f->rev[i] = (uint16_t)at;
    }
}

// Result for frequency rev[i] is at x[i].
static void fft_run(const fft_t *f, lora_cf_t *x)
{
    const int n = f->n;
    int size = n;
    int stride = 1;
    while (size >= 4) {
        const int q = size / 4;
        for (int j = 0; j < q; j++) {
            const lora_cf_t w1 = f->tw[j * stride];
            const lora_cf_t w2 = f->tw[2 * j * stride];
            const lora_cf_t w3 = f->tw[3 * j * stride];
            for (int b = j; b < n; b += size) {
                lora_cf_t *p = x + b;
                const lora_cf_t a0 = p[0];
                const lora_cf_t a1 = p[q];
                const lora_cf_t a2 = p[2 * q];
                const lora_cf_t a3 = p[3 * q];
                const lora_cf_t s02 = {a0.re + a2.re, a0.im + a2.im};
                const lora_cf_t d02 = {a0.re - a2.re, a0.im - a2.im};
                const lora_cf_t s13 = {a1.re + a3.re, a1.im + a3.im};
                const lora_cf_t d13 = {a1.re - a3.re, a1.im - a3.im};
                p[0] = (lora_cf_t){s02.re + s13.re, s02.im + s13.im};
                p[q] = cmul((lora_cf_t){d02.re + d13.im, d02.im - d13.re}, w1);
                p[2 * q] = cmul((lora_cf_t){s02.re - s13.re, s02.im - s13.im}, w2);
                p[3 * q] = cmul((lora_cf_t){d02.re - d13.im, d02.im + d13.re}, w3);
            }
        }
        size = q;
        stride *= 4;
    }
    if (size == 2) {
        for (int b = 0; b < n; b += 2) {
            const lora_cf_t a = x[b];
            const lora_cf_t c = x[b + 1];
            x[b] = (lora_cf_t){a.re + c.re, a.im + c.im};
            x[b + 1] = (lora_cf_t){a.re - c.re, a.im - c.im};
        }
    }
}

// --- Coding ---

static const uint8_t s_masks[8] = {1, 2, 4, 8, 7, 14, 11, 13};

static int parity(unsigned v)
{
    return __builtin_popcount(v) & 1;
}

static uint8_t code_word(uint8_t nibble, int cr)
{
    uint8_t w = nibble;
    if (cr == 1) {
        return (uint8_t)(w | (parity(nibble) << 4));
    }
    for (int i = 4; i < 4 + cr; i++) {
        w |= (uint8_t)(parity(nibble & s_masks[i]) << i);
    }
    return w;
}

static uint16_t crc16(const uint8_t *b, size_t len)
{
    // The last two bytes are only added to the register (a habit of the radio chips).
    uint16_t x = 0;
    for (size_t i = 0; i + 2 < len; i++) {
        x ^= (uint16_t)(b[i] << 8);
        for (int k = 0; k < 8; k++) {
            x = (uint16_t)((x << 1) ^ ((x & 0x8000) ? 0x1021 : 0));
        }
    }
    return (uint16_t)(x ^ (b[len - 2] << 8) ^ b[len - 1]);
}

static void whiten(uint8_t *b, size_t len)
{
    uint8_t s = 0xFF;
    for (size_t i = 0; i < len; i++) {
        b[i] ^= s;
        s = (uint8_t)((s << 1) | parity(s & 0xB8));
    }
}

static void header_nibbles(unsigned len, unsigned cr, bool crc, uint8_t out[5])
{
    static const uint16_t m[5] = {0xF00, 0x8E1, 0x49A, 0x257, 0x12F};
    const unsigned u = (len << 4) | (cr << 1) | (crc ? 1 : 0);
    unsigned c = 0;
    for (int i = 0; i < 5; i++) {
        c = (c << 1) | (unsigned)parity(u & m[i]);
    }
    out[0] = (uint8_t)(len >> 4);
    out[1] = (uint8_t)(len & 15);
    out[2] = (uint8_t)(u & 15);
    out[3] = (uint8_t)(c >> 4);
    out[4] = (uint8_t)(c & 15);
}

static bool needs_ldro(uint8_t sf, uint32_t bw_hz)
{
    return ((1000u << sf) / bw_hz) >= 16;
}

static int data_symbols(uint8_t sf, uint32_t bw_hz, uint8_t cr, size_t len)
{
    const int bits = sf - (needs_ldro(sf, bw_hz) ? 2 : 0);
    const int left = 2 * ((int)len + 2) + 5 - (sf - 2);     // nibbles after the first block
    return left <= 0 ? 0 : (left + bits - 1) / bits * (4 + cr);
}

uint32_t lora_airtime_us(uint8_t sf, uint32_t bw_hz, uint8_t cr, uint16_t preamble, size_t len)
{
    const uint64_t quarters = 4u * (preamble + 4u + 8u + (unsigned)data_symbols(sf, bw_hz, cr, len)) + 1;
    return (uint32_t)(quarters * (1000000ULL << sf) / (4ULL * bw_hz));
}

size_t lora_encode(uint8_t sf, uint32_t bw_hz, uint8_t cr, const uint8_t *data, size_t len, uint16_t *symbols,
                   size_t cap)
{
    uint8_t nib[5 + 2 * (LORA_MAX_LEN + 2) + LORA_MAX_SF] = {0};
    uint8_t b[LORA_MAX_LEN + 2];
    memcpy(b, data, len);
    const uint16_t c = crc16(b, len);
    whiten(b, len);
    b[len] = (uint8_t)c;
    b[len + 1] = (uint8_t)(c >> 8);
    header_nibbles((unsigned)len, cr, true, nib);
    for (size_t i = 0; i < len + 2; i++) {
        nib[5 + 2 * i] = b[i] & 15;
        nib[6 + 2 * i] = b[i] >> 4;
    }
    const size_t total = 8 + (size_t)data_symbols(sf, bw_hz, cr, len);
    if (total > cap) {
        return 0;
    }
    const bool ldro = needs_ldro(sf, bw_hz);
    size_t n = 0;
    size_t at = 0;
    while (n < total) {
        const bool head = n == 0;
        const int m = head || ldro ? sf - 2 : sf;
        const int rate = head ? 4 : cr;
        for (int i = 0; i < 4 + rate; i++) {
            unsigned v = 0;
            for (int j = 0; j < m; j++) {
                v |= (unsigned)((code_word(nib[at + (size_t)((i + j) % m)], rate) >> i) & 1) << j;
            }
            for (int h = 1; h < sf; h *= 2) {
                v ^= v >> h;
            }
            symbols[n++] = (uint16_t)((1 + v * (head || ldro ? 4 : 1)) & ((1u << sf) - 1));
        }
        at += (size_t)m;
    }
    return total;
}

// --- Receiver ---

typedef enum { IDLE, SYNC, HEADER, PAYLOAD } slot_state_t;

typedef struct {
    slot_state_t state;
    double t0;                  // SYNC: first sample of window 0; afterwards: of data symbol 0
    double period;              // samples per symbol of the sender
    int k;                      // next window or symbol
    // SYNC
    float pre_pow[PRE_HIST];    // power in the preamble's bin
    lora_cf_t pre[PRE_HIST];
    float s1[4];                // power where the sync word is expected, last four windows
    float s2[4];
    float *down;                // spectrum of the last window against a down chirp
    float sync_score;           // of the window before, when it looked like the end of a sync word
    int sync_bin;
    // After synchronisation
    float cfo;                  // bins
    float err;                  // averaged remainder of the tone, bins
    float llr[8][LORA_MAX_SF];
    uint8_t nib[2 * (LORA_MAX_LEN + 2) + LORA_MAX_SF + 2];
    int nibs;
    int symbols;                // data symbols expected in all
    bool has_crc;
    float sig;                  // sums for the signal to noise ratio
    float noise;
    int counted;
    lora_packet_t pkt;
    // Kept when idle: the grid and time of the last packet, so its preamble is not taken twice.
    double grid_until;
    double grid;
} slot_t;

struct lora_rx {
    lora_rx_cfg_t cfg;
    int n;                      // chips per symbol
    int max_n;
    bool ldro;
    fft_t fft;                  // n points
    lora_cf_t *up;              // conjugated up chirp
    lora_cf_t *work;            // n
    lora_cf_t *work2;           // n
    float *mag;                 // n
    // The search, in integers: the tone of a window is looked for at every half bin, which takes
    // two transforms of n points, the second one of the samples shifted by half a bin.
    int16_t *iup;               // conjugated up chirp, n complex
    int16_t *iup2;              // the same less half a bin
    int16_t *ifft_w;            // n / 2 twiddle factors in bit-reversed order
    uint16_t *irev;             // place of every result
    int16_t *ia;                // n complex
    int16_t *ib;
    int16_t *gather;            // 2 n complex, for a window that wraps around the ring
    uint16_t *sums;             // SUM_WINDOWS rows of 2 n
    uint32_t *total;            // 2 n
    int row;
    lora_s16_t *ring;
    uint64_t mask;
    uint64_t head;              // samples written
    uint64_t next;              // next search window
    unsigned window;
    uint16_t sync1;
    uint16_t sync2[2];
    slot_t slot[SLOTS];
    lora_rx_stat_t stat;
};

static void setup(lora_rx_t *rx, const lora_rx_cfg_t *cfg)
{
    rx->cfg = *cfg;
    rx->n = 1 << cfg->sf;
    rx->ldro = needs_ldro(cfg->sf, cfg->bw_hz);
    fft_init(&rx->fft, rx->n);
    const int n = rx->n;
    for (int i = 0; i < n; i++) {
        const double t = i;
        const double ph = -M_PI * t * (t / n - 1);
        const double ph2 = ph - M_PI * t / n;
        rx->up[i] = (lora_cf_t){(float)cos(ph), (float)sin(ph)};
        rx->iup[2 * i] = (int16_t)lround(32767 * cos(ph));
        rx->iup[2 * i + 1] = (int16_t)lround(32767 * sin(ph));
        rx->iup2[2 * i] = (int16_t)lround(32767 * cos(ph2));
        rx->iup2[2 * i + 1] = (int16_t)lround(32767 * sin(ph2));
        int r = 0;
        for (int b = 0; b < cfg->sf; b++) {
            r |= ((i >> b) & 1) << (cfg->sf - 1 - b);
        }
        rx->irev[i] = (uint16_t)r;
        if (i < n / 2) {
            const double a = M_PI * r / n;          // r / 2 is the reversal within n / 2
            rx->ifft_w[2 * i] = (int16_t)(32767 * cos(a));
            rx->ifft_w[2 * i + 1] = (int16_t)(32767 * sin(a));
        }
    }
    // Each half of the sync word is sent as a symbol of eight times its value. Chips differ in the
    // top bit for values of 8 and more, so both readings are accepted there.
    const int a = (cfg->sync_word >> 4) * 8;
    const int b = (cfg->sync_word & 15) * 8;
    rx->sync1 = (uint16_t)(a & (rx->n - 1));
    rx->sync2[0] = (uint16_t)(b & (rx->n - 1));
    rx->sync2[1] = (uint16_t)((b >= 64 ? b + 128 : b) & (rx->n - 1));
    lora_rx_reset(rx);
}

void lora_rx_delete(lora_rx_t *rx, lora_free_fn release)
{
    if (rx == NULL || release == NULL) {
        return;
    }
    void *const parts[] = {rx->fft.tw, rx->fft.rev, rx->up,  rx->work,   rx->work2, rx->mag,  rx->iup,  rx->iup2,
                           rx->ifft_w, rx->irev,    rx->ia,  rx->ib,     rx->gather, rx->sums, rx->total, rx->ring};
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        release(parts[i]);
    }
    for (int i = 0; i < SLOTS; i++) {
        release(rx->slot[i].down);
    }
    release(rx);
}

lora_rx_t *lora_rx_new(const lora_rx_cfg_t *cfg, lora_alloc_fn alloc, lora_free_fn release)
{
    const size_t n = (size_t)1 << cfg->sf;
    lora_rx_t *rx = alloc(sizeof(*rx));
    if (rx == NULL) {
        return NULL;
    }
    memset(rx, 0, sizeof(*rx));
    rx->max_n = (int)n;
    // First what the search uses in every window, so that it gets the fast memory when that is short.
    rx->ia = alloc(2 * n * sizeof(int16_t));
    rx->ib = alloc(2 * n * sizeof(int16_t));
    rx->iup = alloc(2 * n * sizeof(int16_t));
    rx->iup2 = alloc(2 * n * sizeof(int16_t));
    rx->ifft_w = alloc(n * sizeof(int16_t));
    rx->irev = alloc(n * sizeof(uint16_t));
    rx->total = alloc(2 * n * sizeof(uint32_t));
    rx->sums = alloc(SUM_WINDOWS * 2 * n * sizeof(uint16_t));
    // Then what only a packet needs.
    rx->work = alloc(n * sizeof(lora_cf_t));
    rx->fft.tw = alloc(n * sizeof(lora_cf_t));
    rx->up = alloc(n * sizeof(lora_cf_t));
    rx->mag = alloc(n * sizeof(float));
    rx->fft.rev = alloc(n * sizeof(uint16_t));
    rx->work2 = alloc(n * sizeof(lora_cf_t));
    rx->gather = alloc(4 * n * sizeof(int16_t));
    rx->ring = alloc(cfg->ring * sizeof(lora_s16_t));
    rx->mask = cfg->ring - 1;
    bool ok = rx->fft.tw && rx->fft.rev && rx->up && rx->work && rx->work2 && rx->mag && rx->iup && rx->iup2 &&
              rx->ifft_w && rx->irev && rx->ia && rx->ib && rx->gather && rx->sums && rx->total && rx->ring;
    for (int i = 0; i < SLOTS; i++) {
        rx->slot[i].down = alloc(n * sizeof(float));
        ok = ok && rx->slot[i].down != NULL;
    }
    if (!ok) {
        // Tried again later (another profile, the replay): nothing may stay taken meanwhile.
        lora_rx_delete(rx, release);
        return NULL;
    }
    setup(rx, cfg);
    return rx;
}

void lora_rx_config(lora_rx_t *rx, const lora_rx_cfg_t *cfg)
{
    if ((1 << cfg->sf) <= rx->max_n) {
        setup(rx, cfg);
    }
}

void lora_rx_reset(lora_rx_t *rx)
{
    for (int i = 0; i < SLOTS; i++) {
        rx->slot[i].state = IDLE;
        rx->slot[i].grid_until = -1;
        rx->slot[i].pkt.start = 0;
    }
    rx->next = rx->head;
    rx->row = 0;
    memset(rx->sums, 0, (size_t)SUM_WINDOWS * 2 * (size_t)rx->n * sizeof(uint16_t));
    memset(rx->total, 0, 2 * (size_t)rx->n * sizeof(uint32_t));
}

void lora_rx_put(lora_rx_t *rx, const lora_s16_t *s, size_t n)
{
    while (n > 0) {
        const size_t at = (size_t)(rx->head & rx->mask);
        size_t k = (size_t)rx->mask + 1 - at;
        k = k < n ? k : n;
        memcpy(rx->ring + at, s, k * sizeof(*s));
        rx->head += k;
        s += k;
        n -= k;
    }
}

// n samples, one per chip, from the sample position t (with a fraction) onwards; cubic interpolation.
static void fetch(const lora_rx_t *rx, double t, lora_cf_t *out)
{
    const double whole = floor(t);
    const float m = (float)(t - whole);
    const uint64_t at = (uint64_t)whole;
    const float c0 = -m * (m - 1) * (m - 2) / 6;
    const float c1 = (m + 1) * (m - 1) * (m - 2) / 2;
    const float c2 = -(m + 1) * m * (m - 2) / 2;
    const float c3 = (m + 1) * m * (m - 1) / 6;
    const lora_s16_t *r = rx->ring;
    const uint64_t mask = rx->mask;
    for (int i = 0; i < rx->n; i++) {
        const uint64_t p = at + (uint64_t)(i * LORA_OS);
        const lora_s16_t a = r[(p - 1) & mask];
        const lora_s16_t b = r[p & mask];
        const lora_s16_t c = r[(p + 1) & mask];
        const lora_s16_t d = r[(p + 2) & mask];
        out[i].re = c0 * a.re + c1 * b.re + c2 * c.re + c3 * d.re;
        out[i].im = c0 * a.im + c1 * b.im + c2 * c.im + c3 * d.im;
    }
}

static float energy(const lora_cf_t *x, int n)
{
    float e = 1e-3f;
    for (int i = 0; i < n; i++) {
        e += power(x[i]);
    }
    return e;
}

// Mean power of the preamble's tone over the last windows of a slot that waits for the sync word.
static float recent(const slot_t *s, int windows)
{
    float sum = 0;
    int n = 0;
    for (; n < windows && n < s->k; n++) {
        const float p = s->pre_pow[(s->k - 1 - n) % PRE_HIST];
        sum += p > SUM_CAP ? SUM_CAP : p;
    }
    return n > 0 ? sum / (float)n : 0;
}

// Adds the powers of one transform to the running sums; first is the half bin of its bin 0. Returns
// the highest sum.
static uint32_t add_powers(const lora_rx_t *rx, const int16_t *x, int first, uint32_t scale, uint16_t *row, int *bin)
{
    const int n = rx->n;
    const unsigned mask = 2 * (unsigned)n - 1;
    const uint16_t *rev = rx->irev;
    uint32_t *total = rx->total;
    const uint32_t cap = (uint32_t)(SUM_CAP * SUM_ONE);
    uint32_t best = 0;
    for (int i = 0; i < n; i++) {
        const int re = x[2 * i];
        const int im = x[2 * i + 1];
        uint32_t p = (uint32_t)(((uint64_t)(uint32_t)(re * re + im * im) * scale) >> 32);
        p = p > cap ? cap : p;
        const unsigned f = (2u * rev[i] + (unsigned)first) & mask;
        const uint32_t t = total[f] + p - row[f];
        total[f] = t;
        row[f] = (uint16_t)p;
        if (t > best) {
            best = t;
            *bin = (int)f;
        }
    }
    return best;
}

// Looks at one symbol-long window of the stream and adds it to the running sums.
static void search(lora_rx_t *rx)
{
    const int n = rx->n;
    const int n2 = 2 * n;
    // Every other window starts half a chip later: whatever the sender's timing, half of the
    // windows then sample it well. The tone moves by one half-bin, which the sums undo.
    const int odd = (int)(rx->window & 1);
    const size_t at = (size_t)((rx->next + (uint64_t)odd) & rx->mask);
    const int16_t *x = (const int16_t *)(rx->ring + at);
    const size_t whole = (size_t)rx->mask + 1 - at;
    if (whole < (size_t)n2 + 8) {
        const size_t first = whole < (size_t)n2 ? whole : (size_t)n2;
        memcpy(rx->gather, x, first * sizeof(lora_s16_t));
        memcpy(rx->gather + 2 * first, rx->ring, ((size_t)n2 - first) * sizeof(lora_s16_t));
        x = rx->gather;
    }
    const uint32_t energy = lk_dechirp(x, rx->iup, rx->iup2, rx->ia, rx->ib, n) + 1;
    lk_fft(rx->ia, n, rx->ifft_w);
    lk_fft(rx->ib, n, rx->ifft_w);
    // |X|^2 / E of a transform that came out doubled and divided by n, in units of 1 / SUM_ONE:
    // P n^2 / 4 / (1024 energy) * SUM_ONE, as a fraction of 2^32.
    const uint64_t k = ((uint64_t)n * (uint64_t)n * SUM_ONE << 20) / energy;
    const uint32_t scale = k > UINT32_MAX ? UINT32_MAX : (uint32_t)k;
    uint16_t *row = rx->sums + rx->row * n2;
    int bin = 0;
    int bin2 = 0;
    uint32_t best = add_powers(rx, rx->ia, -odd, scale, row, &bin);
    const uint32_t best2 = add_powers(rx, rx->ib, 1 - odd, scale, row, &bin2);
    if (best2 > best) {
        best = best2;
        bin = bin2;
    }
    rx->row = (rx->row + 1) % SUM_WINDOWS;
    const uint64_t window = rx->next;
    rx->window++;
    rx->stat.windows++;
    rx->next += (uint64_t)(n * LORA_OS);
    if (best < (uint32_t)(SUM_LIMIT * SUM_ONE)) {
        return;
    }
    // A strong tone fills its neighbours up to the cap too: the power in this window tells which
    // of them it is.
    const int around = bin;
    int top = 0;
    for (int i = 0; i < n2; i++) {
        const int16_t *v = i < n ? rx->ia + 2 * i : rx->ib + 2 * (i - n);
        const int f = (2 * rx->irev[i & (n - 1)] + (i < n ? 0 : 1) - odd) & (n2 - 1);
        const int p = v[0] * v[0] + v[1] * v[1];
        if (((f - around + 5) & (n2 - 1)) <= 10 && p > top) {
            top = p;
            bin = f;
        }
    }
    // A preamble's tone is its timing plus its carrier error. As if the carrier were right, the
    // symbol started this many samples before the window:
    double start = (double)window - bin * LORA_OS / 2.0;
    const double period = n * LORA_OS;
    const double grid = fmod(start, period);
    for (int i = 0; i < SLOTS; i++) {
        const slot_t *s = &rx->slot[i];
        double d = fabs(grid - s->grid);
        d = d > period / 2 ? period - d : d;
        if (d <= 4 * LORA_OS && (s->state == SYNC || start < s->grid_until)) {
            return;                             // already followed
        }
    }
    rx->stat.candidates++;
    slot_t *s = NULL;
    for (int i = 0; i < SLOTS && s == NULL; i++) {
        s = rx->slot[i].state == IDLE ? &rx->slot[i] : NULL;
    }
    if (s == NULL) {
        // All busy: take over the least likely of those still waiting for a sync word.
        float least = (float)best / (SUM_ONE * SUM_WINDOWS);
        for (int i = 0; i < SLOTS; i++) {
            slot_t *o = &rx->slot[i];
            if (o->state == SYNC && o->k > 0) {
                const float q = recent(o, 6);
                if (q < least) {
                    least = q;
                    s = o;
                }
            }
        }
        rx->stat.dropped++;
        if (s == NULL) {
            return;
        }
    }
    start -= period * (SUM_WINDOWS - 2);        // use the symbols that were already summed
    while (start < 4 || (rx->head > rx->mask && start < (double)(rx->head - rx->mask) + 4)) {
        start += period;
    }
    s->state = SYNC;
    s->t0 = start;
    s->grid = grid;
    s->period = period;
    s->k = 0;
    s->sync_score = 0;
    memset(s->s1, 0, sizeof(s->s1));
    memset(s->s2, 0, sizeof(s->s2));
    memset(s->down, 0, (size_t)n * sizeof(float));
}

// Value of the spectrum of x at the fractional bin f.
static lora_cf_t dft_at(const lora_cf_t *x, int n, float f)
{
    const lora_cf_t step = unit(-f / (float)n);
    lora_cf_t r = {1, 0};
    lora_cf_t sum = {0, 0};
    for (int i = 0; i < n; i++) {
        const lora_cf_t v = cmul(x[i], r);
        sum.re += v.re;
        sum.im += v.im;
        r = cmul(r, step);
    }
    return sum;
}

// Finds the maximum near the bin f, within two bins.
static float refine(const lora_cf_t *x, int n, float f)
{
    float top = -1;
    float at = f;
    for (int i = -4; i <= 4; i++) {
        const float p = power(dft_at(x, n, f + (float)i / 2));
        if (p > top) {
            top = p;
            at = f + (float)i / 2;
        }
    }
    for (float step = 0.25f; step > 0.05f; step /= 2) {
        const float lo = power(dft_at(x, n, at - step));
        const float hi = power(dft_at(x, n, at + step));
        const float den = lo - 2 * top + hi;
        float d = den < 0 ? 0.5f * (lo - hi) / den : lo > hi ? -1.0f : 1.0f;
        d = d > 1 ? 1 : d < -1 ? -1 : d;
        at += d * step;
        top = power(dft_at(x, n, at));
    }
    return at;
}

// The sync word ends with window last (its second down chirp). Works out carrier and timing.
static void synchronise(lora_rx_t *rx, slot_t *s, int last, int down_bin)
{
    const int n = rx->n;
    const int first = last - 3;                 // window of the first sync symbol
    const int have = first < PRE_USE ? first : PRE_USE;
    // From one preamble symbol to the next the phase turns by the carrier error in bins: its
    // fraction comes out very exactly.
    lora_cf_t turn = {0, 0};
    for (int i = first - have; i + 1 < first; i++) {
        const lora_cf_t a = s->pre[i % PRE_HIST];
        const lora_cf_t b = s->pre[(i + 1) % PRE_HIST];
        turn.re += b.re * a.re + b.im * a.im;
        turn.im += b.im * a.re - b.re * a.im;
    }
    const float frac = atan2f(turn.im, turn.re) / PI2;
    const int use = have < 8 ? have : 8;
    memset(rx->work, 0, (size_t)n * sizeof(lora_cf_t));
    for (int i = 0; i < use; i++) {
        fetch(rx, s->t0 + (first - use + i) * s->period, rx->work2);
        const lora_cf_t r = unit(-frac * (float)i);
        for (int j = 0; j < n; j++) {
            const lora_cf_t v = cmul(cmul(rx->work2[j], rx->up[j]), r);
            rx->work[j].re += v.re;
            rx->work[j].im += v.im;
        }
    }
    const float fu = refine(rx->work, n, 0);
    memset(rx->work, 0, (size_t)n * sizeof(lora_cf_t));
    for (int i = 0; i < 2; i++) {
        fetch(rx, s->t0 + (first + 2 + i) * s->period, rx->work2);
        const lora_cf_t r = unit(-frac * (float)i);
        for (int j = 0; j < n; j++) {
            const lora_cf_t down = {rx->up[j].re, -rx->up[j].im};
            const lora_cf_t v = cmul(cmul(rx->work2[j], down), r);
            rx->work[j].re += v.re;
            rx->work[j].im += v.im;
        }
    }
    const float fd = refine(rx->work, n, (float)(down_bin >= n / 2 ? down_bin - n : down_bin));
    const float c = frac + roundf((fu + fd) / 2 - frac);
    // Chips the window starts late. Taken from the up chirps alone: data symbols are up chirps, so
    // their tones then fall on whole bins even if c is one bin off.
    const float tau = fu - c;
    const float bin_hz = (float)rx->cfg.bw_hz / (float)n;
    const float cfo_hz = c * bin_hz;
    // The sender's chips come from the same crystal as its carrier.
    const double fast = (double)cfo_hz / rx->cfg.freq_hz - (double)rx->cfg.clock_ppm * 1e-6;
    s->t0 += first * s->period - (double)tau * LORA_OS;
    s->grid = fmod(s->t0 - (double)c * LORA_OS, n * LORA_OS);   // where the search sees this sender
    s->period = n * LORA_OS * (1.0 - fast);
    s->t0 += 4.25 * s->period;
    for (int i = 0; i < SLOTS; i++) {
        const slot_t *o = &rx->slot[i];
        if (o != s && o->pkt.start != 0 && fabs((double)o->pkt.start - s->t0) < 8 * LORA_OS) {
            s->state = IDLE;                    // the same packet, already followed by another slot
            return;
        }
    }
    s->cfo = c;
    s->err = 0;
    s->k = 0;
    s->nibs = 0;
    s->sig = 0;
    s->noise = 0;
    s->counted = 0;
    s->state = HEADER;
    s->grid_until = s->t0 + (SUM_WINDOWS + 1) * s->period;
    s->pkt.cfo_hz = cfo_hz;
    s->pkt.start = (uint64_t)s->t0;
    s->pkt.preamble = (uint16_t)first;
    s->symbols = 8;
    rx->stat.syncs++;
}

static void sync_step(lora_rx_t *rx, slot_t *s)
{
    const int n = rx->n;
    fetch(rx, s->t0 + s->k * s->period, rx->work2);
    const float e = 1.0f / energy(rx->work2, n);
    // Against the up chirp: preamble and sync word.
    for (int i = 0; i < n; i++) {
        rx->work[i] = cmul(rx->work2[i], rx->up[i]);
    }
    fft_run(&rx->fft, rx->work);
    const uint16_t *rev = rx->fft.rev;
    float p1 = 0;
    float p2 = 0;
    for (int i = 0; i < n; i++) {
        const int f = rev[i];
        if (f == 0) {
            s->pre[s->k % PRE_HIST] = rx->work[i];
            s->pre_pow[s->k % PRE_HIST] = power(rx->work[i]) * e;
        }
        const int d1 = (f - rx->sync1 + 1) & (n - 1);
        const int d2 = (f - rx->sync2[0] + 1) & (n - 1);
        const int d3 = (f - rx->sync2[1] + 1) & (n - 1);
        if (d1 <= 2 || d2 <= 2 || d3 <= 2) {
            const float p = power(rx->work[i]) * e;
            p1 = d1 <= 2 && p > p1 ? p : p1;
            p2 = (d2 <= 2 || d3 <= 2) && p > p2 ? p : p2;
        }
    }
    const int slot = s->k & 3;
    s->s1[slot] = p1 > SYNC_CAP ? SYNC_CAP : p1;
    s->s2[slot] = p2 > SYNC_CAP ? SYNC_CAP : p2;
    // Against the down chirp.
    for (int i = 0; i < n; i++) {
        rx->work[i] = cmul(rx->work2[i], (lora_cf_t){rx->up[i].re, -rx->up[i].im});
    }
    fft_run(&rx->fft, rx->work);
    float best = 0;
    int bin = 0;
    for (int i = 0; i < n; i++) {
        const int f = rev[i];
        float p = power(rx->work[i]) * e;
        p = p > SYNC_CAP ? SYNC_CAP : p;
        const float both = p + s->down[f];
        s->down[f] = p;
        if (both > best) {
            best = both;
            bin = f;
        }
    }
    const float word = s->s1[(s->k + 1) & 3] + s->s2[(s->k + 2) & 3];
    const float score = s->k >= 5 && best > DOWN_LIMIT && best + word > SYNC_LIMIT ? best + word : 0;
    if (s->sync_score > 0) {
        // One window may pass by chance next to the right one: the better of the two counts.
        if (score > s->sync_score) {
            synchronise(rx, s, s->k, bin);
        } else {
            synchronise(rx, s, s->k - 1, s->sync_bin);
        }
        return;
    }
    s->sync_score = score;
    s->sync_bin = bin;
    s->k++;
    if (s->k >= 8) {                            // the preamble faded away without a sync word
        if (recent(s, 8) < 1.9f || s->k > rx->cfg.max_preamble + 12) {
            s->state = IDLE;
            s->grid_until = s->t0 + s->k * s->period;
        }
    }
}

// Demodulates data symbol k into the soft bits of row i.
static void data_symbol(lora_rx_t *rx, slot_t *s, int i, bool reduced)
{
    const int n = rx->n;
    fetch(rx, s->t0 + s->k * s->period, rx->work2);
    const float e = energy(rx->work2, n);
    const lora_cf_t step = unit(-(s->cfo + s->err) / (float)n);
    lora_cf_t r = {1, 0};
    for (int j = 0; j < n; j++) {
        rx->work[j] = cmul(cmul(rx->work2[j], rx->up[j]), r);
        r = cmul(r, step);
    }
    fft_run(&rx->fft, rx->work);
    float top = 0;
    int peak = 0;
    for (int j = 0; j < n; j++) {
        const float p = power(rx->work[j]);
        const int f = rx->fft.rev[j];
        rx->mag[f] = p;
        if (p > top) {
            top = p;
            peak = f;
        }
    }
    // Where between two bins the tone really is: keeps up with a drifting sender.
    const float lo = sqrtf(rx->mag[(peak - 1) & (n - 1)]);
    const float hi = sqrtf(rx->mag[(peak + 1) & (n - 1)]);
    const float mid = sqrtf(top);
    if (top > 12.0f * e) {
        s->err += 0.08f * (hi - lo) / (mid + (hi > lo ? hi : lo));
    }
    const float sig = top / (float)n;           // energy of the tone within the window
    s->sig += sig;
    s->noise += e > sig ? e - sig : 0;
    s->counted++;
    const int m = reduced ? rx->cfg.sf - 2 : rx->cfg.sf;
    const int scale = reduced ? 4 : 1;
    float one[LORA_MAX_SF];
    float zero[LORA_MAX_SF];
    for (int b = 0; b < m; b++) {
        one[b] = 0;
        zero[b] = 0;
    }
    for (int v = 0; v < (1 << m); v++) {
        const float p = rx->mag[(v * scale + 1) & (n - 1)];
        const unsigned g = (unsigned)(v ^ (v >> 1));
        for (int b = 0; b < m; b++) {
            if ((g >> b) & 1) {
                one[b] = p > one[b] ? p : one[b];
            } else {
                zero[b] = p > zero[b] ? p : zero[b];
            }
        }
    }
    const float k = 1.0f / sqrtf(e);
    for (int b = 0; b < m; b++) {
        s->llr[i][b] = (sqrtf(one[b]) - sqrtf(zero[b])) * k;
    }
}

// Turns a block of 4 + cr symbols into m nibbles.
static void decode_block(slot_t *s, int m, int cr, uint8_t *out)
{
    for (int w = 0; w < m; w++) {
        float soft[8];
        for (int i = 0; i < 4 + cr; i++) {
            soft[i] = s->llr[i][((w - i) % m + m) % m];
        }
        float best = -1e30f;
        for (uint8_t c = 0; c < 16; c++) {
            const uint8_t word = code_word(c, cr);
            float q = 0;
            for (int i = 0; i < 4 + cr; i++) {
                q += (word >> i) & 1 ? soft[i] : -soft[i];
            }
            if (q > best) {
                best = q;
                out[w] = c;
            }
        }
    }
}

static void finish(lora_rx_t *rx, slot_t *s, lora_packet_cb cb, void *ctx)
{
    lora_packet_t *p = &s->pkt;
    for (int i = 0; i < p->len; i++) {
        p->data[i] = (uint8_t)(s->nib[2 * i] | (s->nib[2 * i + 1] << 4));
    }
    const uint8_t *c = s->nib + 2 * p->len;
    const uint16_t crc = (uint16_t)(c[0] | (c[1] << 4) | (c[2] << 8) | (c[3] << 12));
    whiten(p->data, p->len);
    p->crc_ok = crc16(p->data, p->len) == crc;
    const float n = (float)rx->n;
    const float noise = s->noise > 1e-6f ? s->noise : 1e-6f;
    p->snr_db = 10 * log10f(s->sig / noise);
    p->level_db = 10 * log10f(s->sig / ((float)s->counted * n) / 65536.0f + 1e-9f);
    p->end = (uint64_t)(s->t0 + s->symbols * s->period);
    rx->stat.packets += p->crc_ok;
    rx->stat.crc_errors += !p->crc_ok;
    s->state = IDLE;
    cb(p, ctx);
}

static void data_step(lora_rx_t *rx, slot_t *s, lora_packet_cb cb, void *ctx)
{
    const int sf = rx->cfg.sf;
    if (s->state == HEADER) {
        data_symbol(rx, s, s->k, true);
        if (++s->k < 8) {
            return;
        }
        uint8_t nib[LORA_MAX_SF];
        decode_block(s, sf - 2, 4, nib);
        const unsigned len = (unsigned)(nib[0] << 4 | nib[1]);
        const unsigned cr = nib[2] >> 1;
        const bool crc = nib[2] & 1;
        uint8_t want[5];
        header_nibbles(len, cr, crc, want);
        if (memcmp(want, nib, 5) != 0 || len < 4 || cr < 1 || cr > 4 || !crc) {
            s->state = IDLE;
            return;
        }
        rx->stat.headers++;
        s->pkt.len = (uint8_t)len;
        s->pkt.cr = (uint8_t)cr;
        s->symbols = 8 + data_symbols((uint8_t)sf, rx->cfg.bw_hz, (uint8_t)cr, len);
        s->nibs = sf - 2 - 5;
        memcpy(s->nib, nib + 5, (size_t)s->nibs);
        s->state = PAYLOAD;
    } else {
        const int rows = 4 + s->pkt.cr;
        const int row = (s->k - 8) % rows;
        data_symbol(rx, s, row, rx->ldro);
        s->k++;
        if (row == rows - 1) {
            const int m = sf - (rx->ldro ? 2 : 0);
            uint8_t nib[LORA_MAX_SF];
            decode_block(s, m, s->pkt.cr, nib);
            for (int i = 0; i < m && s->nibs < (int)sizeof(s->nib); i++) {
                s->nib[s->nibs++] = nib[i];
            }
        }
    }
    if (s->k >= s->symbols) {
        finish(rx, s, cb, ctx);
    }
}

void lora_rx_run(lora_rx_t *rx, lora_packet_cb cb, void *ctx)
{
    const int span = rx->n * LORA_OS;
    while (rx->next + (uint64_t)span + 4 <= rx->head) {
        search(rx);
        for (int i = 0; i < SLOTS; i++) {
            slot_t *s = &rx->slot[i];
            while (s->state != IDLE && s->t0 + s->k * s->period + span + 4 <= (double)rx->next) {
                if (s->state == SYNC) {
                    sync_step(rx, s);
                } else {
                    data_step(rx, s, cb, ctx);
                }
            }
        }
    }
}

uint64_t lora_rx_position(const lora_rx_t *rx)
{
    return rx->head;
}

bool lora_rx_busy(const lora_rx_t *rx)
{
    for (int i = 0; i < SLOTS; i++) {
        const slot_t *s = &rx->slot[i];
        // A slot that waits for a sync word may be following noise: there the mean power is 1.
        if (s->state == HEADER || s->state == PAYLOAD || (s->state == SYNC && s->k >= 2 && recent(s, 4) > 4.0f)) {
            return true;
        }
    }
    return false;
}

bool lora_rx_active(const lora_rx_t *rx, uint64_t *from, uint64_t *to)
{
    bool any = false;
    double lo = 0;
    double hi = 0;
    for (int i = 0; i < SLOTS; i++) {
        const slot_t *s = &rx->slot[i];
        if (s->state != HEADER && s->state != PAYLOAD) {
            continue;
        }
        const double a = s->t0 - (s->pkt.preamble + 4.25) * s->period;
        const double b = s->t0 + s->symbols * s->period;
        lo = !any || a < lo ? a : lo;
        hi = !any || b > hi ? b : hi;
        any = true;
    }
    if (any) {
        *from = lo > 0 ? (uint64_t)lo : 0;
        *to = (uint64_t)hi;
    }
    return any;
}

const lora_rx_stat_t *lora_rx_stat(const lora_rx_t *rx)
{
    return &rx->stat;
}
