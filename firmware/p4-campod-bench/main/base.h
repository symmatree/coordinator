// What keeps a pod reachable with no USB: a new image on trial, and a pod that keeps resetting held to
// the bus.
//
// A trial image is kept once it has been up a minute with a bus address and the coordinator's time coming
// in. If it resets first, the bootloader starts the one before it; if it hasn't been kept in five minutes,
// it is restarted, to the same end.
//
// After three resets in a row, each within 30 s of the one before, the next boot starts the bus and nothing
// else. 30 s up clears the count, so a restart from there is an ordinary one.
#pragma once

#include <stdbool.h>
#include <stdint.h>

bool base_start(void);  // first in app_main. True if this boot is to be held back.
void base_heard_time(void);
void base_poll(bool on_bus);  // from the CAN task
bool base_on_trial(void);

const char *base_update_begin(void);
bool base_update_write(const uint8_t *data, uint16_t len);
const char *base_update_end(void);
void base_update_abandon(void);
