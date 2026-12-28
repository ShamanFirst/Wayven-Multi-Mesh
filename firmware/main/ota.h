// A new firmware image, in portions, from whichever way it comes. One at a time.
#pragma once
#include <stddef.h>

#define OTA_FIRST 512           // the first portion has at least this much: it says what the image is

// All return NULL, or in words what is wrong; then the update is given up already.
const char *ota_begin(size_t total);
const char *ota_write(const void *data, size_t len);
const char *ota_end(void);      // checks the image and makes it the one to start next
void ota_abort(void);
