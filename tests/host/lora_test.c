// Host test of the software LoRa receivers (firmware/components/lora) on simulated packets.
//   lora_test             the checks of tests/host/run.sh
//   lora_test rates N     how many of N packets each profile receives against noise
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lora_phy.h"

#define RATE   500000
#define CENTRE 869525000

typedef struct {
    uint8_t sf;
    uint32_t bw, freq;
    uint8_t sync, cr;
    uint16_t pre;
} net_t;
static const net_t MC = {8, 62500, 869618000, 0x12, 4, 32};

static net_t mt(int sf)
{
    return (net_t){(uint8_t)sf, 250000, CENTRE, 0x2B, 1, 16};
}

static uint64_t s_seed = 88172645463325252ULL;
static double rnd(void)
{
    s_seed ^= s_seed << 13;
    s_seed ^= s_seed >> 7;
    s_seed ^= s_seed << 17;
    return (double)(s_seed >> 11) / 9007199254740992.0;
}
static double gauss(void) { return sqrt(-2 * log(1 - rnd())) * cos(2 * M_PI * rnd()); }

static void *take(size_t bytes) { return aligned_alloc(64, (bytes + 63) & ~(size_t)63); }

// Adds a packet to the mixture z: amplitude, first sample, carrier error with the clock error of the
// same crystal. Returns its length in samples.
static size_t add_packet(double *z, size_t pairs, net_t net, const uint8_t *data, size_t len, double amp, double start, double cfo_hz)
{
    static uint16_t sym[8192];
    const int n = 1 << net.sf;
    const size_t count = lora_encode(net.sf, net.bw, net.cr, data, len, sym, 8192);
    const double chips = net.bw * (1 + cfo_hz / net.freq) / RATE;
    const double f0 = (double)((int)net.freq - CENTRE) + cfo_hz;
    const double total = (net.pre + 4.25 + (double)count) * n;
    const int b = (net.sync & 15) * 8;
    const int sync[2] = {(net.sync >> 4) * 8, b >= 64 ? (b + 128) % n : b};
    const double phase0 = rnd();
    const double p0 = (net.pre + 2) * n;
    for (size_t i = (size_t)ceil(start); z != NULL && i < pairs; i++) {
        const double c = ((double)i - start) * chips;
        if (c >= total) {
            break;
        }
        double turns;
        if (c >= p0 && c < p0 + 2.25 * n) {
            const double t = fmod(c - p0, n);
            turns = -t * (t / n - 1) / 2;
        } else {
            const double d = c - p0 - 2.25 * n;
            const int s = c < net.pre * n ? 0 : c < p0 ? sync[(int)(c / n) - net.pre] : sym[(size_t)(d / n)];
            const double t = fmod(c < p0 ? c : d, n);
            turns = t * (t / n - 1) / 2 + t * s / n - (t > n - s ? t - (n - s) : 0);
        }
        const double ph = 2 * M_PI * (phase0 + turns + f0 * ((double)i - start) / RATE);
        z[2 * i] += amp * cos(ph);
        z[2 * i + 1] += amp * sin(ph);
    }
    return (size_t)(total / chips) + 1;
}

typedef struct {
    const uint8_t *data;
    size_t len;
    int good, wrong;
} want_t;

static void got(const lora_packet_t *p, void *ctx)
{
    want_t *w = ctx;
    if (p->crc_ok) {
        const bool same = p->len == w->len && memcmp(p->data, w->data, p->len) == 0;
        w->good += same;
        w->wrong += !same;
    }
}

static lora_rx_t *receiver(net_t net, bool shared, uint32_t ring)
{
    const lora_rx_cfg_t cfg = {.sf = net.sf, .bw_hz = net.bw, .freq_hz = net.freq, .sync_word = net.sync,
                               .max_preamble = (uint16_t)(net.pre + 16), .ring = ring, .shared = shared};
    return lora_rx_new(&cfg, take, free);
}

// Noise of 12 steps rms in the whole 500 kHz, the packets as given, through the front ends as on the
// device: two Meshtastic receivers on one ring, MeshCore with its own.
typedef struct {
    net_t net;
    double snr;                 // in the net's own bandwidth
    double at_s;
    double cfo;
    size_t len;
    uint8_t data[255];
} frame_t;

#define RING (1u << 17)
static int s_wrong;

