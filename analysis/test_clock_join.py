#!/usr/bin/env python3
"""Tests for clock_join.py. No NAS, no pytest: `python3 analysis/test_clock_join.py`.

Each builds a pulse train with known truth -- the FC's clock running fast, a coordinator clock
that slews, a pod that never locks -- and checks the map lands every timestamp where the truth
says, or refuses rather than land it a whole second off."""
import sys
from pathlib import Path

import numpy as np
import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parent))
import clock_join as cj

failures = []


def check(name, ok, detail=""):
    print(f"{'ok  ' if ok else 'FAIL'} {name}" + (f"  {detail}" if detail and not ok else ""))
    if not ok:
        failures.append(name)


# Truth: pulses at whole seconds of the chip, k = 0..299. The FC's clock runs 1684 ppm fast and
# booted 40 s before pulse 0; its CAM stamps carry 30 us of jitter.
rng = np.random.default_rng(1)
K = np.arange(300)
CHIP0 = 1_795_000_000.0
FC_RATE = 1 + 1684e-6
fc_of_chip = lambda c: (c - CHIP0 + 40.0) * FC_RATE
cam = fc_of_chip(CHIP0 + K) + rng.normal(0, 30e-6, K.size)

# The coordinator's wall clock: settling for the first 40 s (a decaying 0.25 s offset), then on
# the pulse. Its asserts are its wall time at each pulse.
wall_off = 0.25 * np.exp(-K / 12.0)
coord = pd.DataFrame(dict(t=CHIP0 + K + wall_off, seq=K + 7))
# the timesync map: a straight line, good to a few ms where the clock has settled, so it misses
# the settling edges by up to the 0.25 s offset
coord_to_fc = lambda t: fc_of_chip(np.asarray(t)) + 0.003


def truth_fc(wall, offset):
    """FC seconds for a wall time on a machine whose wall clock is chip + offset (constant)."""
    return fc_of_chip(np.asarray(wall) - offset)


rows, diag = cj.flight_map(cam, ("c1", coord), coord_to_fc, {})
m = cj.FcMap(rows[rows.node == "coordinator"])
check("every coordinator edge pairs, settling included", diag["coordinator/c1"]["n_mapped"] == K.size, diag["coordinator/c1"])
err = m.to_fc(coord.t.values) - cam
check("coordinator edges land on their own CAM stamp", np.abs(err).max() < 1e-9, np.abs(err).max())

# A pod that never locks: its wall clock sits 0.17 s late of the chip all session. It pairs to the
# coordinator's edges by the identity, then to CAM through them.
pod = pd.DataFrame(dict(t=CHIP0 + K[50:] + 0.17, seq=K[50:]))
rows, diag = cj.flight_map(cam, ("c1", coord), coord_to_fc, {("campod-ne", "p1"): pod})
pm = cj.FcMap(rows[rows.node == "campod-ne"])
exposure = CHIP0 + 120.4 + 0.17            # an exposure at chip 120.4 s, stamped by the pod's clock
check("an unlocked pod's exposure lands at its true FC time (to 0.1 ms)",
      abs(pm.to_fc(exposure) - fc_of_chip(CHIP0 + 120.4)) < 1e-4, pm.to_fc(exposure) - fc_of_chip(CHIP0 + 120.4))
gps_label_error = (exposure - CHIP0 + 40) * FC_RATE - fc_of_chip(CHIP0 + 120.4)
check("...where reading its label as chip time would be off by the 0.17 s", abs(gps_label_error - 0.17 * FC_RATE) < 1e-6)

# A dropped CAM edge (k = 150) splits the FC side into two runs; both halves still pair.
cam_drop = np.delete(cam, 150)
rows, diag = cj.flight_map(cam_drop, ("c1", coord), coord_to_fc, {})
check("a dropped CAM edge leaves every other edge paired", diag["coordinator/c1"]["n_mapped"] == K.size - 1,
      diag["coordinator/c1"]["n_mapped"])
m = cj.FcMap(rows)
check("...and the time across the gap is interpolated, not shifted",
      abs(m.to_fc(CHIP0 + 150.5) - fc_of_chip(CHIP0 + 150.5)) < 1e-4)

