#include "ring.hpp"

#include <algorithm>

#include "driver/jpeg_encode.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#include "geometry.hpp"
#include "stream_format.hpp"

static constexpr size_t kMargin = 512 * 1024;
static constexpr size_t kLeast = kPlaneBytes * 3 / 4;  // contiguous room asked for before an encode

bool Ring::allocate()
{
    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (largest <= kMargin) {
        return false;
    }
    jpeg_encode_memory_alloc_cfg_t cfg = {.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER};
    memory_ = (uint8_t *)jpeg_alloc_encoder_mem(largest - kMargin, &cfg, &capacity_);
    space_ = xSemaphoreCreateCounting(1000, 0);
    return memory_ && space_;
}

Ring::Slot Ring::reserve(int64_t *wait_us)
{
    for (;;) {
        size_t offset = SIZE_MAX, room = 0;
        taskENTER_CRITICAL(&mux_);
        if (in_flight_ == 0) {
            head_ = tail_ = 0;
            offset = 0;
            room = capacity_;
        } else if (head_ > tail_) {
            // Held: [tail, head). Free: [head, capacity) and [0, tail).
            if (capacity_ - head_ >= kLeast) {
                offset = head_;
                room = capacity_ - head_;
            } else if (tail_ >= kLeast) {
                offset = 0;
                room = tail_;
            }
        } else if (tail_ - head_ >= kLeast) {
            // Wrapped (or full when head == tail): free is [head, tail).
            offset = head_;
            room = tail_ - head_;
        }
        taskEXIT_CRITICAL(&mux_);
        if (offset != SIZE_MAX) {
            return {.offset = offset, .room = room / stream::kSector * stream::kSector, .end = 0, .span = 0};
        }
        int64_t t0 = esp_timer_get_time();
        xSemaphoreTake(space_, portMAX_DELAY);
        *wait_us += esp_timer_get_time() - t0;
    }
}

void Ring::push(Slot &slot, size_t bytes)
{
    slot.end = slot.offset + bytes;
    taskENTER_CRITICAL(&mux_);
    // A plane placed at 0 after a wrap also holds the gap it skipped at the ring's end.
    slot.span = bytes + (slot.offset < head_ ? capacity_ - head_ : 0);
    head_ = slot.end;
    in_flight_++;
    used_ += slot.span;
    peak_used_ = std::max(peak_used_, used_);
    taskEXIT_CRITICAL(&mux_);
}

void Ring::free(const Slot &slot)
{
    taskENTER_CRITICAL(&mux_);
    tail_ = slot.end;
    in_flight_--;
    used_ -= slot.span;
    taskEXIT_CRITICAL(&mux_);
    xSemaphoreGive(space_);
}

unsigned Ring::take_peak_percent()
{
    taskENTER_CRITICAL(&mux_);
    const size_t peak = peak_used_;
    peak_used_ = used_;
    taskEXIT_CRITICAL(&mux_);
    return capacity_ ? peak * 100 / capacity_ : 0;
}
