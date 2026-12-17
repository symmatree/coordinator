# Flight-data layout on the NAS

The shared datasets NAS holds one directory per flight. fleet-control writes what a flight
collected into it, and the flight-analysis runner ([analysis/runner.py](../analysis/runner.py)) unpacks that and writes derived
products beside it. Every artifact lives at a path a consumer can compute from the flight
directory plus, where relevant, a node and a session id -- so a consumer resolves a path
rather than globbing for a file.

What the streams mean and which clock each is on is
[flight-data-interpretation.md](flight-data-interpretation.md); how a flight gets here is
[post-flight-collection.md](post-flight-collection.md).

## Share and platform

```
<nfs>:/volume2/datasets/flights/          -> mounted /mnt/flights in-cluster
  <platform>/                             e.g. rekon10/
    <flight>/                             one directory per flight (the unit of everything below)
    archive/<flight>/                     flights out of the nightly run
```

The runner reads only `<platform>/<flight>/` (`flights()` in
`analysis/runner.py`), so a flight moved under `archive/` drops out of
the nightly run. Rendered outputs are derived data on the NAS, not source-controlled; the
source of truth for code is the repos.

### Flight-directory naming

`YYYY-MM-DD-<slug>` for a flight (`2026-11-29-autotune`), `bench-YYYYMMDD-<slug>` for a bench
run (`bench-20261130-two-cameras`): date first, so it sorts, then a short human slug. The
directory name is the human key for a flight; nothing downstream parses meaning out of the FC
log's filename. fleet-control takes the name it is given as one path segment of letters, digits,
dot, dash and underscore. `archive/` holds older names (`260712-crash`, `2026-06-29-squirrelly`,
`prehistory`).

## The invariant: capture is immutable, derived is separate

**Preserve what the FC and the devices recorded, byte for byte, and keep everything recomputed
out of that space.**

- **The FC `.bin`, the session bundles and `captures/` are source.** Automation reads them and
  never writes into them, except that the runner extracts the bundles into `captures/`.
- **Everything derived lives under `derived/`** (the per-`.bin` flight-analysis outputs at the
  flight root are the exception), is overwritten as the derivation changes, and carries
  provenance. Losing a derived file costs a rerun; losing a capture is not recoverable.

## The tree

```
<flight>/
  fc-log-<id>.bin                   # SOURCE: an FC dataflash log, named by its number on the FC.
                                    #   Older flights carry the FC's own name ("2026-10-30 14-45-24.bin");
                                    #   the runner also reads fc/*.bin.
  <node>_<session>.tar.zst          # SOURCE: one session bundle (coord sessions package)
  collected/<node>_<session>.json   # one per contribution: node, session, file, bytes, sha256,
                                    #   whether the source was deleted. fc-log-<id> is a session here.
  NOTES.md                          # optional human narrative for this flight
                                    #   (PUT /flights/<flight>/notes)
  flight-analysis-<logstem>.ipynb   # per .bin, with .json (its stats) and .polisher.json (its provenance)
  manifest.json                     # written by the flight-analysis notebook: input, parameters,
                                    #   key flight facts

  captures/                         # SOURCE: the bundles, extracted by the runner
    <node>/                         #   the device's hostname: coordinator, campod-ne, ...
      <boot-id>/                    #   kernel boot id. A SESSION IS A BOOT.
        manifest.json, manifests/   #   bundle manifest (per-file sha256, the journal's fate)
        journal.log                 #   journalctl -b for this boot
        collectd/                   #   this boot's samples, from /var/log/collectd/<boot-id>/
        pps.log                     #   the pps journal namespace for this boot
        # campod: <node>_<seq>_<ts>.jpg + .json, frames.jsonl, accel-*.jsonl on an
        #   instrumented pod -- containers/campod-camera/README.md
        # coordinator: timesync.jsonl, fc_time.jsonl, vehicle.tlog
        #   (containers/coordinator-mavlink/router.py), and oak-capture's files when an OAK is
        #   aboard (containers/oak-capture/README.md)

  ground/                           # SOURCE: the ground station's record (POST /flights/<flight>/ground)
    <start>-armed-<a>-disarmed-<d>.tlog   # cut at disarm by tlog-split; cluster time
    <start>-noflight-<why>.tlog           # a session that never armed
    <name>.tlog.part                      # a tlog still being written when collected, kept by name
    mlrs-<name>.tlog                      # the mLRS link's tlog (share's mlrs/), same naming
    backpack-metrics-<YYYY-MM-DD>.json    # every backpack_* series over the range, from Mimir

  derived/                          # DERIVED: the runner's per-flight set, and hand-run notebooks
    polisher.json                   #   provenance, one entry per product
    time-sync.*, vehicle-health.*, link-map-<logstem>.*,
    vibration-spectrogram-<pod>.*, image-sharpness-vs-motion-<pod>.*
```

