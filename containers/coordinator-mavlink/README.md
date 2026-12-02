# coordinator-mavlink

The coordinator's MAVLink router (Python, pymavlink) on the FC link: arm file, FC-link and
UTC-offset files, per-session `vehicle.tlog` / `timesync.jsonl` / `fc_time.jsonl`, the panel
line as `STATUSTEXT`, and an idle visual-odometry pose path (coordinator#313). What it does, its
environment and its tests: [docs/coordinator-mavlink.md](../../docs/coordinator-mavlink.md).

- Unit: [`stacks/coordinator/coordinator-mavlink.container`](../../stacks/coordinator/coordinator-mavlink.container).
- Tests: `python3 test_router.py` (needs pymavlink); the image build runs it, so a failing test
  fails the build.
- Image: `ghcr.io/symmatree/coordinator-mavlink`, built by
  `.github/workflows/build-containers.yaml`.
