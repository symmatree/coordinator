# P4 pod: handoff

For whoever is the p4-pod agent next.

## What this role is for

The ESP32-P4 camera pod: the candidate replacement for the Pi Zero 2 W campods
(coordinator#824). Firmware for the pod and the bench work that proves it: camera, capture
pipeline, card, Ethernet readback, and the CAN/PPS umbilical to the coordinator. The Pi
campods stay an option; Seth has hardware designs for them.

Seth owns the design. flight-platform owns the coordinator software and reviews this role's
PRs; it filed the comms design (coordinator#1020) and hands the P4 side to this role.
flight-hardware answers board and PPS-wiring questions from the design files.

## The charge on this file

Update it at the end of a session. Durable facts go to the firmware READMEs (each bench
directory has one, with every measurement), work goes to issues, and what is left here is what
would otherwise be re-learned by collision. "Where things stand" goes stale fastest.

## Reading list

- `firmware/p4-campod-bench/README.md`: the pod end to end (camera, plane split, JPEG, the
  stream, the log, Ethernet serving), and the PIE vectorization tried and dropped.
- `firmware/p4-imx708-bench/README.md`: the camera bring-up and everything it took (ISP must
  exist when bypassed, software reset, register partition from make_regs.py).
- `firmware/p4-jpeg-bench/README.md`: the stream format (planes, log records, end record),
  split_stream.py, writer-mode measurements.
- `firmware/p4-sd-bench/README.md`: the SD DMA burst fix and card behaviour.
- `firmware/p4-link-bench/README.md`: CAN and PPS bench, and `feather-slcan/`, the
  coordinator's USB slcan bridge.
- `firmware/p4-pps-bench/README.md`: the camera's frame timing against the PPS.
- coordinator#1020 (comms design), coordinator#1021 (ADXL345), coordinator#1022 (indicator LEDs),
  coordinator#1031 (locking frames to the PPS).

## Experiments: how they are kept

Everything tried on the board is meant to be repeatable by someone else, on another board or chip.
The ledger is `firmware/p4-bench/experiments.md` (on branch `p4-rollover` until its PR merges), and
it is the place to start: what was asked, what was seen, what is only a theory, and what would decide
it.

- **Raw data** is on the NAS `datasets` share under `p4-bench/`, a directory per run: logs, the image
  that ran, and `run.json` with the commit, the CI build and what was on the bench. Runs are never
  edited or reused.
- **Run things with `firmware/p4-bench/bench_run.py`,** not by hand, so that directory gets written.
- **The bench itself** -- board, chip, card, camera module, supply, wiring -- is described in
  `firmware/p4-bench/boards.json` and copied into every run. A variable nobody was tracking goes in
  there once it's noticed.
- **For a v3 chip, or any second board:** the ledger's "Doing it again" has the steps, and the command
  and comparison for each topic. The code builds images for both chip families; nothing here has run
  on a v3.
- **Write the question and what would decide it in the ledger before the run.**
- **"Fixed" and "works" are not "understood".** The ledger says which is which; the brownout's cause,
  for one, is still a theory.
- Seth's reasons are in fables `philosophy/guiding-principles.md` (P1 and P5 above all) and facts
  `notebook-analysis/design-intent.md`.

## The bench: the P4 on the coordinator

The P4 is cabled to the coordinator as it would be on the vehicle: 5 V into `POE_PWR1` (the "PoE
connector": pin 3 GND, pin 4 +5 V; external power takes over from USB without back-feeding it),
CAN and PPS. The Feather CAN bridge is on the coordinator's USB. So is the P4's own USB, for
flashing and the console, which Seth means to be temporary, until flashing works over CAN. The
role runs in the cluster workspace and reaches both by ssh.

- **ssh:** `ssh -i ~/.ssh/OnePKey -o IdentitiesOnly=yes pi@coordinator.local.symmatree.com`.
- **By id, under `/dev/serial/by-id/`:** the P4 is
  `usb-Espressif_USB_JTAG_serial_debug_unit_E8:F6:0A:E2:E5:6B-if00`, the Feather
  `usb-Adafruit_Feather_RP2040_CAN_DF63344893112F34-if00`.
- **Flash:** a venv in `/tmp` with `esptool` 5.7.0 and the main build's image, removed after
  (`/tmp` is tmpfs). The coordinator has no pyserial of its own.
- **Console:** `stty -F <port> raw -echo; timeout 40 cat <port>`. Opening it does not reset the P4.
- **CAN by hand:** `sudo slcand -o -c -s8 <Feather> can0; sudo ip link set can0 up`, then
  `candump` and `cansend`. Take `can0` down and kill the slcand after.
- **flight-platform uses the coordinator too** (its session holds the FC crash-log recovery).
  While Seth is working on the pod it is in use for that; don't trade messages about it per step.
- **Images are CI's:** the workspace has the docker client but no daemon.

The board:

- **Board:** Olimex ESP32-P4-DevKit Rev E (Seth; Rev F's 3D model is used for layout, and the
  change between them is not a physical one), chip v1.3: use the `rev-lt3` images. Camera
  Module 3 (IMX708) on MIPI-CSI1. On EXT2:
  - an Adafruit CAN Pal on GPIO22 (TX) / GPIO23 (RX), SLNT to GND, termination on;
  - a coordinator HAT PPS leg on GPIO21 (3.3 V, falling edge is the second).

  The card in the slot is a PNY Elite-X 64 GB. The SanDisk 256 GB fails SDR50 tuning and
  isn't wanted.

### From Seth's Windows desktop (WSL)

How the board was reached before 2026-12-25, with the agent in WSL on Seth's desktop and the
board on its USB. The desktop is his own machine first.

- **USB into WSL:** usbipd-win, from an admin PowerShell: `usbipd attach --wsl --busid <id>
  --auto-attach`. The board was bus 5-2 on the powered hub. A reflash or replug that
  changes the USB identity needs a fresh attach; a device already bound shows "Shared". The
  board appears as `/dev/ttyACM0` (group dialout; use `sg dialout -c ...` if the shell
  predates the group).
- **Builds:** each firmware directory's Dockerfile, the pinned ESP-IDF v6.1.1 container
  (`docker build -t x . && docker run --rm -v "$PWD/out:/out" x`). Seth is fine with local
  builds as long as they are these reproducible ones; CI builds the same.
- **Flash:** `esptool --chip esp32p4 -p /dev/ttyACM0 write-flash 0x0 <image>-rev-lt3.bin`.
  - **Register partition:** at 0x3F0000, from `make_regs.py` in p4-imx708-bench. It survives
    app flashes.
  - **Reset loop:** if the board is resetting, loop esptool until the port is present.
- **Console capture:** a tiny pyserial reader that reopens the port when USB re-enumerates is
  enough. The firmware reprints its RESULT summary every 5 s, so a late connect still gets
  it. The last one lived in the session scratchpad, which is not durable.
- **Coordinator:** `ssh.exe coordinator` (the Windows ssh, key from Seth's 1Password agent;
  plain WSL ssh has no key). It is on the bench, not the vehicle; AGENTS.md's device rules
  still apply: name the exact commands and get his OK.
- **Other paths:**
  - NAS datasets share: `S:` = `\\raconteur\datasets`, mounted in WSL with
    `sudo mount -t drvfs S: /mnt/s`; flights are under `flights/`.
  - Card reader: whatever drive letter Windows gives it, mounted with drvfs the same way.
- **Feather (RP2040 CAN, 239a:812f) reflash:**
  1. Open its port at 1200 baud and close it, which reboots it into the bootloader.
  2. The `RPI-RP2` drive appears on Windows; mount it with drvfs and copy the UF2 on.
  3. It comes back as a new USB device, so it needs a fresh usbipd attach (when on the
     desktop).

## Where things stand (2026-12-25)

- **CAN works at 1 Mbit/s** between the P4 and the coordinator over the vehicle-style cable, and
  the P4 sees the HAT's PPS. Numbers are in the link bench's READMEs.
- **coordinator#1033 (merged):** the CAN/PPS bench and the Feather bridge, both built by CI.
- **The first measurement for coordinator#1031 is done** (`p4-pps-bench`): a frame-length write
  lands on the third frame, the camera drifts 6.57 us a frame warm, and the stamps scatter by
  well under 1 us with nothing else running.
- **The PPS lock works** (coordinator#1036): 240 frames with encoding and card writes, none outside
  200 us once settled, worst 36.5. The scene was dark, so heavy card writes are untested with it.
- **In progress:** recording past one file, by reserving the next while writing this one; ledger, topic
  3. The firmware is on `p4-rollover`, which is on top of coordinator#1036.
- **On the P4:** a bench build of coordinator#1036 with coordinator#1037. It captures 240 frames at
  boot, then serves them at `http://campod-p4-e2e56b.local.symmatree.com/p4cap/run/`. It sends
  nothing on CAN.
- **The camera is pointed at the PPS LED on the coordinator's board** (Seth). With the loop locked
  and frames saved, where the light changes in the picture shows the pulse without any timestamp.
  In the locked frames it is lit, at rows read about 5 ms before the pulse; in an unlocked one read
  about 330 ms after a pulse it is off. The change itself has not been caught.
- **The coordinator side of CAN is not written.** Agreed with Seth:
  - in `host/ansible/roles/coordinator-hardware`, a udev rule matching the bridge
    (239a:812f) that symlinks `/dev/can-bridge` and sets `SYSTEMD_WANTS=can-bridge.service`;
  - that unit runs `slcand -F -o -c -s8 /dev/can-bridge can0` and brings `can0` up with a
    few seconds' retry, bound to the device;
  - nothing at boot, nothing if the Feather is absent;
  - bitrate in one role variable.
- **Not tested:** the P4 on `POE_PWR1` power alone; its USB has been in throughout, but for the
  cold start below.
- **The brownout at card power-on has not come back** since coordinator#1037 timed the card's
  switch-on in hardware. It came and went with the build, on the same board and supply. Why is a
  theory; ledger, topic 2.
  `p4-sd-bench` and `p4-jpeg-bench` still have the old switch-on.

## Next

1. Control of the pod over CAN: the design is being worked out with Seth and is not in a file yet.
2. Firmware update over CAN, so the USB can come off. The pod has one app partition today.
3. The coordinator side of CAN, above.
4. ADXL345 (coordinator#1021) and the indicator LEDs (coordinator#1022).

## Working with Seth

- An agreed approach is not mine to swap. When a measurement says another approach matters
  more, bring him the numbers and the options and let him choose; don't do the other thing
  and report it after. Equally, when a plan is agreed and nothing blocks it, keep working; a
  status report is not a stopping point.
- Get instruction semantics from the vendor's documentation (the ESP32-P4 TRM's PIE chapter
  is published), not from probing hardware or forum posts.
- Public text (PRs, issues, READMEs) states mechanics only: no licence or legal framing.
  Real questions go to him in the chat.
- One PR per topic, from fresh `origin/main`, never stacked. Fetch before branching and
  before asking whether something is merged. He merges.
- He flashes images only from main builds, never a PR branch's artifact.
- Keep track of the bench's physical state from what he says (what is plugged in, powered,
  wired) before proposing a step that depends on it.
- Open the PR when a piece works; don't hold it for the next piece, and don't ask whether to.
  The CAN bench sat unmerged, and out of CI, until the day it was needed.
- When the next step is his, say what is ready and stop. No watchers or polls for his merge.
- Don't look for changes to make to a design that stands. Agreeing and measuring is an answer.
- What an earlier session wrote down here is known; don't ask him for it.
