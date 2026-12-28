#include "lora_limit.h"

#include <string.h>

#define LOUD    1.6f            // times the usual power: below nothing changes, noise alone loses 0.04 dB
#define BEGIN   32              // stretches averaged at the start, before anything is turned down
#define SLOW    (LORA_LIMIT_N / 1024.0f)        // the usual power follows within 8 ms at 125 kS/s

size_t lora_limit(lora_limit_t *l, const lora_s16_t *in, size_t n, lora_s16_t *out)
{
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        l->next[l->n++] = in[i];
        if (l->n < LORA_LIMIT_N) {
            continue;
        }
        l->n = 0;
        float p = 0;
        for (int j = 0; j < LORA_LIMIT_N; j++) {
            p += (float)l->next[j].re * l->next[j].re + (float)l->next[j].im * l->next[j].im;
        }
        p /= LORA_LIMIT_N;
        if (l->begun < BEGIN) {
            // The front end's first samples are nearly nothing: taken as the usual power, they held the
            // channel down for a tenth of a second.
            l->usual += (p + 1 - l->usual) / (float)++l->begun;
        }
        const float around = (l->before + 2 * l->now + p) / 4;
        const float most = LOUD * l->usual;
        const float w = around > most && l->begun == BEGIN ? most / around : 1;
        l->usual += ((p < 2 * l->usual ? p : 2 * l->usual) - l->usual) * SLOW;
        l->before = l->now;
        l->now = p;
        for (int j = 0; j < LORA_LIMIT_N; j++, k++) {
            out[k].re = w < 1 ? (int16_t)(l->held[j].re * w) : l->held[j].re;
            out[k].im = w < 1 ? (int16_t)(l->held[j].im * w) : l->held[j].im;
        }
        memcpy(l->held, l->next, sizeof(l->held));
    }
    return k;
}
