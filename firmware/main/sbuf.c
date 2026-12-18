#include "sbuf.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"

static bool room(sbuf_t *b, size_t n)
{
    if (b->bad) {
        return false;
    }
    if (b->len + n + 1 > b->cap) {
        // Twice as much while small, then in steps: the long node list must not ask for a piece of
        // PSRAM that is no longer free in one part.
        size_t cap = b->cap < 1024 ? 2048 : b->cap;
        while (cap < b->len + n + 1) {
            cap += cap < 65536 ? cap : 32768;
        }
        char *p = heap_caps_realloc(b->p, cap, MALLOC_CAP_SPIRAM);
        if (p == NULL) {
            b->bad = true;
            return false;
        }
        b->p = p;
        b->cap = cap;
    }
    return true;
}

void sb_mem(sbuf_t *b, const void *s, size_t n)
{
    if (room(b, n)) {
        memcpy(b->p + b->len, s, n);
        b->len += n;
        b->p[b->len] = '\0';
    }
}

void sb_add(sbuf_t *b, const char *s)
{
    sb_mem(b, s, strlen(s));
}

void sb_addf(sbuf_t *b, const char *fmt, ...)
{
    char t[320];
    va_list v;
    va_start(v, fmt);
    const int n = vsnprintf(t, sizeof(t), fmt, v);
    va_end(v);
    if (n < 0 || n >= (int)sizeof(t)) {
        b->bad = true;
        return;
    }
    sb_mem(b, t, (size_t)n);
}

void sb_str(sbuf_t *b, const char *s)
{
    sb_add(b, "\"");
    for (const char *p = s; *p != '\0'; p++) {
        const unsigned char c = (unsigned char)*p;
        char t[8];
        if (c == '"' || c == '\\') {
            t[0] = '\\';
            t[1] = (char)c;
            sb_mem(b, t, 2);
        } else if (c < 0x20) {
            snprintf(t, sizeof(t), "\\u%04x", c);
            sb_add(b, t);
        } else {
            sb_mem(b, p, 1);
        }
    }
    sb_add(b, "\"");
}

void sb_hex(sbuf_t *b, const void *d, size_t n)
{
    static const char hex[] = "0123456789abcdef";
    const uint8_t *p = d;
    sb_add(b, "\"");
    for (size_t i = 0; i < n; i++) {
        const char t[2] = {hex[p[i] >> 4], hex[p[i] & 15]};
        sb_mem(b, t, 2);
    }
    sb_add(b, "\"");
}

void sb_free(sbuf_t *b)
{
    free(b->p);
    *b = (sbuf_t){0};
}
