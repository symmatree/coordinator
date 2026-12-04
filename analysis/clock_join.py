"""clock_join.py -- a machine's wall time to FC time, through the PPS edges both logged.

The method, and why the wall labels are not used to join, is
docs/flight-data-interpretation.md, "Getting to FC time". In short: the FC captures each pulse
of the DS3234 as a `CAM` row (a hardware stamp in `TimeUS`), and every machine logs its own
system time at the same pulse in `pps.log`. A pulse seen by both is an instant known to be the
same in both time bases. A machine's timestamp goes to FC time by interpolating between such
pairs, in the machine's own time base.

Which edge is which is settled once per run of consecutive edges, never edge by edge: a coarse
map (good to well under half a second) proposes, for every edge in the run, the edge it lands
nearest on the other side; the run takes the index offset most of its edges agree on, and is
refused when no offset carries a clear majority. Inside a run the edges are a second apart with
none missing, so one offset pairs all of them. A dropped edge on either side ends a run.

The pods do not exchange anything with the FC. Their pulse is the coordinator's pulse and
their clock follows the coordinator's, so a pod is paired to the coordinator's edges with the
identity as its coarse map, and reaches FC time through the coordinator's pairing.

`time-sync.ipynb` builds the map per flight and writes it to `derived/time-sync-fc-map.csv`;
other notebooks read it with `load_fc_map`, rather than building their own.
"""
import re
from pathlib import Path

import numpy as np
import pandas as pd

MAP_FILE = "time-sync-fc-map.csv"

_ASSERT = re.compile(r"assert (\d+\.\d+), sequence: (\d+)")


def read_pps(path):
    """pps.log (ppstest) as a table: t = system time at each assert (unix s), seq."""
    rows = [(float(m[1]), int(m[2])) for m in (_ASSERT.search(line) for line in open(path, errors="replace")) if m]
    return pd.DataFrame(rows, columns=["t", "seq"])


def runs(t, seq=None, tol=0.25):
    """Run id per edge: a new run starts wherever the interval to the previous edge is not one
    second to within `tol`, or the sequence number does not step by one. `tol` is wide enough for
    a clock that chrony is slewing (at most 83 ms per second) and narrow enough to split at a
    dropped edge (2 s), a spurious one (a fraction of a second) or a clock step."""
    t = np.asarray(t, float)
    brk = np.r_[True, np.abs(np.diff(t) - 1.0) > tol]
    if seq is not None:
        brk |= np.r_[True, np.diff(np.asarray(seq)) != 1]
    return np.cumsum(brk) - 1


