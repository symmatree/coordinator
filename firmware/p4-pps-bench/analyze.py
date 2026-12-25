#!/usr/bin/env python3
"""Frame timing against the PPS, from a capture of pps_bench's console (README.md).

    analyze.py console.log

Every stamp is put on PPS time by interpolating between the pulses either side of it, so the
P4's own clock drops out. Stamps before the first pulse and after the last are not used.
"""
import bisect
import statistics as st
import sys

LINE_S = 15648 / 595.2e6
SETTLE = 8  # frames after a frame-length write left out of the rate


def read(path):
    """(kind, unwrapped count, frame) stamps in time order, the writes, temperatures, info."""
    stamps, writes, temps, info = [], [], [], {}
    count = last = None
    for raw in open(path, errors="replace"):
        f = raw.split()
        try:
            if f and f[0] in ("HZ", "LINES", "LOST") and len(f) == 2:
                info[f[0]] = int(f[1])
            elif f and f[0] == "W" and len(f) == 4:
                writes.append(tuple(map(int, f[1:])))
            elif f and f[0] == "T" and len(f) == 3:
                temps.append((int(f[1]), int(f[2])))
            elif f and (f[0], len(f)) in (("P", 2), ("D", 2), ("F", 3)):
                v = int(f[-1])
                # Lines can be a little out of time order, so the 32-bit step is signed.
                count = v if count is None else count + (v - last + 2**31) % 2**32 - 2**31
                last = v
                stamps.append((f[0], count, int(f[1]) if f[0] == "F" else None))
        except ValueError:
            continue  # a line cut by the start or end of the capture
    return sorted(stamps, key=lambda s: s[1]), writes, temps, info


def fit(xs, ys):
    """Least squares line: slope, and the residuals."""
    mx, my = st.fmean(xs), st.fmean(ys)
    k = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sum((x - mx) ** 2 for x in xs)
    return k, [y - my - k * (x - mx) for x, y in zip(xs, ys)]


def main(path):
    stamps, writes, temps, info = read(path)
    hz, base = info["HZ"], info["LINES"]
    pulses = [c for k, c, _ in stamps if k == "P"]
    gaps = [b - a for a, b in zip(pulses, pulses[1:])]
    odd = [g / hz for g in gaps if abs(g / hz - 1) > 1e-3]
    good = [g / hz - 1 for g in gaps if abs(g / hz - 1) <= 1e-3]
    print(f"pulses={len(pulses)} odd_gaps={odd} lost={info.get('LOST', 0)}")
    print(f"P4 clock against PPS: {st.fmean(good) * 1e6:+.3f} ppm, "
          f"gap sd {st.pstdev(good) * 1e6:.3f} us")
    if odd:
        sys.exit("pulse gaps that are not one second: no PPS time")

    def pps_time(c):
        i = bisect.bisect_right(pulses, c) - 1
        if 0 <= i < len(pulses) - 1:
            return i + (c - pulses[i]) / (pulses[i + 1] - pulses[i])
        return None

    t = {}
    late = []
    frame = None
    for kind, c, n in stamps:
        if kind == "F":
            frame = c
            if (p := pps_time(c)) is not None:
                t[n] = p
        elif kind == "D" and frame is not None:
            late.append((c - frame) / hz * 1e6)
    print(f"frames={len(t)} ({min(t)}-{max(t)}) missing={max(t) - min(t) + 1 - len(t)}")
    print(f"on_trans_finished after the DMA interrupt's first act: "
          f"mean {st.fmean(late):.1f} us, sd {st.pstdev(late):.1f}, max {max(late):.1f}")

    # Steady frames: after the last write, once it has taken effect.
    start = max([n for n, _, _ in writes], default=0) + SETTLE + 1
    steady = [n for n in sorted(t) if n >= start]
    k, res = fit(steady, [t[n] for n in steady])
    nominal = base * LINE_S
    print(f"\nafter the last step, frames {steady[0]}-{steady[-1]}:")
    print(f"  frame period {k:.9f} s; the sensor's clock is {(nominal / k - 1) * 1e6:+.3f} ppm "
          f"against {base} lines at {LINE_S * 1e6:.4f} us")
    print(f"  drift against the pulse {(k - 1) * 1e6:+.3f} us a frame")
    print(f"  from one straight line: sd {st.pstdev(res) * 1e6:.2f} us, "
          f"worst {max(map(abs, res)) * 1e6:.2f}")
    print("  by minute: frames, period-1s (us), sd about the minute's own line (us), worst (us), sensor C")
    for i in range(0, len(steady) - 59, 60):
        w = steady[i:i + 60]
        k, r = fit(w, [t[n] for n in w])
        c = [v for n, v in temps if w[0] <= n <= w[-1]]
        print(f"    {w[0]:5d}-{w[-1]:<5d} {(k - 1) * 1e6:+9.3f} {st.pstdev(r) * 1e6:7.3f} "
              f"{max(map(abs, r)) * 1e6:7.3f} {st.fmean(c) if c else float('nan'):6.1f}")

    print("\nsteps: the frame period in lines, less the mean of the 10 before the write")
    print("  period +k is from frame W+k-1's end to frame W+k's, W the frame ending before the write")
    for n, new, ms in writes:
        per = {m: (t[m] - t[m - 1]) / LINE_S for m in range(n - 9, n + 8) if m in t and m - 1 in t}
        before = [per[m] for m in range(n - 9, n + 1) if m in per]
        if len(before) < 5:
            continue
        ref = st.fmean(before)
        got = " ".join(f"+{m - n}:{per[m] - ref:+.2f}" for m in range(n + 1, n + 8) if m in per)
        print(f"  W={n} to {new} lines, {ms} ms after the frame end: {got}")


if __name__ == "__main__":
    main(sys.argv[1])
