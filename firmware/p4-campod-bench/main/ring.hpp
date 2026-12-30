// The memory between the encoder and the card: encoded planes in PSRAM, each contiguous, freed in the
// order they were put in. One task reserves and pushes; one frees.
#pragma once

#include <cstddef>
#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

class Ring {
   public:
    // A record's place. at() is good from reserve() to free().
    struct Slot {
        size_t offset;
        size_t room;       // contiguous bytes there
        size_t end, span;  // where free space starts once it is freed, and the bytes it holds until then
    };

    bool allocate();  // what PSRAM is left, less a margin
    size_t capacity() const { return capacity_; }

    // Room for one encoded plane; waits for free() until there is, and adds the wait to *wait_us.
    Slot reserve(int64_t *wait_us);
    void push(Slot &slot, size_t bytes, bool starts_frame);  // bytes of it are used
    void free(const Slot &slot, bool ends_frame);
    uint8_t *at(const Slot &slot) { return memory_ + slot.offset; }

    size_t used() const { return used_; }
    size_t peak_used() const { return peak_used_; }
    int peak_frames() const { return peak_frames_; }

   private:
    uint8_t *memory_ = nullptr;
    size_t capacity_ = 0;
    size_t head_ = 0;  // where the next goes
    size_t tail_ = 0;  // the start of the oldest not yet freed
    int in_flight_ = 0;
    size_t used_ = 0, peak_used_ = 0;
    int frames_ = 0, peak_frames_ = 0;
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
    SemaphoreHandle_t space_ = nullptr;  // given at each free()
};
