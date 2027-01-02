// Holds the middle of each capture on the PPS: the loop in pps_lock.h, with the P4's stamps going in and
// the sensor's frame length coming out. README.md, "Locked to the PPS".
//
// The MCPWM capture timer stamps both sides: the PPS edge latches it in hardware, and a frame's end
// latches it from the CSI DMA's interrupt, whose first act is stamp_frame_end(). A task of its own runs the
// loop, so the frame length is written on time whatever the encoder and the card are doing.
#pragma once

#include <mutex>
#include <optional>

#include "camera.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "label.hpp"

class FrameLock {
   public:
    static constexpr double kToleranceUs = 200;

    explicit FrameLock(Camera &camera) : camera_(camera) {}
    void start();
    static void stamp_frame_end();

    // It was utc_us when esp_timer read at_us: names the last pulse's second, and so every pulse's.
    void set_time(uint64_t utc_us, uint64_t at_us);
    uint16_t heartbeat() const;  // Heartbeat's bits, as of now

    // The next frame to have ended, each once, in order. When nobody is asking they are not kept for long.
    std::optional<Label> next(uint32_t timeout_ms);
    void forget() { xQueueReset(labels_); }

   private:
    void run();

    Camera &camera_;
    uint32_t hz_ = 0;
    QueueHandle_t labels_ = nullptr;
    uint32_t frames_ = 0;

    mutable std::mutex mutex_;  // over these, in esp_timer's time
    int64_t pulse_us_ = 0;      // the last pulse
    uint32_t pulse_ = 0;        // its number
    int64_t frame_us_ = 0;      // the last frame's end
    bool aligned_ = false;      // that frame
    std::optional<uint32_t> second_of_0_;  // the UTC second pulse 0 was, or would have been
};