`captures/` is the vehicle's view and `ground/` is the ground station's. They are different
observers and neither substitutes for the other: a ground-side link dropout is invisible to the
vehicle, and the reverse.

## Frames and formats for derived geometry

Anything a flight's data becomes in space -- point clouds, occupancy grids, meshes, paths, survey
points -- is written in the site's frame and in a format that says so. The frame is set in the
facts repo, `geospatial/frames-and-datums.md`: NATRF2022 as realized by the RTK base, heights
stored ellipsoidal, an east-north-up (ENU) working frame at the base in metres, and a projected
grid (SPCS2022, UTM 17N until then) only for exchange. Which frame each flight stream is in is in
[flight-data-interpretation.md](flight-data-interpretation.md#positions-which-frame-and-which-height).

| data | format | the frame is carried in |
|---|---|---|
| point clouds | LAS/LAZ; COPC for large clouds | the file's CRS record, plus the ENU origin if in ENU |
| occupancy and other volumes | OpenVDB (`.vdb`) | grid metadata: frame, origin, voxel size |
| meshes | PLY or OBJ; glTF for scenes | a sidecar `<file>.frame.json` |
| paths and point features | GeoJSON (geodetic), or CSV with named columns | the file, or a sidecar |
| analysis arrays | Zarr or HDF5 | the array's attributes |

A `.frame.json` sidecar names the frame (`site-enu`, or an EPSG code), the height type
(ellipsoidal, or the geoid model for an orthometric height) and the epoch. Conversions go through
a library that knows the datums (PROJ/pyproj), not hand-entered offsets. A product in any other
frame or format is converted on the way in, not stored as found.

## Who writes what

Each owner describes its own outputs; this file only places them.

- **fleet-control** -- the `.bin`s, the bundles, `collected/`, `NOTES.md` and `ground/`:
  [containers/fleet-control/README.md](../containers/fleet-control/README.md), "Collecting a
  flight" and "The ground station's own record of a flight".
- **The device** -- what a bundle carries: `device-sw/cli/coord-sessions`.
- **tlog-split** -- the ground tlogs, on the `ground-tlogs` share before fleet-control copies them:
  tiles `tanka/environments/mavproxy/TLOG-SPLIT.md`.
- **The flight-analysis runner** -- extraction into `captures/`, the per-`.bin` notebook and the
  per-flight set under `derived/`, with their provenance and freshness rules:
  [flight-analysis-runner.md](flight-analysis-runner.md). Which notebooks make up the set is
  [analysis/README.md](../analysis/README.md).

## Finding a flight's sessions

`captures/*/*/` is the list of a flight's sessions (0..n): its levels are node and boot id, so
enumerating them is a structured walk. A session's files are at computed names inside its
directory. `analysis/coordinator_captures.py` indexes `captures/<device>/<session>/` this way.

Flights before 2026-09-26, all now under `archive/`, have the coordinator's captures under the
OAK-D MxId with an ISO-stamped session, `captures/<MxId>/<YYYYmmddTHHMMSSZ>/`; some also have
VIO `.feat` files, in the session or at the flight root. Which boot each such session belonged
to was never recorded, so they are not migrated.

## NAS housekeeping

Synology puts `@eaDir/` and `Thumbs.db` throughout the share. Listing and processing tools skip
them; the runner skips `@`- and dot-directories.
