// Text that grows in PSRAM, with JSON strings. Short of memory it stops growing and sets bad.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *p;
    size_t len;
    size_t cap;
    bool bad;
} sbuf_t;

void sb_add(sbuf_t *b, const char *s);
void sb_mem(sbuf_t *b, const void *s, size_t n);
void sb_addf(sbuf_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sb_str(sbuf_t *b, const char *s);          // quoted and escaped
void sb_hex(sbuf_t *b, const void *d, size_t n);
void sb_free(sbuf_t *b);
