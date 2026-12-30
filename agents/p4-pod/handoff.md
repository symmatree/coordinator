# P4 pod: handoff

For whoever is the p4-pod agent next.

## You do not merge. Ever.

**Seth merges. You do not run `gh pr merge`. Not a small one, not a green one, not one you are sure of, not one he
says is good.** No auto-merge, no pushing to main, no merging through the API either.

You will think he just told you to. He didn't. On 2026-12-30 he wrote "why don't we merge this increment if you believe
it's correct"; the agent had read "He merges" in this file, decided this was the exception, and merged
coordinator#1042. It was not the exception. His answer: "Never never ever merge a pr unless I expressly and directly tell
you to and give you permission for a very bounded time and task, which I basically never do."

So these are not permission: "why don't we merge it", "let's merge this", "looks good", "go ahead", "move
forward", approval of the plan the PR is part of, or your own confidence. If you are working out whether a
sentence lets you merge, it doesn't. Mark the PR ready, say it is ready, and stop.

## What this role is for

The ESP32-P4 camera pod: the candidate replacement for the Pi Zero 2 W campods
(coordinator#824). Firmware for the pod and the bench work that proves it: camera, capture
pipeline, card, Ethernet readback, and the CAN/PPS umbilical to the coordinator. The Pi
campods stay an option; Seth has hardware designs for them.

Seth owns the design. flight-platform owns the coordinator software and reviews this role's
PRs; it filed the comms design (coordinator#1020) and hands the P4 side to this role.
flight-hardware answers board and PPS-wiring questions from the design files.

## The charge on this file

Keep a draft PR of it open and update it as you go: a session can end without warning. Durable facts go
to the firmware READMEs (each bench directory has one, with every measurement), plans to issues, designs to
`docs/`, and what is left here points to them and says what would otherwise be re-learned by
collision. "Where things stand" goes stale fastest.

## Reading list

- `docs/pod-model.md` (coordinator#1041): what a pod can be told and what it says, over any channel. The firmware is
  being written to it.
- coordinator#1043: the firmware's plan, and why coordinator#1039 is not to be merged.
- `firmware/p4-campod-bench/README.md`: the pod end to end (its modules, camera, plane split, JPEG, the
  stream, the log, Ethernet serving), and the PIE vectorization tried and dropped.
- `firmware/p4-imx708-bench/README.md`: the camera bring-up and everything it took (ISP must
  exist when bypassed, software reset, register partition from make_regs.py).
- `firmware/p4-jpeg-bench/README.md`: the stream format (planes, log records, end record),
  split_stream.py, writer-mode measurements.
- `firmware/p4-sd-bench/README.md`: the SD DMA burst fix and card behaviour.
- `firmware/p4-link-bench/README.md`: CAN and PPS bench, and `feather-slcan/`, the
  coordinator's USB slcan bridge.
- `firmware/p4-pps-bench/README.md`: the camera's frame timing against the PPS.
- coordinator#1020 (what the coordinator should see and command), coordinator#1021 (ADXL345), coordinator#1022
  (indicator LEDs), coordinator#1031 (locking frames to the PPS), coordinator#1044 (the CAN bridge's service on the coordinator).

## Experiments: how they are kept

Everything tried on the board is meant to be repeatable by someone else, on another board or chip.
The ledger is `firmware/p4-bench/experiments.md`, and it is the place to start: what was asked, what was
seen, what is only a theory, and what would decide it. It and the runner are not on main: the newest are on
branch `p4-card-stalls`, which is coordinator#1039's `p4-rollover` with the card-stall result (topic 8) and the LED sweep as
settings. Don't delete either branch before step 3 of coordinator#1043 has brought them to main.

- **Raw data** is on the NAS `datasets` share under `p4-bench/`, a directory per run: logs, the image
  that ran, and `run.json` with the commit, the CI build and what was on the bench. Runs are never
  edited or reused.
- **Run things with `firmware/p4-bench/bench_run.py`,** not by hand, so that directory gets written.
- **The bench itself** -- board, chip, card, camera module, supply, wiring -- is described in
  `firmware/p4-bench/boards.json` and copied into every run. A variable nobody was tracking goes in
  there once it's noticed.
- **For a second board, or another chip:** the ledger's "Doing it again" has the steps, and the command
  and comparison for each topic. CI builds for chips below v3.0 only.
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
- **Running something:** `firmware/p4-bench/bench_run.py`. With coordinator#1039's firmware a run is a list of steps over
  CAN, and a new image is sent as an update. Main's has no CAN until step 3 of coordinator#1043: it makes one recording from
  reset, and the runner flashes it over USB when it is given no `--steps`.
- **Only main's images go on the board.** Not a branch's or a PR's, unless Seth sees a reason for it: "if you start
  deploying code from branches freely, you really make merging pretty meaningless" (2026-12-30). Step 1's flash
  replaces coordinator#1039's two-slot layout; the camera's registers stay.
- **The bridge is the weak part.** It loses every second frame of a burst at 1 Mbit/s, so the bus runs at 250 kbit/s, and it
  loses what is sent while it is sending. New firmware for it is a job for the bench: a bad flash is recovered with its button.
- **flight-platform uses the coordinator too** (its session holds the FC crash-log recovery).
  While Seth is working on the pod it is in use for that; don't trade messages about it per step.
- **Images are CI's:** the workspace has the docker client but no daemon. A push to a branch with a PR cancels its running build.
- **Compiling while you work:** a Job in the `jupyterhub` namespace from the Dockerfile's pinned `espressif/idf` image, running
  `sleep`; `tar` the source in and run `idf.py` or `ninja` by `kubectl exec`. Name the namespace: kubectl's default
  here is `mavproxy`. Delete the job after.
- **Commits:** `pre-commit install` if `.git/hooks/pre-commit` is missing.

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

## Where things stand (2026-12-30)

- **The firmware is between two versions,** and coordinator#1043 has the steps from one to the other.
  - Main has step 1 (coordinator#1042): the camera path in C++ modules, one recording from boot, no CAN. **It has not run on
    the board.** That is the next thing to do on the bench: `bench_run.py` with main's image, against `20261225-stream-open-timing`
    for losses, lock error and timings.
  - coordinator#1039 has recording over CAN, labels and updates, tested on the board. It is a reference, not to be merged.
- **On the P4, since 2026-12-26:** coordinator#1039's firmware, image `5947135`, for the bus at 250 kbit/s.
- **Open for Seth to read:** `docs/pod-model.md` (coordinator#1041).
- **Nothing written yet** for step 2.
- **Never tried:** the pod with its USB out, the power cut during an update, a second pod on the bus, frames of 6.6 MB.
- **Still theory, or odd:** what the card does every 88 MB or so (ledger, topic 8) and why reserving brings a stall on (topic 3); the
  brownout's cause (topic 2); the LED sweep's low row time (topic 5).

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
  before asking whether something is merged. Who merges is at the top of this file.
- Structure and libraries are his to weigh before the code is written. coordinator#1039 grew one file to 1,980 lines and
  hand-wrote what a library had, and he found out from the line count. Bring the outline first, and say what was looked
  at and passed over.
- Keep track of the bench's physical state from what he says (what is plugged in, powered,
  wired) before proposing a step that depends on it.
- Open the PR when a piece works; don't hold it for the next piece, and don't ask whether to.
  The CAN bench sat unmerged, and out of CI, until the day it was needed.
- When the next step is his, say what is ready and stop. No watchers or polls for his merge.
- One image, and settings. A number to change is a setting over CAN, not a build.
- Don't look for changes to make to a design that stands. Agreeing and measuring is an answer.
- What an earlier session wrote down here is known; don't ask him for it.
