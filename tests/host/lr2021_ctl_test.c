// Host test of lr2021_ctl.c. A fake bus records every call and can fail any one of them.
// The expected bytes follow the command formats of the radio, they are not taken from the module.
// The module logs to stdout, which goes to a file here so that the test can read it. Results go to stderr.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lr2021.h"
#include "lr2021_bus.h"
#include "lr2021_ctl.h"

#define LOG_FILE  "ctl_test.log"
#define MAX_CALLS 32
#define COUNT(a)  (sizeof(a) / sizeof((a)[0]))

#define CHECK(cond) check((cond), #cond, __LINE__)

static int s_checks;

static void check(bool ok, const char *text, int line)
{
    s_checks++;
    if (!ok) {
        fprintf(stderr, "FAILED line %d: %s\n", line, text);
        remove(LOG_FILE);
        exit(1);
    }
}

// --- Fake bus ---

typedef enum { SEND, CHECKED, QUERY } kind_t;

typedef struct {
    kind_t kind;
    uint16_t opcode;
    size_t n;
    uint8_t args[LR_BUS_MAX];
    size_t m;               // length of the answer, queries only
    uint32_t answer;        // what the fake radio answers, queries only
} call_t;

static call_t s_calls[MAX_CALLS];
static size_t s_count;
static const call_t *s_script;      // expected calls, here only the source of the answers
static size_t s_script_len;
static size_t s_fail_at;            // index of the call that fails
static esp_err_t s_fail_with;       // ESP_OK: none fails

static void bus_reset(const call_t *script, size_t len, size_t fail_at, esp_err_t fail_with)
{
    memset(s_calls, 0, sizeof(s_calls));
    s_count = 0;
    s_script = script;
    s_script_len = len;
    s_fail_at = fail_at;
    s_fail_with = fail_with;
}

static esp_err_t record(kind_t kind, uint16_t opcode, const uint8_t *args, size_t n, size_t m)
{
    CHECK(s_count < MAX_CALLS);
    CHECK(n <= LR_BUS_MAX && m <= LR_BUS_MAX);
    CHECK(n == 0 || args != NULL);
    call_t *c = &s_calls[s_count];
    c->kind = kind;
    c->opcode = opcode;
    c->n = n;
    c->m = m;
    if (n > 0) {
        memcpy(c->args, args, n);
    }
    bool fails = s_fail_with != ESP_OK && s_count == s_fail_at;
    s_count++;
    return fails ? s_fail_with : ESP_OK;
}

esp_err_t lr_bus_send(uint16_t opcode, const uint8_t *args, size_t n)
{
    return record(SEND, opcode, args, n, 0);
}

esp_err_t lr_bus_send_checked(uint16_t opcode, const uint8_t *args, size_t n)
{
    return record(CHECKED, opcode, args, n, 0);
}

esp_err_t lr_bus_query(uint16_t opcode, const uint8_t *args, size_t n, uint8_t *answer, size_t m)
{
    size_t index = s_count;
    esp_err_t err = record(QUERY, opcode, args, n, m);
    CHECK(answer != NULL);
    // A failed transfer may leave rubbish behind, which must not reach the caller.
    memset(answer, 0xA5, m);
    if (err == ESP_OK && index < s_script_len && m == 4) {
        uint32_t v = s_script[index].answer;
        answer[0] = (uint8_t)(v >> 24);
        answer[1] = (uint8_t)(v >> 16);
        answer[2] = (uint8_t)(v >> 8);
        answer[3] = (uint8_t)v;
    }
    return err;
}

// The first `count` expected calls happened, and nothing else.
static void check_calls(const call_t *expected, size_t count)
{
    CHECK(s_count == count);
    for (size_t i = 0; i < count; i++) {
        CHECK(s_calls[i].kind == expected[i].kind);
        CHECK(s_calls[i].opcode == expected[i].opcode);
        CHECK(s_calls[i].n == expected[i].n);
        CHECK(s_calls[i].m == expected[i].m);
        CHECK(memcmp(s_calls[i].args, expected[i].args, expected[i].n) == 0);
    }
}