def pair_edges(src_t, src_run, ref_t, ref_run, coarse, min_share=0.8, max_resid=0.3, min_edges=5):
    """Pair each run of source edges with reference edges.

    coarse maps source time to reference time; it only has to be right to well under half a
    second. Returns (pairs, runs): pairs has src_t, ref_t, src_run, ref_run; runs has one row per
    source run with the offset chosen, the share of its edges that voted for it, the median
    coarse-map miss of those edges, and why a run was refused."""
    src_t = np.asarray(src_t, float); ref_t = np.asarray(ref_t, float)
    src_run = np.asarray(src_run); ref_run = np.asarray(ref_run)
    pairs, diag = [], []
    if not len(ref_t):
        return pd.DataFrame(columns=["src_t", "ref_t", "src_run", "ref_run"]), pd.DataFrame(diag)
    pred_all = np.asarray(coarse(src_t), float)
    for r in np.unique(src_run):
        idx = np.where(src_run == r)[0]
        d = dict(src_run=int(r), n=int(len(idx)), t_first=float(src_t[idx[0]]), t_last=float(src_t[idx[-1]]))
        if len(idx) < min_edges:
            diag.append(dict(d, status="too short")); continue
        pred = pred_all[idx]
        j = np.clip(np.searchsorted(ref_t, pred), 1, len(ref_t) - 1)
        j = np.where(np.abs(ref_t[j - 1] - pred) <= np.abs(ref_t[j] - pred), j - 1, j)
        miss = ref_t[j] - pred
        near = np.abs(miss) < 0.5
        if not near.any():
            diag.append(dict(d, status="no reference edge within 0.5 s")); continue
        # one vote per reference run the source run lands on, so a source run spanning a dropped
        # reference edge pairs with both sides of it
        for rr in np.unique(ref_run[j[near]]):
            sel = near & (ref_run[j] == rr)
            offs = pd.Series(j[sel] - idx[sel])
            off, n_top = int(offs.value_counts().index[0]), int(offs.value_counts().iloc[0])
            mine = sel & ((j - idx) == off)
            dd = dict(d, ref_run=int(rr), n_voting=int(sel.sum()), offset=off, share=n_top / sel.sum(),
                      miss_median_s=float(np.median(miss[mine])), miss_max_s=float(np.abs(miss[mine]).max()))
            if sel.sum() < min_edges:
                diag.append(dict(dd, status="too few edges land on this reference run")); continue
            if dd["share"] < min_share:
                diag.append(dict(dd, status=f"no offset carries {min_share:.0%} of the edges")); continue
            if abs(dd["miss_median_s"]) > max_resid:
                diag.append(dict(dd, status=f"coarse map misses by {dd['miss_median_s']:+.3f} s, too close to half a second")); continue
            jj = idx + off
            ok = (jj >= 0) & (jj < len(ref_t))
            ok[ok] &= ref_run[jj[ok]] == rr
            pairs.append(pd.DataFrame(dict(src_t=src_t[idx[ok]], ref_t=ref_t[jj[ok]], src_run=int(r), ref_run=int(rr))))
            diag.append(dict(dd, status="paired", n_paired=int(ok.sum())))
    P = pd.concat(pairs, ignore_index=True) if pairs else pd.DataFrame(columns=["src_t", "ref_t", "src_run", "ref_run"])
    return P, pd.DataFrame(diag)


def flight_map(cam_s, coord_pps, coord_to_fc, pods):
    """The map for one FC log, as rows of (node, session, t_wall, fc_s, route).

    cam_s       -- the log's CAM rows as FC seconds (TimeUS / 1e6), or empty
    coord_pps   -- (session, read_pps table) for the coordinator session paired with the log
    coord_to_fc -- callable: coordinator wall time -> FC seconds, from timesync.jsonl; good to ms
    pods        -- {(node, session): read_pps table}

    With CAM rows the coordinator's edges are paired to them (route "cam"); without, each
    coordinator edge is placed by coord_to_fc (route "timesync"). Pods follow the coordinator's
    edges either way. Returns (rows, diag), diag keyed by "node/session"."""
    rows, diag = [], {}
    csess, cp = coord_pps
    c_run = runs(cp.t, cp.seq)
    if len(cam_s):
        cam_s = np.sort(np.asarray(cam_s, float))
        P, D = pair_edges(cp.t.values, c_run, cam_s, runs(cam_s), coord_to_fc)
        route = "cam"
        coord_fc = dict(zip(P.src_t, P.ref_t))
    else:
        D = pd.DataFrame([dict(status="no CAM rows: every edge placed by the timesync fit", n=int(len(cp)))])
        route = "timesync"
        coord_fc = dict(zip(cp.t.values, np.asarray(coord_to_fc(cp.t.values), float)))
    diag[f"coordinator/{csess}"] = dict(route=route, n_asserts=int(len(cp)), n_mapped=len(coord_fc),
                                        runs=D.to_dict("records"))
    for t, f in sorted(coord_fc.items()):
        rows.append(("coordinator", csess, t, f, route))
    ct = np.array(sorted(coord_fc)) if coord_fc else np.array([])
    for (node, sess), pp in pods.items():
        if not len(pp) or not len(ct):
            diag[f"{node}/{sess}"] = dict(route=route, n_asserts=int(len(pp)), n_mapped=0, runs=[]); continue
        # a pod's clock follows the coordinator's, so the identity is its coarse map
        P, D = pair_edges(pp.t.values, runs(pp.t, pp.seq), ct, runs(ct), lambda t: t)
        for s, c in zip(P.src_t, P.ref_t):
            rows.append((node, sess, s, coord_fc[c], route))
        diag[f"{node}/{sess}"] = dict(route=route, n_asserts=int(len(pp)), n_mapped=int(len(P)), runs=D.to_dict("records"))
    out = pd.DataFrame(rows, columns=["node", "session", "t_wall", "fc_s", "route"]).sort_values(["node", "session", "t_wall"])
    for key, d in diag.items():
        node, sess = key.split("/", 1)
        m = out[(out.node == node) & (out.session == sess)]
        if len(m) >= 2:
            gaps = np.diff(m.t_wall.values)
            d.update(t_wall_first=float(m.t_wall.min()), t_wall_last=float(m.t_wall.max()), max_gap_s=float(gaps.max()),
                     fc_per_wall_ppm=float((np.polyfit(m.t_wall, m.fc_s, 1)[0] - 1) * 1e6))
    return out.reset_index(drop=True), diag


