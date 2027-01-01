// New firmware, and what keeps a pod reachable with no USB: the new on trial, and a pod that keeps
// resetting held to the bus.
//
// New firmware is kept once it has been up a minute with a bus address and the coordinator's time coming
// in. If it resets first, the bootloader starts the one before it; if it hasn't been kept in five minutes,
// the pod restarts, to the same end.
//
// After three resets in a row, each within 30 s of the one before, the next boot starts the bus and nothing
// else. 30 s up clears the count, so a restart from there is an ordinary one.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "esp_ota_ops.h"

class Firmware {
   public:
    void start();  // first in app_main
    void poll(bool on_bus_with_coordinator);  // from the CAN task
    bool held_back() const { return held_back_; }
    bool on_trial() const { return on_trial_; }

    // An update, in order. Each returns null, or what was wrong.
    const char *begin();
    const char *write(const uint8_t *data, size_t n);
    const char *end();
    void abandon();

   private:
    bool held_back_ = false, counted_ = false;
    std::atomic<bool> on_trial_ = false;
    esp_ota_handle_t ota_ = 0;
    const esp_partition_t *slot_ = nullptr;
};
