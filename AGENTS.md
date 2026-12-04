# AGENTS.md -- operating this repo's systems

Repo-specific operating rules for coordinator. General agent conduct is in
`agents/conduct.md` in dotfiles-symm (see [CLAUDE.md](CLAUDE.md)); this file is the
part that only applies here.

## Read the procedure before proposing a device action

Anything that touches the vehicle -- the coordinator, the campods, the FC -- has a standard
procedure. Read it before suggesting a way to do something, and use it as written. A
hand-rolled alternative leaves the operator unable to say what ran on the vehicle and breaks
the record later analysis depends on.

- **Fleet-control is the interface to the devices.** `https://fleet.tiles.symmatree.com`.
  Routes and what each one costs the device:
  [containers/fleet-control/README.md](containers/fleet-control/README.md).
- **Bench cycle, collect, and reading what came back:** [docs/campod.md](docs/campod.md),
  "Running it". `harness/bench_cycle.py` is that chain.
- **Collecting a flight:** `GET /nodes/<node>/sessions` for each node, then one
  `POST /flights/<flight>/collect` naming the sessions and FC logs. Bundles land in the
  flight's directory on the NAS.
- **Unpacking and analysing:** the flight-analysis runner in `tiles`
  (`tanka/environments/flight-analysis/runner.py`) owns extraction (`extract_bundles`) and
  the per-flight notebook set; layout is [docs/flight-data-layout.md](docs/flight-data-layout.md).
- **A per-flight FC metric** -- GPS and RTK state, vibration, IMU clipping, EKF variances,
  arm and mode events, battery, altitude -- comes from that flight's
  `flight-analysis-<logstem>.ipynb`, from its agent-readable stats cell, not from a parse of
  the `.bin` written for the question. The notebook carries assumption checks that an ad-hoc
  script skips, such as marking a run's analysis unreliable when vibration or clipping is high.
- **A machine's timestamp on FC time** -- a still, an accel sample, a frame -- comes from that
  flight's `derived/time-sync-fc-map.csv`, through `analysis/clock_join.py`'s `load_fc_map`, not
  from reading the wall time as UTC. `time-sync.ipynb` builds it from the PPS edges both sides
  logged; the method is [docs/flight-data-interpretation.md](docs/flight-data-interpretation.md),
  "Getting to FC time".
- **FC configuration** changes are a PR editing a fragment in `ardupilot/inputs/`, see
  [ardupilot/README.md](ardupilot/README.md).

If a procedure does not fit what is needed, say so and propose changing it; do not route
around it.

## Touching the devices

The vehicle is the only test article and the data-collection platform; an ad-hoc run on it
pollutes the record, and concurrent access breaks work in both directions (a probe during a
log download corrupts the download; a power pull during an unannounced test ends the test).

- **Ask for the exact action first**, reads included: an ssh login, an `ls`, an scp of a
  scratch script. Permission covers that task and ends with it. Say in the same message what
  you put on the device and where, and remove it when done; `/tmp` on the coordinator is
  tmpfs, so a file left there holds RAM.
- **Use fleet-control wherever it covers the need.** Raw ssh is for the gap, with
  permission: `ssh -i ~/.ssh/OnePKey -o IdentitiesOnly=yes pi@<host>`. Never take the fleet
  key out of fleet-control's cluster secret.
- **A running device is configure, power, collect.** The only live operation is stopping it
  (`POST /nodes/<node>/stop`) and then two minutes with nothing touching it, before any ssh
  read, `journalctl` included. The stop answering means the units are out, not that the box
  has settled; reading it straight away is what keeps it from settling.
  `GET /status` quiesces every node; `GET /pods` costs the devices nothing.
- **Merged code reaches a device by a converge through fleet-control**, which is Seth's step.
  Never apply an unmerged branch or drive `ansible-playbook` from a workspace clone: code
  written to be reviewed reaches the device only as the reviewed version. Do not hand-edit
  what a converge manages, either.
- **A one-off action can be done by hand.** When Seth agrees that something is not worth
  making into code -- erasing the FC's logs, say -- ask for that exact action, run it, and say
  what ran and where.
- **Say when a long operation starts** -- an offload, a transfer, a converge -- and what
  would disrupt it, so it can be protected.

## Naming motors

Name rekon10's motors by corner -- NE, NW, SE, SW, nose up -- and get every label from
[`analysis/motors.py`](analysis/motors.py). The table, and how it was checked against flight
data, is in [docs/rekon10/ardupilot.md, "Which motor is which"](docs/rekon10/ardupilot.md#which-motor-is-which).

- **ESC index and FC output are not the ArduPilot motor number.** Outputs 1-4 are Motor1,
  Motor3, Motor4, Motor2. Map ESC index to motor with `motors.esc_motors(parms)` before you
  say which motor did anything.
- **Front pair against rear pair is fore/aft.** NE + NW against SE + SW, which is ESC 0 + 1
  against ESC 2 + 3, is the forward-CG split (coordinator#169). A diagonal is NE + SW against
  NW + SE; don't call a front/rear difference diagonal.
