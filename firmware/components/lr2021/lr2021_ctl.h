// Control commands of the LR2021 radio: frequency, front-end calibration, interrupts.
// The I/Q stream and the gain reading from the same module are declared in lr2021.h.
// Only the task that owns the radio may call these. A bus error is returned unchanged.
#pragma once

#include <stdint.h>

#include "esp_err.h"

// Sets the centre frequency.
esp_err_t lr_ctl_set_frequency(uint32_t hz);

// Calibrates the receive front end for a frequency. Only in an ordinary packet mode: once the
// raw sample route is on, this command upsets the receiver.
esp_err_t lr_ctl_calibrate_front_end(uint32_t hz);

// Reads and clears the pending interrupts in one query. They are gone from the radio afterwards,
// so the caller has to handle every bit it gets. On an error *flags is left alone.
esp_err_t lr_ctl_take_interrupts(uint32_t *flags);
