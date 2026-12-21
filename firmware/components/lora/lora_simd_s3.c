// ESP32-S3 side of lora_simd.h: vector code where the buffers are aligned to 16 bytes, plain C otherwise.
// Both give the same numbers.
#include "lora_simd.h"

void s3_fft(int16_t *x, int n, const int16_t *w);
void s3_fir8(const int16_t *x, int16_t *out, int blocks, const int16_t *h, int taps, int step_bytes, int centre);
void s3_widen(const int8_t *in, int16_t *out, int blocks);
void s3_narrow(const int16_t *in, int8_t *out, int blocks, const int16_t *half);
void s3_decimate(const int16_t *x, int16_t *out, int n, const int16_t *h);
uint32_t s3_dechirp(const int16_t *x, const int16_t *up, const int16_t *up2, int16_t *a, int16_t *b, int n);
void s3_cmul(const int16_t *x, const int16_t *w, int16_t *out, int blocks);

#define ALIGNED(p) (((uintptr_t)(p) & 15) == 0)

void lk_widen(const int8_t *in, int16_t *out, int blocks)
{
    if (ALIGNED(out)) {
        s3_widen(in, out, blocks);
    } else {
        lk_widen_c(in, out, blocks);
    }
}

void lk_narrow(const int16_t *in, int8_t *out, int blocks)
{
    if (ALIGNED(in) && ALIGNED(out)) {
        static const int16_t half = 128;
        s3_narrow(in, out, blocks, &half);
    } else {
        lk_narrow_c(in, out, blocks);
    }
}

void lk_halfband(const int16_t *x, int16_t *out, int blocks, const int16_t *h)
{
    if (ALIGNED(out)) {
        s3_fir8(x, out, blocks, h, 12, 8, 44);      // the centre tap is 22 values (44 bytes) in
    } else {
        lk_halfband_c(x, out, blocks, h);
    }
}

void lk_decimate(const int16_t *x, int16_t *out, int n, const int16_t *h)
{
    if (ALIGNED(h)) {
        s3_decimate(x, out, n, h);
    } else {
        lk_decimate_c(x, out, n, h);
    }
}

uint32_t lk_dechirp(const int16_t *x, const int16_t *up, const int16_t *up2, int16_t *a, int16_t *b, int n)
{
    if (ALIGNED(up) && ALIGNED(up2) && ALIGNED(a) && ALIGNED(b)) {
        return s3_dechirp(x, up, up2, a, b, n);
    }
    return lk_dechirp_c(x, up, up2, a, b, n);
}

void lk_fir(const int16_t *x, int16_t *out, int blocks, const int16_t *h, int taps)
{
    if (ALIGNED(out)) {
        s3_fir8(x, out, blocks, h, taps, 4, 0);
    } else {
        lk_fir_c(x, out, blocks, h, taps);
    }
}

void lk_cmul(const int16_t *x, const int16_t *w, int16_t *out, int blocks)
{
    if (ALIGNED(out)) {
        s3_cmul(x, w, out, blocks);
    } else {
        lk_cmul_c(x, w, out, blocks);
    }
}

void wv_fft2r_sc16(int16_t *x, int n, const int16_t *w)
{
    s3_fft(x, n, w);
}
