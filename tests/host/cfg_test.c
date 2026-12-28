// Host test of the device's settings at start: a new device is open, but one whose settings cannot be read must
// not become open, and nothing may be written over them.
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "dev_cfg.h"
#include "esp_err.h"
#include "mesh_store.h"

static dev_cfg_t s_flash; static size_t s_len; static bool s_idt; static int s_errors, s_writes;
bool mesh_store_missing(const char *key) { return strcmp(key, "idt") == 0 ? !s_idt : s_len == 0; }
size_t mesh_store_read(const char *key, void *buf, size_t cap) { if (s_errors > 0) { s_errors--; return 0; } const size_t n = s_len < cap ? s_len : cap; memcpy(buf, &s_flash, n); return n; }
bool mesh_store_write(const char *key, const void *d, size_t n) { s_writes++; memcpy(&s_flash, d, n); s_len = n; return true; }
int64_t esp_timer_get_time(void) { return 1; }
int esp_read_mac(uint8_t *m, int t) { memset(m, 0xAB, 6); return 0; }
uint32_t esp_random(void) { static uint32_t x = 12345; return x = x * 1664525u + 1013904223u; }
void esp_fill_random(void *p, size_t n) { memset(p, 0x5A, n); }

// Also in the page (app.js) and in the phone app (PasswordTest.kt).
static void passwords(void)
{
    static const char *const good[] = {"Haslo-123456", "aB3$efghijkl", "kV7m-Qp3x-Rt9d-We5u", "Ala ma 2 koty!", "~~~~~~~~~aA1", "Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1"};
    static const char *const bad[] = {"", "Aa1!", "Haslo-12345", "haslo-123456", "HASLO-123456", "Haslo-abcdef", "Haslo1234567", "Haslo 123456", "Has\xC5\x82o-123456", "Haslo-12345\t",
                                      "Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!Aa1!"};
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) if (!dev_pass_ok(good[i])) { printf("refused: %s\n", good[i]); assert(0); }
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) if (dev_pass_ok(bad[i])) { printf("taken: %s\n", bad[i]); assert(0); }
}

static dev_cfg_t load(void) { dev_cfg_t c; s_writes = 0; dev_cfg_load(); dev_cfg_get(&c); return c; }
static void closed(const dev_cfg_t *c) { assert(strlen(c->pin) == 16 && c->setup_done && s_writes == 0 && c->country[0] == '\0'); }
int main(void)
{
    passwords();
    dev_cfg_t c = load(); assert(c.pin[0] == '\0' && !c.setup_done && s_writes == 1 && s_len == sizeof(c));       // new
    strcpy(c.pin, "2580"); strcpy(c.country, "PL"); c.setup_done = true; c.share_min = 60; assert(dev_cfg_set(&c)); s_idt = true;
    c = load(); assert(strcmp(c.pin, "2580") == 0 && c.share_min == 60 && s_writes == 0);
    s_len = offsetof(dev_cfg_t, pos_time); c = load(); assert(strcmp(c.pin, "2580") == 0 && c.share_min == 0 && s_writes == 0);     // of an older program
    s_len = sizeof(c) + 40; c = load(); assert(strcmp(c.pin, "2580") == 0 && s_writes == 0);                     // of a newer one
    s_len = sizeof(c); s_errors = 2; c = load(); assert(strcmp(c.pin, "2580") == 0 && s_writes == 0);            // the third attempt succeeds
    s_errors = 3; c = load(); closed(&c); char first[17]; strcpy(first, c.pin);
    s_errors = 3; c = load(); closed(&c); assert(strcmp(first, c.pin) != 0);                                     // nobody can know it
    s_flash.format = 9; c = load(); closed(&c); s_flash.format = 1;
    s_len = 0; c = load(); closed(&c);                                                                          // lost, but the identity is there
    s_len = sizeof(c); c = load(); assert(strcmp(c.pin, "2580") == 0);                                           // the next start reads them again
    c.wifi_off = true; assert(dev_cfg_set(&c)); c = load(); assert(c.wifi_off && !c.bt_off);                      // one of the two may be off
    c.bt_off = true; assert(dev_cfg_set(&c)); c = load(); assert(!c.wifi_off && c.bt_off);                       // never both, whatever is stored
    s_len = offsetof(dev_cfg_t, bt_off); c = load(); assert(!c.wifi_off && !c.bt_off);                           // of a program before Bluetooth
    printf("cfg: ok, unreadable settings stay closed and are kept, Wi-Fi and Bluetooth are never both off, weak passwords are refused\n");
}
