# Post-flight collection

Getting one flight's records off the vehicle and the cluster into its directory on the NAS.
fleet-control does it; this page says where each part is described.

- **The procedure:** [AGENTS.md](../AGENTS.md), "Collecting a flight". Read
  `GET /nodes/<node>/sessions` and `GET /nodes/coordinator/fc-logs`, then one
  `POST /flights/<flight>/collect` naming the sessions and FC logs; `POST /flights/<flight>/ground`
  for the ground tlogs and the backpack series; `PUT /flights/<flight>/notes` for `NOTES.md`.
- **The routes and what each one writes:**
  [containers/fleet-control/README.md](../containers/fleet-control/README.md), "Collecting a
  flight", "The FC's dataflash logs", "The ground station's own record of a flight" and "The
  flight's description".
- **The device half:** `device-sw/cli/coord-sessions` (what a session bundle carries, its
  manifest, and the manifest's `journal` key) and `device-sw/cli/coord-fc-log` (the dataflash
  transfer), with [device-sw/README.md](../device-sw/README.md).
- **Where it lands:** [flight-data-layout.md](flight-data-layout.md).
- **Unpacking and the per-flight analysis:** the flight-analysis runner in `tiles`,
  `tanka/environments/flight-analysis/runner.py`.
- **What the streams mean, and which clock each is on:**
  [flight-data-interpretation.md](flight-data-interpretation.md).