class FcMap:
    """One machine session's wall time -> FC seconds (TimeUS / 1e6), by linear interpolation
    between its paired edges.

    Past the first or last paired edge it carries on, for up to `extend_s`, at the rate of the
    edges in the `fit_s` nearest that end, and is NaN beyond. A pod's pps.log can stop before its
    stills do: on 2026-11-07 power went at the crash and each pod's log ends 5-9 s before its last
    still. Holding back each machine's last edges on that flight and extrapolating over them
    missed by at most 0.22 ms at 10 s and 0.71 ms at 60 s, the two unlocked pods included."""

    def __init__(self, rows, extend_s=60.0, fit_s=10.0):
        rows = rows.sort_values("t_wall")
        self.t_wall = rows.t_wall.to_numpy(float)
        self.fc_s = rows.fc_s.to_numpy(float)
        self.route = sorted(set(rows.route))
        assert len(self.t_wall) >= 2, "fewer than two paired edges"
        assert np.all(np.diff(self.t_wall) > 0) and np.all(np.diff(self.fc_s) > 0), "edge pairs not monotonic"
        self.extend_s = extend_s
        ends = []
        for sel, two in ((self.t_wall <= self.t_wall[0] + fit_s, slice(0, 2)),
                         (self.t_wall >= self.t_wall[-1] - fit_s, slice(-2, None))):
            if sel.sum() < 2:
                sel = np.zeros(len(self.t_wall), bool); sel[two] = True
            t0 = self.t_wall[sel][0]
            b, a = np.polyfit(self.t_wall[sel] - t0, self.fc_s[sel], 1)
            ends.append((t0, a, b))
        self._head, self._tail = ends

    def to_fc(self, t_wall):
        t = np.asarray(t_wall, float)
        out = np.interp(t, self.t_wall, self.fc_s, left=np.nan, right=np.nan)
        for (t0, a, b), m in ((self._head, (t < self.t_wall[0]) & (t >= self.t_wall[0] - self.extend_s)),
                              (self._tail, (t > self.t_wall[-1]) & (t <= self.t_wall[-1] + self.extend_s))):
            out = np.where(m, a + b * (t - t0), out)
        return out

    def gap_s(self, t_wall):
        """Distance from each time to its nearest paired edge, s -- how far it was interpolated."""
        t = np.asarray(t_wall, float)
        k = np.clip(np.searchsorted(self.t_wall, t), 1, len(self.t_wall) - 1)
        return np.minimum(np.abs(t - self.t_wall[k - 1]), np.abs(self.t_wall[k] - t))


def load_fc_map(derived_dir, fc_log, node, session):
    """The map time-sync.ipynb wrote for this FC log and machine session."""
    path = Path(derived_dir) / MAP_FILE
    assert path.exists(), f"{path} not found: time-sync.ipynb writes it, and runs first"
    m = pd.read_csv(path)
    rows = m[(m.fc_log == fc_log) & (m.node == node) & (m.session == session)]
    assert len(rows), f"{path} has no edges for {node}/{session} on {fc_log}"
    return FcMap(rows)
