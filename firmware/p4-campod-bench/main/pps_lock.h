// Holds the middle of each capture on the PPS by trimming the sensor's frame length
// (coordinator#1031; README.md, "Locked to the PPS"). No ESP-IDF in here: test/ runs it on the
// host against a simulated sensor.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// A frame length written after frame n ends sets the period that ends with frame n + 3
// (measured, ../p4-pps-bench/README.md).
#define PPS_LOCK_DELAY 3

typedef struct {
    double hz;         // the stamp counter's nominal rate
    double line_s;     // one sensor line
    int base_lines;    // the frame length nearest one second
    int min_lines, max_lines;
    double offset_s;   // where to hold the middle, after the pulse
    double mid_lines;  // from the middle of the capture to the frame's end
} pps_lock_config_t;

typedef struct {
    pps_lock_config_t c;
    // The pulse.
    bool have_pulse, have_second;
    uint32_t pulse_count;  // the last edge, on the counter
    uint32_t pulse;        // edges seen
    double second;         // counts in a second, from the last good interval
    // The loop.
    double integral;  // lines a frame: the module crystal's offset
    double carry;     // the part of a line not yet written
    int wait;         // frames until a jump's effect is measured
} pps_lock_t;

typedef struct {
    bool valid;      // false until two edges a second apart have been seen
    uint32_t pulse;  // the edge the capture is centred on, counted from the first seen
    double err_s;    // the capture's middle less where it is to be held
    bool jump;       // this frame's length is a one-off jump
    int lines;       // the frame length to write now
} pps_lock_out_t;

void pps_lock_init(pps_lock_t *l, const pps_lock_config_t *c);

// An edge. Returns the interval since the last one in seconds, or 0 for the first.
double pps_lock_pulse(pps_lock_t *l, uint32_t count);

// A frame's end. Write out->lines to the sensor before the next frame ends.
void pps_lock_frame(pps_lock_t *l, uint32_t end_count, pps_lock_out_t *out);

#ifdef __cplusplus
}
#endif