// --- Captured log ---

static long s_log_start;

static void log_begin(void)
{
    CHECK(fflush(stdout) == 0);
    CHECK(fseek(stdout, 0, SEEK_END) == 0);
    s_log_start = ftell(stdout);
    CHECK(s_log_start >= 0);
}

// Copies what was logged since log_begin() and returns the number of lines.
static int log_take(char *text, size_t size)
{
    CHECK(fflush(stdout) == 0);
    CHECK(fseek(stdout, s_log_start, SEEK_SET) == 0);
    size_t got = fread(text, 1, size - 1, stdout);
    text[got] = '\0';
    CHECK(fseek(stdout, 0, SEEK_END) == 0);
    int lines = 0;
    for (size_t i = 0; i < got; i++) {
        lines += text[i] == '\n';
    }
    return lines;
}

// --- Single commands ---

static const esp_err_t ERRORS[] = {ESP_FAIL, ESP_ERR_TIMEOUT, ESP_ERR_INVALID_RESPONSE, ESP_ERR_INVALID_SIZE, 0x7ABC};

static void test_set_frequency(void)
{
    const call_t expected[] = {{CHECKED, 0x0200, 4, {0x33, 0xCD, 0x7A, 0x1E}, 0, 0}};   // 869 104 158 Hz
    bus_reset(expected, 1, 0, ESP_OK);
    CHECK(lr_ctl_set_frequency(0x33CD7A1E) == ESP_OK);
    check_calls(expected, 1);

    for (size_t e = 0; e < COUNT(ERRORS); e++) {
        bus_reset(expected, 1, 0, ERRORS[e]);
        CHECK(lr_ctl_set_frequency(0x33CD7A1E) == ERRORS[e]);
        check_calls(expected, 1);
    }
}

static void test_calibrate(void)
{
    static const struct {
        uint32_t hz;
        uint8_t high, low;
    } cases[] = {
        {868000000, 0x00, 0xD9},    // 217 exactly
        {867999999, 0x00, 0xD8},    // just below: rounded down
        {871999999, 0x00, 0xD9},
        {433920000, 0x00, 0x6C},    // 108.48
        {2400000000u, 0x02, 0x58},  // 600: needs both bytes
        {UINT32_MAX, 0x04, 0x31},   // 1073
    };
    for (size_t i = 0; i < COUNT(cases); i++) {
        const call_t expected[] = {{CHECKED, 0x0123, 6, {cases[i].high, cases[i].low, 0, 0, 0, 0}, 0, 0}};
        bus_reset(expected, 1, 0, ESP_OK);
        CHECK(lr_ctl_calibrate_front_end(cases[i].hz) == ESP_OK);
        check_calls(expected, 1);

        for (size_t e = 0; e < COUNT(ERRORS); e++) {
            bus_reset(expected, 1, 0, ERRORS[e]);
            CHECK(lr_ctl_calibrate_front_end(cases[i].hz) == ERRORS[e]);
            check_calls(expected, 1);
        }
    }
}

static void test_take_interrupts(void)
{
    const call_t expected[] = {{QUERY, 0x0117, 0, {0}, 4, 0x81020304}};
    uint32_t flags = 0;
    bus_reset(expected, 1, 0, ESP_OK);
    CHECK(lr_ctl_take_interrupts(&flags) == ESP_OK);
    CHECK(flags == 0x81020304);
    check_calls(expected, 1);

    for (size_t e = 0; e < COUNT(ERRORS); e++) {
        flags = 0xDEADBEEF;
        bus_reset(expected, 1, 0, ERRORS[e]);
        CHECK(lr_ctl_take_interrupts(&flags) == ERRORS[e]);
        CHECK(flags == 0xDEADBEEF);
        check_calls(expected, 1);       // exactly one query, also after an error
    }
}

// --- Gain ---

