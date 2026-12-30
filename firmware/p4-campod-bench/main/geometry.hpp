// The frame, and the planes it is split into: the IMX708's full-resolution mode as RAW10.
#pragma once

#include <cstddef>
#include <cstdint>

inline constexpr unsigned kWidth = 4608, kHeight = 2592;
inline constexpr unsigned kLineBytes = kWidth * 10 / 8;
inline constexpr size_t kFrameBytes = size_t{kLineBytes} * kHeight;  // 14,929,920

// A line is line_length_pix 0x3d20 = 15648 pixel clocks at 595.2 MHz, 26.29 us, so a second
// is 38,037 lines; the 2592 active lines take 68 ms of it.
inline constexpr double kLineSeconds = 15648 / 595.2e6;
inline constexpr unsigned kFrameLines1s = 38037;
inline constexpr unsigned kReadoutUs = kHeight * 26290u / 1000u;

inline constexpr unsigned kPlanes = 4;  // R, Gr, Gb, B
inline constexpr unsigned kPlaneW = kWidth / 2, kPlaneH = kHeight / 2;
inline constexpr size_t kPlaneBytes = size_t{kPlaneW} * kPlaneH;  // 2,985,984
