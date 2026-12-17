# The flight-analysis runner

[`analysis/runner.py`](../analysis/runner.py) runs the per-flight notebook set from
[`analysis/`](../analysis/) against every flight on the raconteur NAS. Which notebooks make up the
set, and what each reads and writes, is [`analysis/README.md`](../analysis/README.md) (*What runs on
every flight*); this page is the mechanics. The Argo workflow that runs it -- schedule, NAS mount,
image, placement, memory -- is tiles
[`tanka/environments/flight-analysis/`](https://github.com/symmatree/tiles/tree/main/tanka/environments/flight-analysis).

The workflow clones this repo's `main` and runs `analysis/runner.py` from that checkout, with the
checkout as the working directory so a notebook finds the `analysis/` modules. A merged change to
the runner or a notebook takes effect on the next run.

## One flight, now

A flight just collected does not wait for the nightly. The same workflow takes a `flight`
parameter, `<platform>/<flight>`, and the runner then does exactly what the nightly would do for
that flight and nothing else, writing into its directory with the same provenance:

```bash
argo submit -n flight-analysis --from workflowtemplate/flight-analysis \
  -p flight=rekon10/2026-12-06-four-no-cap --watch
```

Runs of the workflow take one lock, so a single-flight run and the nightly queue behind each other
rather than writing the same files at once. The nightly is the backstop: it catches anything not
run by hand, and reruns every flight whose notebook or inputs changed.

## What one run does

A flight is `/volume2/datasets/flights/<platform>/<flight>/`, and only that level is read.
`<platform>/archive/` holds flights that are kept but no longer run; nothing beneath it is a flight.

For every flight directory (one holding a `.bin`, at its root or under `fc/`, or a session bundle),
in this order:
   - **extract** each `<node>_<session>.tar.zst` at the flight root into `captures/`. The tar
     paths are `<node>/<session>/...`, so the result is the canonical `captures/<node>/<session>/`
     tree. A `.bundle-sha256` marker in the session directory (the sha from
     `collected/<node>_<session>.json`, or computed) makes this idempotent; the bundle stays.
   - **`analysis/time-sync.ipynb`** once -> `derived/time-sync.{ipynb,json}`.
   - **per DataFlash log** at the flight's root or under its `fc/` -- a `.bin` whose first bytes are
     the DataFlash header, so a firmware image or a fixture with that suffix is named in the log and
     skipped (coordinator#193): **`analysis/flight-analysis.ipynb`**, the executed `.ipynb`
     beside the log, with `flight-analysis-<stem>.json` (its agent-readable stats, including the
     sortie times -- arm, motors released, liftoff, touchdown, disarm -- from the FC's land
     detector, and the intervals the other notebooks work over: `flying`, liftoff to touchdown;
     `armed`, arm to disarm; and `collecting`, the list of spans the pods capture in, from the
     collect starts and stops the FC echoes (the `NVF` "collect" rows `payload-collect.lua` logs,
     from a mission's markers or, since coordinator#999, a bench's `coord collect`), or the armed
     span on a log from before the markers. A log the FC was never armed in (a bench run) has no
     `flying` and is armed for its whole length, so the per-pod analyses still run on it; one from
     before coordinator#999, with no collect start, also collects for its whole length) and `flight-analysis-<stem>.polisher.json`. It runs after `time-sync` because
     its links section takes the coordinator session paired with the log, and the armed window in
     UTC, from `time-sync.json`; its inputs are the `.bin`, that session's `vehicle.tlog` and
     `ground/*.tlog*`, so a newly collected tlog re-runs it.
   - **`analysis/vehicle-health.ipynb`** once -> `derived/vehicle-health.{ipynb,json}`, on
     every `.bin` and every session; a bench cycle gets it too.
   - **per `.bin`**, `analysis/link-map.ipynb` -> `derived/link-map-<log>.{ipynb,html,png,json}`,
     fresh while the log, the coordinator's sessions, `ground/backpack-metrics-*.json` and
     `ground/mlrs-*.tlog*` are
     unchanged.
   - **per `.bin`**, `analysis/power-sensors.ipynb` -> `derived/power-sensors-<log>.{ipynb,json}`
     and its figures, over the armed interval; fresh while the log and its
     `flight-analysis-<stem>.json` are unchanged.
   - **per campod session**, `analysis/vibration-spectrogram.ipynb` when the session has an
     `accel-*.jsonl` with at least one sample batch after its header line, and `analysis/image-sharpness-vs-motion.ipynb` when it has a
     non-empty still, each on
     the `.bin` that `derived/time-sync.json` (`pod_session_fc_log`) pairs the session with ->
     `derived/<notebook>-<pod>.ipynb` plus whatever the notebook writes itself. A
     directory with bundles and no DataFlash log (a bench cycle) gets the extraction,
     `time-sync` and `vehicle-health` only, since the others need a `.bin`. A session
     time-sync could not pair, or one `time-sync-fc-map.csv` has no edges for, is skipped and says
     so in the log; `time-sync.json`'s `fc_map` says why a session has none.

A notebook that fails does not stop the flight's other notebooks; the run still ends failed,
naming it.

## Output layout

```
<flight-dir>/
  fc-log-22.bin                      -- source (read-only)
  campod-sw_<session>.tar.zst        -- source, as collected
  collected/campod-sw_<session>.json -- the collection index (bytes, sha256)
  flight-analysis-fc-log-22.ipynb
  flight-analysis-fc-log-22.polisher.json   -- provenance of that log's flight-analysis run
  captures/<node>/<session>/         -- the bundle, unpacked; .bundle-sha256 inside
  derived/
    time-sync.{ipynb,json}, time-sync-*.png
    time-sync-fc-map.csv               -- every machine's wall time against FC time, at the PPS edges
    vehicle-health.{ipynb,json}, vehicle-health-*.png
    link-map-<log>.{ipynb,html,png,json}, link-map-<log>-time.png
    power-sensors-<log>.{ipynb,json}, power-sensors-<log>-*.png
    vibration-spectrogram-<pod>.{ipynb,json}, vibration-*-<pod>.png
    image-sharpness-vs-motion-<pod>.{ipynb,json}, image-*.png
    polisher.json                    -- one entry per derived product
```

Every notebook run is bounded by papermill's `PAPERMILL_TIMEOUT_S` (default 3600) per item,
counted as that item's failure; the workflow itself has `activeDeadlineSeconds` 72000 and no
retry, so a wedged night ends before the next one starts and nothing retries inside it. The
executed notebook is the product; nothing renders it to PDF.

The provenance files use RO-Crate-compatible field names (`instrument`, `object`, `result`,
`startTime`, `endTime`): the notebook's git **blob** sha, the sha256 of every input, the image
digest, and output file hashes. `derived/polisher.json` is a map keyed by product
(`time-sync`, `vibration-spectrogram-campod-sw`, ...).

## Freshness / incremental runs

A product is **skipped** when its provenance entry already records the current notebook blob sha
and the same input shas: the `.bin`, the paired coordinator session's `vehicle.tlog` and the ground
tlogs for flight-analysis; every `.bin` and every session bundle for
time-sync; the paired `.bin`, the session bundle, that `.bin`'s `flight-analysis-<stem>.json` and
`derived/time-sync-fc-map.csv` for a per-pod notebook, which takes its liftoff and touchdown from
the first and places its samples on FC time through the second.

This means:
- New `.bin` files and new bundles are always processed.
- If a notebook's content changes, every product it made re-runs on the next run. Unrelated
  commits to this repo do not: the sha is the notebook's blob hash, not the repo HEAD.
- To force reprocessing: delete the log's `flight-analysis-<stem>.polisher.json` (and a legacy
  `polisher.json` beside it, if any) or the entry in `derived/polisher.json` (a derived product). Deleting `captures/<node>/<session>/.bundle-sha256`
  re-extracts that bundle.