static void test_gain(void)
{
    static const struct {
        uint32_t gain_reg, power_reg;
        uint8_t step;
        int rssi;
    } cases[] = {
        {0x00000000, 0x00000000, 0, 0},
        {0xFFFFFFFF, 0xFFFFFFFF, 15, -511},
        {0xFF0FFFFF, 0xF803FFFF, 0, 0},         // everything but the fields
        {0x00F00000, 0x07FC0000, 15, -511},     // only the fields
        {0x00100000, 0x00040000, 1, -1},        // their lowest bits
        {0x00800000, 0x04000000, 8, -256},      // their highest bits
        {0x12D45678, 0x03200000, 13, -200},     // -100 dBm
    };
    for (size_t i = 0; i < COUNT(cases); i++) {
        const call_t expected[] = {
            {QUERY, 0x0106, 4, {0xF3, 0x01, 0x54, 1}, 4, cases[i].gain_reg},
            {QUERY, 0x0106, 4, {0xF3, 0x01, 0xA8, 1}, 4, cases[i].power_reg},
        };
        uint8_t step = 99;
        int rssi = 99;
        bus_reset(expected, 2, 0, ESP_OK);
        CHECK(lr2021_gain(&step, &rssi) == ESP_OK);
        CHECK(step == cases[i].step);
        CHECK(rssi == cases[i].rssi);
        check_calls(expected, 2);

        for (size_t at = 0; at < 2; at++) {
            for (size_t e = 0; e < COUNT(ERRORS); e++) {
                step = 99;
                rssi = 99;
                bus_reset(expected, 2, at, ERRORS[e]);
                CHECK(lr2021_gain(&step, &rssi) == ERRORS[e]);
                CHECK(step == 99 && rssi == 99);
                check_calls(expected, at + 1);
            }
        }
    }
}

// --- I/Q start ---

static const lr_iq_cfg_t CFG = {
    .freq_hz = 869525000, .rate_hz = 1234567, .input_code = 0x97, .gain_step = 11, .boost = 6,
};

static const call_t IQ_START[] = {
    {CHECKED, 0x0128, 1, {0x00}, 0, 0},
    {CHECKED, 0x0207, 1, {0x02}, 0, 0},
    {CHECKED, 0x0123, 6, {0x00, 0xD9, 0, 0, 0, 0}, 0, 0},
    {CHECKED, 0x0200, 4, {0x33, 0xD3, 0xE6, 0x08}, 0, 0},
    {CHECKED, 0x0201, 2, {0x00, 0x06}, 0, 0},
    {CHECKED, 0x021A, 1, {0x0B}, 0, 0},
    {CHECKED, 0x0240, 9, {0x00, 0x00, 0x27, 0x10, 0x00, 0x97, 0x00, 0x13, 0x88}, 0, 0},
    {CHECKED, 0x0290, 11, {0x97, 0x00, 0x12, 0xD6, 0x87, 0x08, 0, 0, 0, 0, 0x01}, 0, 0},
    {CHECKED, 0x0105, 11, {0xF3, 0x00, 0x28, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x80, 0x44, 0x00}, 0, 0},
    {CHECKED, 0x0105, 11, {0xF3, 0x00, 0x30, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x03, 0xE8}, 0, 0},
    {SEND, 0x0114, 2, {0x3F, 0x3F}, 0, 0},
    {SEND, 0x020C, 3, {0xFF, 0xFF, 0xFF}, 0, 0},
    {QUERY, 0x0106, 4, {0xF3, 0x00, 0x28, 1}, 4, 0x804400},
    {QUERY, 0x0106, 4, {0xF3, 0x00, 0x30, 1}, 4, 0x3E8},
    {SEND, 0x011E, 0, {0}, 0, 0},
    {SEND, 0x0114, 2, {0x3F, 0x3F}, 0, 0},
};
#define IQ_CALLS      COUNT(IQ_START)
#define IQ_READ_START 12
#define IQ_READ_SIZE  13

static void test_iq_start_ok(void)
{
    static const uint32_t accepted[] = {0x804400, 0x4400};
    for (size_t i = 0; i < COUNT(accepted); i++) {
        call_t script[IQ_CALLS];
        memcpy(script, IQ_START, sizeof(script));
        script[IQ_READ_START].answer = accepted[i];
        char log[512];
        log_begin();
        bus_reset(script, IQ_CALLS, 0, ESP_OK);
        CHECK(lr2021_iq_start(&CFG) == ESP_OK);
        check_calls(IQ_START, IQ_CALLS);
        CHECK(log_take(log, sizeof(log)) == 0);
    }
}