# A spurious extra edge (the 0.017 s interval 2026-11-07's log has at the crash) splits a run
# rather than shifting every later pairing by one.
cam_extra = np.sort(np.r_[cam, cam[200] + 0.017])
rows, diag = cj.flight_map(cam_extra, ("c1", coord), coord_to_fc, {})
m = cj.FcMap(rows)
check("a spurious CAM edge does not shift the edges after it",
      abs(m.to_fc(coord.t.values[250]) - cam[250]) < 1e-9, m.to_fc(coord.t.values[250]) - cam[250])

# A coarse map off by half a second cannot say which edge is which: refuse, do not guess.
rows, diag = cj.flight_map(cam, ("c1", coord), lambda t: coord_to_fc(t) + 0.5, {})
check("a coarse map half a second off pairs nothing", diag["coordinator/c1"]["n_mapped"] == 0, diag["coordinator/c1"]["n_mapped"])

# The precondition, pinned: 0.9 s off is, edge by edge, 0.1 s off the other way, so every edge
# pairs one over and agrees with itself. Nothing inside the pairing can see it. The coarse map
# has to come from an exchange good to milliseconds (timesync.jsonl), not from the labels, and
# time-sync.ipynb sets the result against the GPS route, where this shows as a whole second.
rows, diag = cj.flight_map(cam, ("c1", coord), lambda t: coord_to_fc(t) + 0.9, {})
paired = cj.FcMap(rows[rows.node == "coordinator"])
check("a coarse map 0.9 s off pairs one edge over (the precondition, not a protection)",
      abs(paired.to_fc(coord.t.values[100]) - cam[101]) < 1e-9, paired.to_fc(coord.t.values[100]) - cam[100])

# No CAM rows: every coordinator edge is placed by the timesync map, and the pods follow.
rows, diag = cj.flight_map(np.array([]), ("c1", coord), coord_to_fc, {("campod-ne", "p1"): pod})
check("without CAM the route is timesync", set(rows.route) == {"timesync"}, set(rows.route))
check("...and the pod still reaches FC time", diag["campod-ne/p1"]["n_mapped"] == len(pod), diag["campod-ne/p1"]["n_mapped"])

# Past the paired span the map carries on at the end's rate for extend_s, then stops. (The CAM
# route, so the timesync map's own 3 ms offset above is not in the comparison.)
rows, diag = cj.flight_map(cam, ("c1", coord), coord_to_fc, {("campod-ne", "p1"): pod})
m = cj.FcMap(rows[rows.node == "campod-ne"])
past = CHIP0 + 320.0 + 0.17                 # 21 s after the pod's last edge (chip 299)
check("21 s past the last edge lands at its true FC time (to 0.1 ms)",
      abs(m.to_fc(past) - fc_of_chip(CHIP0 + 320.0)) < 1e-4, m.to_fc(past) - fc_of_chip(CHIP0 + 320.0))
before = CHIP0 + 20.0 + 0.17                # 30 s before the pod's first edge (chip 50)
check("...and 30 s before the first", abs(m.to_fc(before) - fc_of_chip(CHIP0 + 20.0)) < 1e-4)
check("beyond extend_s there is no answer", np.isnan(m.to_fc(CHIP0 + 400.0)) and np.isnan(m.to_fc(CHIP0 - 20.0)))
check("gap_s is the distance to the nearest edge", abs(m.gap_s(CHIP0 + 100.4 + 0.17) - 0.4) < 1e-6)

# Clock-step garbage at the start of a pod's pps.log (asserts stamped with the image's build date)
# is its own run and pairs with nothing.
early = pd.DataFrame(dict(t=1_776_000_000.0 + np.arange(12), seq=np.arange(12)))
pod2 = pd.concat([early, pod.assign(seq=pod.seq + 100)], ignore_index=True)
rows, diag = cj.flight_map(cam, ("c1", coord), coord_to_fc, {("campod-ne", "p2"): pod2})
check("build-date asserts pair with nothing, the rest all pair", diag["campod-ne/p2"]["n_mapped"] == len(pod),
      diag["campod-ne/p2"]["n_mapped"])

print(f"{len(failures)} failure(s)" if failures else "all ok")
sys.exit(1 if failures else 0)
