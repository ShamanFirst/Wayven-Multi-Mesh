// Inner loops of lora_phy.c on 16-bit integers. On the ESP32-S3 they are vector code
// (lora_simd_s3.S, lora_fft_s3.S), elsewhere the plain C below gives the same numbers, which is
// what the host test runs. Buffers are aligned to 16 bytes.
#pragma once

#include <stdint.h>

// The plain versions, always there: they can be compared with the vector code.

static inline int16_t lk_sat(int64_t v)
{
    return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
}

static inline void lk_widen_c(const int8_t *in, int16_t *out, int blocks)
{
    for (int i = 0; i < 16 * blocks; i++) {
        out[i] = (int16_t)(in[i] * 256);
    }
}

// The rounded upper bytes.
static inline void lk_narrow_c(const int16_t *in, int8_t *out, int blocks)
{
    for (int i = 0; i < 16 * blocks; i++) {
        out[i] = (int8_t)(lk_sat((int64_t)in[i] + 128) >> 8);
    }
}

static inline void lk_halfband_c(const int16_t *x, int16_t *out, int blocks, const int16_t *h)
{
    for (int i = 0; i < 8 * blocks; i++) {
        int64_t s = (int64_t)h[12] * x[i + 22];
        for (int k = 0; k < 12; k++) {
            s += (int32_t)h[k] * x[i + 4 * k];
        }
        out[i] = lk_sat(s >> 15);
    }
}

static inline void lk_decimate_c(const int16_t *x, int16_t *out, int n, const int16_t *h)
{
    for (int i = 0; i < n; i++) {
        int64_t s = 0;
        for (int k = 0; k < 24; k++) {
            s += (int32_t)h[k] * x[4 * i + k];
        }
        out[2 * i] = (int16_t)(s >> 15);
    }
}

static inline uint32_t lk_dechirp_c(const int16_t *x, const int16_t *up, const int16_t *up2, int16_t *a, int16_t *b, int n)
{
    int64_t e = 0;
    for (int i = 0; i < n; i++) {
        const int re = x[4 * i];
        const int im = x[4 * i + 1];
        e += re * re + im * im;
        a[2 * i] = (int16_t)((re * up[2 * i] - im * up[2 * i + 1]) >> 14);
        a[2 * i + 1] = (int16_t)((re * up[2 * i + 1] + im * up[2 * i]) >> 14);
        b[2 * i] = (int16_t)((re * up2[2 * i] - im * up2[2 * i + 1]) >> 14);
        b[2 * i + 1] = (int16_t)((re * up2[2 * i + 1] + im * up2[2 * i]) >> 14);
    }
    return (uint32_t)(e >> 10);
}

static inline void lk_fft_c(int16_t *x, int n, const int16_t *w)
{
    int groups = 1;
    for (int half = n / 2; half > 0; half /= 2) {
        int16_t *a = x;
        for (int g = 0; g < groups; g++) {
            const int c = w[2 * g];
            const int s = w[2 * g + 1];
            int16_t *b = a + 2 * half;
            for (int i = 0; i < half; i++) {
                const int re = (c * b[2 * i] + s * b[2 * i + 1]) >> 16;
                const int im = (c * b[2 * i + 1] - s * b[2 * i]) >> 16;
                const int ar = (a[2 * i] * 32767) >> 16;
                const int ai = (a[2 * i + 1] * 32767) >> 16;
                a[2 * i] = (int16_t)(ar + re);
                a[2 * i + 1] = (int16_t)(ai + im);
                b[2 * i] = (int16_t)(ar - re);
                b[2 * i + 1] = (int16_t)(ai - im);
            }
            a = b + 2 * half;
        }
        groups *= 2;
    }
}

static inline void lk_fir_c(const int16_t *x, int16_t *out, int blocks, const int16_t *h, int taps)
{
    for (int i = 0; i < 8 * blocks; i++) {
        int64_t s = 0;
        for (int k = 0; k < taps; k++) {
            s += (int32_t)h[k] * x[i + 2 * k];
        }
        out[i] = lk_sat(s >> 15);
    }
}

static inline void lk_cmul_c(const int16_t *x, const int16_t *w, int16_t *out, int blocks)
{
    for (int i = 0; i < 4 * blocks; i++) {
        const int re = x[2 * i];
        const int im = x[2 * i + 1];
        out[2 * i] = (int16_t)((re * w[2 * i] - im * w[2 * i + 1]) >> 15);
        out[2 * i + 1] = (int16_t)((re * w[2 * i + 1] + im * w[2 * i]) >> 15);
    }
}

#if defined(ESP_PLATFORM)

// FIR with real taps over interleaved I, Q: 4 * blocks complex outputs, out[i] = sum of h[k] x[i + 2k]
// for k below taps, over 1 << 15, saturated. x is the oldest sample of the first output. h is read one
// entry past its taps.
void lk_fir(const int16_t *x, int16_t *out, int blocks, const int16_t *h, int taps);
// out = x w over 1 << 15 for 4 * blocks complex samples; w of magnitude 1 << 15 at most. The result
// must fit 16 bits (|x| below 23170).
void lk_cmul(const int16_t *x, const int16_t *w, int16_t *out, int blocks);

// 16 * blocks signed bytes to 16-bit values, multiplied by 256. in: any address; up to 16 bytes after
// its end are read too.
void lk_widen(const int8_t *in, int16_t *out, int blocks);
// And back: 16 * blocks values over 256, rounded.
void lk_narrow(const int16_t *in, int8_t *out, int blocks);
// Half-band filter over interleaved I, Q: 4 * blocks complex outputs. x is the oldest sample of the
// first output. h: the 12 taps at odd distances from the centre, then the centre one; sum 1 << 15.
void lk_halfband(const int16_t *x, int16_t *out, int blocks, const int16_t *h);
// 24-tap filter on real values, one output per 4 inputs. Outputs go to every other place of out.
void lk_decimate(const int16_t *x, int16_t *out, int n, const int16_t *h);
// a = x * up, b = x * up2 for every other complex sample of x; both twice as large. Returns the
// energy of the samples used, over 1024. n: samples used, a multiple of 4.
uint32_t lk_dechirp(const int16_t *x, const int16_t *up, const int16_t *up2, int16_t *a, int16_t *b, int n);

// FFT of n points in place: results over n, in bit-reversed order. w: cosine and sine of
// 2 pi i / n for i below n / 2, in bit-reversed order (lora_fft_s3.S).
void wv_fft2r_sc16(int16_t *x, int n, const int16_t *w);
#define lk_fft wv_fft2r_sc16

#else

#define lk_widen lk_widen_c
#define lk_narrow lk_narrow_c
#define lk_halfband lk_halfband_c
#define lk_decimate lk_decimate_c
#define lk_dechirp lk_dechirp_c
#define lk_fft lk_fft_c
#define lk_fir lk_fir_c
#define lk_cmul lk_cmul_c

#endif