// Every field of the configuration lands only where it belongs.
static void test_iq_start_other_config(void)
{
    const lr_iq_cfg_t cfg = {.freq_hz = 433920000, .rate_hz = 0x89ABCDEF, .input_code = 0x05};
    call_t expected[IQ_CALLS];
    memcpy(expected, IQ_START, sizeof(expected));
    expected[2].args[1] = 0x6C;
    memcpy(expected[3].args, (const uint8_t[]){0x19, 0xDD, 0x18, 0x00}, 4);
    expected[4].args[1] = 0;
    expected[5].args[0] = 0;
    expected[6].args[5] = 0x05;
    memcpy(expected[7].args, (const uint8_t[]){0x05, 0x89, 0xAB, 0xCD, 0xEF}, 5);
    bus_reset(expected, IQ_CALLS, 0, ESP_OK);
    CHECK(lr2021_iq_start(&cfg) == ESP_OK);
    check_calls(expected, IQ_CALLS);
}

static void test_iq_start_errors(void)
{
    for (size_t e = 0; e < COUNT(ERRORS); e++) {
        char logs[IQ_CALLS][256];
        for (size_t at = 0; at < IQ_CALLS; at++) {
            log_begin();
            bus_reset(IQ_START, IQ_CALLS, at, ERRORS[e]);
            CHECK(lr2021_iq_start(&CFG) == ERRORS[e]);
            check_calls(IQ_START, at + 1);
            CHECK(log_take(logs[at], sizeof(logs[at])) == 1);
            CHECK(logs[at][0] == 'E');
            for (size_t other = 0; other < at; other++) {
                CHECK(strcmp(logs[at], logs[other]) != 0);      // the log tells the steps apart
            }
        }
    }
}

static void test_iq_start_mismatch(void)
{
    static const struct {
        uint32_t start, size;
        const char *start_text, *size_text;
    } cases[] = {
        {0x804000, 0x3E8, "0x804000", "0x3e8"},
        {0x004000, 0x3E8, "0x4000", "0x3e8"},
        {0x01804400, 0x3E8, "0x1804400", "0x3e8"},      // all 32 bits count
        {0x804400, 0x0E8, "0x804400", "0xe8"},
        {0x4400, 0x103E8, "0x4400", "0x103e8"},
        {0, 0, "0x0", "0x0"},
        {0xFFFFFFFF, 0xFFFFFFFF, "0xffffffff", "0xffffffff"},
    };
    for (size_t i = 0; i < COUNT(cases); i++) {
        call_t script[IQ_CALLS];
        memcpy(script, IQ_START, sizeof(script));
        script[IQ_READ_START].answer = cases[i].start;
        script[IQ_READ_SIZE].answer = cases[i].size;
        char log[512];
        log_begin();
        bus_reset(script, IQ_CALLS, 0, ESP_OK);
        CHECK(lr2021_iq_start(&CFG) == ESP_ERR_INVALID_STATE);
        check_calls(IQ_START, IQ_READ_SIZE + 1);        // both reads, then nothing
        CHECK(log_take(log, sizeof(log)) == 1);
        CHECK(log[0] == 'W');
        CHECK(strstr(log, cases[i].start_text) != NULL);
        CHECK(strstr(log, cases[i].size_text) != NULL);
    }
}

int main(void)
{
    CHECK(freopen(LOG_FILE, "w+", stdout) != NULL);
    test_set_frequency();
    test_calibrate();
    test_take_interrupts();
    test_gain();
    test_iq_start_ok();
    test_iq_start_other_config();
    test_iq_start_errors();
    test_iq_start_mismatch();
    remove(LOG_FILE);
    fprintf(stderr, "ctl_test: all passed, %d checks\n", s_checks);
    return 0;
}
