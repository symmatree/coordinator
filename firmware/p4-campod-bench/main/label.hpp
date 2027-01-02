// What a frame is: made when it ends, and carried with it to the card.
#pragma once

#include <cstdint>

struct Label {
    static constexpr uint32_t kNoPulse = UINT32_MAX;

    uint32_t sensor_frame;    // frames since the sensor started, from 1
    uint32_t pulse;           // the PPS edge it is centred on, counted from boot; kNoPulse without one
    uint32_t second;          // the UTC second that was, or 0 while that isn't known
    uint32_t exposure_lines;  // as set when it ended; a change shows two frames later
    float offset_us;          // its middle less that edge
    int64_t end_us;           // esp_timer at its end
    int64_t window_us;        // from its end until the next frame arrives over it in the frame buffer
    int lines;                // the frame length the lock wrote then
};