static void run(frame_t *f, int frames, int sf1, int sf2, int late, int *good)
{
    size_t pairs = 0;
    for (int i = 0; i < frames; i++) {
        for (size_t k = 0; k < f[i].len; k++) {
            f[i].data[k] = (uint8_t)(rnd() * 256);
        }
        const size_t end = (size_t)(f[i].at_s * RATE) + add_packet(NULL, 0, f[i].net, f[i].data, f[i].len, 0, 0, 0);
        pairs = end > pairs ? end : pairs;
    }
    pairs = (pairs + 8 * (2u << (sf1 > sf2 ? sf1 : sf2)) + 20000 + 255) / 256 * 256;
    double *z = calloc(2 * pairs, sizeof(double));
    const double noise = 12;
    for (int i = 0; i < frames; i++) {
        const double amp = noise * sqrt(2 * f[i].net.bw / (double)RATE) * pow(10, f[i].snr / 20);
        add_packet(z, pairs, f[i].net, f[i].data, f[i].len, amp, f[i].at_s * RATE + rnd(), f[i].cfo);
    }
    int8_t *iq = take(2 * pairs);
    for (size_t i = 0; i < 2 * pairs; i++) {
        const double v = round(z[i] + noise * gauss());
        iq[i] = (int8_t)(v > 127 ? 127 : v < -128 ? -128 : v);
    }
    free(z);
    static lora_fe_t fe __attribute__((aligned(16)));
    static lora_fe_t fe_mc __attribute__((aligned(16)));
    static lora_s16_t out[LORA_FE_BLOCK] __attribute__((aligned(16)));
    lora_fe_init(&fe, RATE, 0, 250000);
    lora_fe_init(&fe_mc, RATE, (int32_t)MC.freq - CENTRE, MC.bw);
    lora_s8_t *ring = take(RING * sizeof(*ring));
    lora_rx_t *rx[3] = {receiver(mt(sf1), true, RING), sf2 ? receiver(mt(sf2), true, RING) : NULL, receiver(MC, false, 1u << 14)};
    want_t w[3] = {0};
    for (int i = 0; i < frames; i++) {
        const int k = f[i].net.sync == MC.sync ? 2 : f[i].net.sf == sf1 ? 0 : 1;
        w[k].data = f[i].data;
        w[k].len = f[i].len;
    }
    uint64_t head = 0;
    for (int i = 0; i < 2; i++) {
        if (rx[i] != NULL) {
            lora_rx_share(rx[i], ring, RING);
        }
    }
    for (size_t at = 0; at < pairs; at += 256) {
        size_t n = lora_fe_run(&fe, iq + 2 * at, 256, out);
        lora_ring_put(ring, RING, head, out, n);
        head += n;
        lora_rx_take(rx[0], head);
        lora_rx_run(rx[0], got, &w[0]);
        // The second receiver is behind: it reads what the first one is about to overwrite.
        if (rx[1] != NULL && head > (uint64_t)late && (at / 256) % 8 == 7) {
            lora_rx_take(rx[1], at + 256 >= pairs ? head : head - (uint64_t)late);
            lora_rx_run(rx[1], got, &w[1]);
        }
        n = lora_fe_run(&fe_mc, iq + 2 * at, 256, out);
        lora_rx_put(rx[2], out, n);
        lora_rx_run(rx[2], got, &w[2]);
    }
    for (int i = 0; i < 3; i++) {
        good[i] += w[i].good;
        s_wrong += w[i].wrong;
        lora_rx_delete(rx[i], free);
    }
    free(ring);
    free(iq);
}

static double any(double hz) { return (2 * rnd() - 1) * hz; }

static int alone(int sf, double snr, size_t len, double cfo, int n)
{
    int good[3] = {0};
    for (int i = 0; i < n; i++) {
        frame_t f = {.net = sf ? mt(sf) : MC, .snr = snr, .at_s = 0.02 + 0.02 * rnd(), .cfo = any(cfo), .len = len};
        run(&f, 1, sf ? sf : 8, 0, 0, good);
    }
    return good[sf ? 0 : 2];
}

static void check(const char *what, int have, int least, int of)
{
    printf("%-64s %3d of %d%s\n", what, have, of, have < least ? "  TOO FEW" : "");
    if (have < least) {
        exit(1);
    }
}

int main(int argc, char **argv)
{
    // Where nine of ten packets of 40 bytes get through, found with the rates below.
    static const struct { int sf; double limit; } P[] = {{7, -8}, {8, -10.5}, {9, -13}, {10, -15.5}, {11, -18}, {0, -10.5}};
    if (argc == 3) {
        const int n = atoi(argv[2]);
        for (size_t i = 0; i < 6; i++) {
            printf("%s%-2d", P[i].sf ? "SF" : "MC", P[i].sf ? P[i].sf : 8);
            for (double d = -3; d <= 2; d += 1) {
                printf("  %6.1f dB %3d%%", P[i].limit + d, 100 * alone(P[i].sf, P[i].limit + d, 40, 4000, n) / n);
            }
            printf("\n");
        }
        return 0;
    }
    char t[120];
    for (size_t i = 0; i < 6; i++) {
        snprintf(t, sizeof(t), "%s SF%d at %.1f dB, 40 bytes", P[i].sf ? "Meshtastic" : "MeshCore", P[i].sf ? P[i].sf : 8, P[i].limit + 1.5);
        check(t, alone(P[i].sf, P[i].limit + 1.5, 40, 4000, 20), 17, 20);
        snprintf(t, sizeof(t), "%s SF%d at 5 dB, 230 bytes, carrier up to 9 kHz off", P[i].sf ? "Meshtastic" : "MeshCore", P[i].sf ? P[i].sf : 8);
        check(t, alone(P[i].sf, 5, 230, P[i].sf ? 9000 : 4000, 8), 8, 8);
        snprintf(t, sizeof(t), "%s SF%d at 18 dB: the samples reach their limits", P[i].sf ? "Meshtastic" : "MeshCore", P[i].sf ? P[i].sf : 8);
        check(t, alone(P[i].sf, 18, 60, 4000, 6), 6, 6);
    }
    // Two profiles and MeshCore on the air at the same moment; the second receiver 32000 samples late.
    for (int a = 7; a <= 11; a++) {
        for (int b = 7; b <= 11; b++) {
            if (a == b) {
                continue;
            }
            int good[3] = {0};
            for (int i = 0; i < 5; i++) {
                frame_t f[3] = {{.net = mt(a), .snr = 2, .at_s = 0.02 + 0.3 * rnd(), .cfo = any(3000), .len = 40},
                                {.net = mt(b), .snr = 2, .at_s = 0.02 + 0.3 * rnd(), .cfo = any(3000), .len = 40},
                                {.net = MC, .snr = 6, .at_s = 0.02 + 0.3 * rnd(), .cfo = any(3000), .len = 40}};
                run(f, 3, a, b, 32000 - 32000 % 256, good);
            }
            snprintf(t, sizeof(t), "SF%d + SF%d + MeshCore at once", a, b);
            check(t, good[0] + good[1] + good[2], 14, 15);
        }
    }
    printf("packets with a good checksum and wrong bytes: %d\n", s_wrong);
    return s_wrong != 0;
}
