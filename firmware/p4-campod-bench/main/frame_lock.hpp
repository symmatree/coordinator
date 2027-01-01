// Holds the middle of each capture on the PPS, and says what each frame is: the loop in pps_lock.h, with the
// P4's stamps going in and the sensor's frame length coming out. README.md, "Locked to the PPS".
//
// The MCPWM capture timer stamps both sides: the PPS edge latches it in hardware, and a frame's end
// latches it from the CSI DMA's interrupt, whose first act is stamp_frame_end(). A task of its own runs the
// loop, so the frame length is written on time whatever the encoder and the card are doing.
#pragma once

#include <atomic>
#include <mutex>
#include <optional>

#include "camera.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "label.hpp"
#include "pps_lock.h"
#include "settings.hpp"

class FrameLock {
   public:
    FrameLock(Camera &camera, Settings &settings) : camera_(camera), settings_(settings) {}
    void start();
    static void stamp_frame_end();

    // The next frame to have ended, each once, in order.
    std::optional<Label> next(uint32_t timeout_ms);
    void forget() { xQueueReset(labels_); }

    // It was utc_us when esp_timer read at_us: names the last pulse's second, and so every pulse's.
    void set_time(uint64_t utc_us, uint64_t at_us);

    Label last() const;  // the last frame
    bool time_known() const;
    int64_t last_pulse_us() const;
    int frame_lines() const { return lines_; }  // the length last written
    uint32_t odd_pulses() const { return odd_pulses_; }

   private:
    void run();
    void on_pulse(uint32_t count, int64_t at_us);
    void on_frame(uint32_t count, int64_t at_us);
    void apply_settings();

    Camera &camera_;
    Settings &settings_;
    QueueHandle_t labels_ = nullptr;
    pps_lock_t lock_ = {};
    int32_t exposure_ = 0;
    bool marking_ = false;
    uint32_t frames_ = 0;
    int written_[PPS_LOCK_DELAY] = {};  // frame lengths, by frame number
    std::atomic<int> lines_ = 0;
    std::atomic<uint32_t> odd_pulses_ = 0;

    mutable std::mutex mutex_;  // over these
    int64_t pulse_us_ = 0;  // esp_timer at the last pulse
    uint32_t pulse_ = 0;    // its number
    std::optional<uint32_t> second_of_0_;  // the UTC second pulse 0 was, or would have been
    Label last_ = {};
};
