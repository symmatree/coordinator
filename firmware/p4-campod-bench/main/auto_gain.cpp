#include "auto_gain.hpp"

#include <array>

#include "geometry.hpp"

// The median of a sample of the frame's Gr pixels (every 97th), from the high byte.
static unsigned green_median_of(const uint8_t *raw)
{
    static std::array<uint16_t, 256> hist;
    hist.fill(0);
    unsigned n = 0;
    for (size_t i = 0; i < kPlaneBytes; i += 97, n++) {
        size_t y = i / kPlaneW * 2, px = i % kPlaneW * 2 + 1;
        hist[raw[y * kLineBytes + px / 4 * 5 + px % 4]]++;
    }
    unsigned acc = 0;
    for (unsigned v = 0; v < hist.size(); v++) {
        acc += hist[v];
        if (acc * 2 >= n) {
            return v * 4;
        }
    }
    return 1020;
}

unsigned AutoGain::update(const uint8_t *raw)
{
    median_ = green_median_of(raw);
    double signal = median_ > 72 ? median_ - 64.0 : 8.0;
    double want = 1024.0 - 1024.0 / (gain() * (256.0 - 64.0) / signal);
    code_ = want < kMin ? kMin : want > kMax ? kMax : (unsigned)want;
    return code_;
}
