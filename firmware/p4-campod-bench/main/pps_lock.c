#include "pps_lock.h"

#include <math.h>

// PI, in lines of correction per line of error. The sensor integrates a frame-length change
// into phase and does so PPS_LOCK_DELAY frames late, so a proportional gain alone goes unstable
// at 0.62; test/test_pps_lock.c has the response at these.
#define KP 0.15
#define KI 0.01

// Past this the error is taken out by one long or short frame.
#define JUMP_S 1e-3

void pps_lock_init(pps_lock_t *l, const pps_lock_config_t *c)
{
    *l = (pps_lock_t){.c = *c, .second = c->hz};
}

double pps_lock_pulse(pps_lock_t *l, uint32_t count)
{
    double dt = l->have_pulse ? (uint32_t)(count - l->pulse_count) / l->c.hz : 0;
    if (fabs(dt - 1) < 1e-3) {
        l->second = dt * l->c.hz;
        l->have_second = true;
    }
    l->pulse += l->have_pulse;
    l->pulse_count = count;
    l->have_pulse = true;
    return dt;
}

void pps_lock_frame(pps_lock_t *l, uint32_t end_count, pps_lock_out_t *out)
{
    const pps_lock_config_t *c = &l->c;
    *out = (pps_lock_out_t){.lines = c->base_lines};
    if (!l->have_second) {
        return;
    }
    // The middle against the last edge, then against the edge nearest it.
    double t = (int32_t)(end_count - l->pulse_count) / l->second - c->mid_lines * c->line_s - c->offset_s;
    double nearest = round(t);
    double err = t - nearest;
    out->valid = true;
    out->pulse = l->pulse + (int32_t)nearest;
    out->err_s = err;

    double want = l->integral;
    if (l->wait > 0) {
        l->wait--;
    } else if (fabs(err) > JUMP_S) {
        // Onto this edge if one frame can do it, else a longer frame onto the next.
        double jump = -err / c->line_s;
        if (c->base_lines + jump < c->min_lines) {
            jump += 1 / c->line_s;
        }
        want += jump;
        out->jump = true;
        l->wait = PPS_LOCK_DELAY - 1;
    } else {
        double e = -err / c->line_s;
        l->integral += KI * e;
        want = l->integral + KP * e;
    }
    // Whole lines, with the rest carried to the next frame.
    double lines = round(want + l->carry);
    l->carry += want - lines;
    lines += c->base_lines;
    out->lines = (int)fmin(fmax(lines, c->min_lines), c->max_lines);
}
