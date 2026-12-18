// Device dashboard requests.
#pragma once
#include <stdbool.h>
#include "sbuf.h"

typedef struct {
    const char *path;           // after "/api/"
    const char *query;          // "" when there is none
    const char *body;           // JSON of a POST, NULL for a GET
} api_req_t;

// Fills out with JSON and returns the HTTP status.
int api_handle(const api_req_t *r, sbuf_t *out);
void api_start(void);
// The page's PIN: "" token when none is set. A token is what a browser shows after logging in.
bool api_token_ok(const char *token);
bool api_pin_set(void);
// Deny sensitive actions if no PIN has been configured or the settings cannot be read.
bool api_pin_missing(void);
