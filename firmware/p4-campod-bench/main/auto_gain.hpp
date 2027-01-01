// The analog gain, set each frame from the last one's green median (black level 64) towards 256, with
// the shutter pinned: as the campods run (containers/campod-camera: CAMPOD_STILL_MAX_EXPOSURE_US 1000,
// gain left to auto-exposure). No ESP-IDF in here.
#pragma once

#include <cstdint>

class AutoGain {
   public:
    // IMX708 analog gain is 1024 / (1024 - code), code 112-960 (1.12x-16x).
    static constexpr unsigned kMin = 112, kMax = 960;

    // From a frame that is still in the buffer, the code for a later one.
    unsigned update(const uint8_t *raw);
    void fix(unsigned code) { code_ = code < kMin ? kMin : code; }  // in place of update()
    unsigned code() const { return code_; }
    double gain() const { return 1024.0 / (1024.0 - code_); }
    unsigned green_median() const { return median_; }  // of the last frame, in 10-bit units

   private:
    unsigned code_ = kMin, median_ = 0;
};
