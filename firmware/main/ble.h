// The page's requests over Bluetooth, for the phone app (docs/bluetooth.md). Only paired phones get an
// answer, and a new one can be paired only for two minutes after somebody at the device allowed it.
#pragma once
#include <stdbool.h>
#include "sbuf.h"

void ble_start(void);           // needs the settings; stays off when they say so
void ble_apply(void);           // the settings changed: on, off or another name
bool ble_runs(void);            // a phone can reach the device, or could a moment ago
void ble_pair_open(void);       // a new phone may be paired during the next two minutes
void ble_forget(void);          // every paired phone
void ble_forget_now(void);      // the same before a restart: returns when it is done
void ble_json(sbuf_t *b);       // "bt":{...} for the page
