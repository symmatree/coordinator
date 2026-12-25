// pps_lock against a simulated IMX708: the measured write delay, a crystal offset, the stamp
// scatter, and the counter's own error.
//
//   cc -Wall -Werror -o /tmp/t test/test_pps_lock.c main/pps_lock.c -lm && /tmp/t
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../main/pps_lock.h"

static const pps_lock_config_t CFG = {.hz = 160e6, .line_s = 15648 / 595.2e6, .base_lines = 38037,
                                      .min_lines = 27400, .max_lines = 65500, .mid_lines = 1315};

typedef struct {
    int locked;      // the first frame from which the true error stays within 200 us
    double worst, mean;  // us, over the last 100 frames
} result_t;

static double noise(double sd)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = rand() / (double)RAND_MAX;
    return sd * sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

// drift: us a frame at the base length. phase: the first frame's end against a pulse, s.
// lost: a pulse that never arrives. late: a frame stamped 1 ms late.
static result_t run(double drift, double ramp, double phase, int lost, int late)
{
    enum { N = 400 };
    const double p4 = 1 + 4.74e-6;
    pps_lock_t l;
    pps_lock_init(&l, &CFG);
    int written[N + 8];
    for (int i = 0; i < N + 8; i++) {
        written[i] = CFG.base_lines;
    }
    double t = 1000 + phase;  // the counter wraps every 26.8 s
    int next_pulse = 1000;
    result_t r = {0};
    for (int n = 0; n < N; n++) {
        double scale = 1 + (drift + ramp * n / N) * 1e-6;
        double len = CFG.base_lines * CFG.line_s;
        if (n) {
            t += (written[n] * CFG.line_s) / len * scale;
        }
        while (next_pulse <= t) {
            if (next_pulse != 1000 + lost) {
                pps_lock_pulse(&l, (uint32_t)(uint64_t)(next_pulse * p4 * CFG.hz));
            }
            next_pulse++;
        }
        double stamp = t + noise(0.2e-6) + (n == late ? 1e-3 : 0);
        pps_lock_out_t o;
        pps_lock_frame(&l, (uint32_t)(uint64_t)(stamp * p4 * CFG.hz), &o);
        written[n + PPS_LOCK_DELAY] = o.lines;
        if (o.lines < CFG.min_lines || o.lines > CFG.max_lines) {
            printf("frame %d: %d lines\n", n, o.lines);
            exit(1);
        }
        double mid = t - CFG.mid_lines * CFG.line_s, err = (mid - round(mid)) * 1e6;
        if (fabs(err) > 200) {
            r.locked = n + 1;
        }
        if (n >= N - 100) {
            r.worst = fmax(r.worst, fabs(err));
            r.mean += err / 100;
        }
    }
    return r;
}

static int failures;

static void check(const char *what, result_t r, int locked_by, double worst)
{
    bool ok = r.locked <= locked_by && r.worst <= worst;
    failures += !ok;
    printf("%-4s %-44s within 200 us from frame %3d, then mean %+6.2f us, worst %6.2f us\n",
           ok ? "ok" : "FAIL", what, r.locked, r.mean, r.worst);
}

int main(void)
{
    int worst_lock = 0;
    double worst = 0;
    for (int i = 0; i < 1000; i++) {
        result_t r = run(6.57, 0, i / 1000.0, -1, -1);
        worst_lock = r.locked > worst_lock ? r.locked : worst_lock;
        worst = fmax(worst, r.worst);
    }
    check("measured drift, worst of 1000 starting phases", (result_t){worst_lock, worst, 0}, 25, 40);
    check("measured drift, cold to warm", run(5.4, 1.2, 0.3, -1, -1), 12, 40);
    check("50 us a frame", run(50, 0, 0.3, -1, -1), 40, 40);
    check("-50 us a frame", run(-50, 0, 0.7, -1, -1), 40, 40);
    check("a lost pulse at 200 s", run(6.57, 0, 0.3, 200, -1), 12, 40);
    check("one frame stamped 1 ms late, at 200", run(6.57, 0, 0.3, -1, 200), 400, 40);
    return failures != 0;
}
