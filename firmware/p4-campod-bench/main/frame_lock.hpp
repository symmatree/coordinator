// Holds the middle of each capture on the PPS: the loop in pps_lock.h, with the P4's stamps going in and
// the sensor's frame length coming out. README.md, "Locked to the PPS".
//
// The MCPWM capture timer stamps both sides: the PPS edge latches it in hardware, and a frame's end
// latches it from the CSI DMA's interrupt, whose first act is stamp_frame_end(). A task of its own runs the
// loop, so the frame length is written on time whatever the encoder and the card are doing.
#pragma once

#include "camera.hpp"

class FrameLock {
   public:
    static constexpr double kToleranceUs = 200;

    explicit FrameLock(Camera &camera) : camera_(camera) {}
    void start();
    static void stamp_frame_end();
    void log_result() const;

   private:
    static constexpr int kSettleFrames = 10;  // after first being inside the tolerance, before counting

    void run();
    void count(double err_us, bool jump);

    Camera &camera_;
    uint32_t hz_ = 0;
    int frames_ = 0, locked_at_ = 0, counted_ = 0, outside_ = 0, jumps_ = 0, odd_pulses_ = 0, write_errors_ = 0;
    double sum_ = 0, sum2_ = 0, worst_ = 0;
};
