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

The ESP32-P4 camera pod, the candidate replacement for the Pi Zero 2 W campods (coordinator#824): its firmware, and the bench work
that says what is true of it. Seth owns the design. flight-platform writes the coordinator's half of the CAN bus and the other coordinator
software. flight-hardware answers board and wiring questions from the design files.

## The charge on this file

Keep a draft PR of it open and update it as you go: a session can end without warning. What the firmware does goes in its README,
plans in issues, designs in `docs/`, evidence in `experiments.md`. This file points to them, and says what would otherwise be
re-learned by collision.

## Reading list

- `firmware/p4-campod-bench/README.md`: the firmware.
- `docs/pod-model.md`: what a pod can be told and what it says, over any channel. Seth does not like "pod model" as a name for anything; it is
  shared camera pod code and its description.
- coordinator#1043: what is left to build, and what Seth has settled about it.
- `firmware/p4-bench/experiments.md` (coordinator#1056): what we think is true, with the evidence for and against each claim. That is its job. What a
  run was is in its `run.json`, not there. December's results are directional until main's firmware reproduces them.
- **The five other `firmware/p4-*-bench` directories are part of the problem, not a model to follow.** Each is a firmware built for one test, which is what Seth wants rid of, and
  the pod's own firmware now does what they did. Don't extend them, flash them or write another. Some of what is in them is still used:
  - `p4-imx708-bench`: `make_regs.py`, for a new board's camera registers, and the notes on the camera;
  - `p4-jpeg-bench`: `split_stream.py`, which reads a recording, and the format;
  - `p4-link-bench`: the Feather bridge's program, and the wiring;
  - `p4-sd-bench`, `p4-pps-bench`: notes only, on the card and on the camera's timing.
- coordinator#1021 (ADXL345) and coordinator#1022 (LEDs), not started.

## Where things stand (2027-01-02)

- **All four pods run main's firmware** (3cfde60, coordinator#1059), and record together when told to over CAN. Ten minutes, 600 frames each, none lost, all within
  35 us of the pulse: `p4-bench/20270102-mainline-four-pods`. The bench was dark, so the frames were small, 0.2 to 0.3 MB, and no pod reached a second file.
- **Next: settings over CAN.** Alignment offset, exposure and JPEG quality, agreed with Seth as what the tuning experiments use. Not gain: no experiment has
  changed it. Not written.
- **The coordinator's half** is flight-platform's: coordinator#1060 has addresses and the time, and starting and stopping comes after. Until it is installed, something
  has to do both by hand. `session.py` in that run's directory is what did; it is a test script, not a start on anything.
- **For Seth to read:** coordinator#1056, the experiments document, and coordinator#1051, four scripts that analyse a recording. coordinator#1039 and coordinator#1050 are obsolete: nothing in
  them is to be taken up.

## The bench

Four pods on the coordinator, each with power of its own, a camera, a card, the PPS, Ethernet, and USB through a hub. They are daisy-chained on CAN either side of the
coordinator, which has the Feather bridge on its USB. Seth keeps a fifth board, the prototype (`E5:6B`), for other tests.

| board | on the network | card |
|---|---|---|
| `E8:F6:0A:E2:E4:AD` | `campod-p4-e2e4ad` | the prototype's PNY Elite-X 64 GB; calls itself SD64G |
| `E8:F6:0A:E2:E3:7F` | `campod-p4-e2e37f` | calls itself SD |
| `E8:F6:0A:E2:E5:76` | `campod-p4-e2e576` | calls itself SD |
| `E8:F6:0A:E2:E5:7B` | `campod-p4-e2e57b` | calls itself SD |

- **Before touching the coordinator:** `curl -XPOST https://fleet.tiles.symmatree.com/nodes/coordinator/stop`, then two minutes, and tell flight-platform. Remove what you put
  in `/tmp`.
- **ssh:** `ssh -i ~/.ssh/OnePKey -o IdentitiesOnly=yes pi@coordinator.local.symmatree.com`. By name: the key saved for its address is an old one.
- **Flash:** `esptool --chip esp32p4 -p /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_<board>-if00 write-flash 0x0
  p4-campod-bench-rev-lt3.bin`, with the image from main's `build-firmware` run. A first try sometimes fails; try again. Keep each try's output.
- **A new board** also needs the camera's registers, once: `firmware/p4-imx708-bench/make_regs.py regs.bin`, at `0x3F0000`.
- **Only main's images go on the boards,** unless Seth sees a reason for another: "if you start deploying code from branches freely, you really make merging
  pretty meaningless".
- **The bus by hand:** `sudo slcand -o -c -s5 /dev/serial/by-id/usb-Adafruit_Feather_RP2040_CAN_DF63344893112F34-if00 can0`, then `sudo ip link set can0 up`. Not when
  `can-pods.service` (coordinator#1060) is installed: stop that first.
- **The bridge** loses frames that come back to back at 1 Mbit/s, and while it is sending. 250 kbit/s is for now, because of it, and not a goal. Seth does not want
  another adapter.
- **A card** is formatted FAT32 with 32 KB clusters, with Rufus: exFAT does not mount. With no card a pod is on the bus and does not record.
- **A USB cable** that carries no data looks like a dead board. Two did.
- **Keep a run:** a directory under `p4-bench/` on the NAS `datasets` share (`~/datasets`), with the recordings, the image, and a `run.json` saying what ran on what.
- **Compiling while you work:** a Job in the `jupyterhub` namespace from the Dockerfile's pinned `espressif/idf` image, running `sleep`; `tar` the source in and run
  `idf.py` or `ninja` by `kubectl exec`. Name the namespace: kubectl's default here is `mavproxy`. Delete the job after. There is no docker daemon here.

## Working with Seth

- **Bring the design before the code, and small.** coordinator#1039 and then coordinator#1050 were each a finished bundle he saw too late, with decisions in them that
  were his. What was good in them went down with the rest. One thing to a PR, from fresh `origin/main`, never stacked; a finished small thing gets
  its own at once.
- **Finish with a PR.** It is for merging, or cut down to what is worth keeping, or obsolete and closed with its branch. "Closed, but I'll keep the branch" is a decision not made.
- **An agreed plan is agreed.** Don't swap it, and don't sit on it: a day went by with nothing written after "next I'll write step 2". When nothing
  blocks the next step, do it, and when something does, say what.
- **He asks a question to get its answer.** Not a correction of his wording, a new proposal, or a request for permission. If he was right, say so and stop.
- **Don't invent requirements.** "An update must never leave a pod that only USB can reach" was nobody's, and cost days. Ask what a field, a check or a setting is for
  before adding it, and when he gives a reason against one, drop it.
- **The pod does what it is told.** It is part of a system, and makes no judgements about its firmware. Anything on the bus or the network can talk to it.
- **Script experiments from outside the firmware.** There is one firmware, with settings and commands, and a script on the coordinator or a desktop uses them to run a
  test: set this, record for ten minutes, change that, save the results. What not to write is a firmware that has one test built into it, like
  the ones that recorded 120 frames at power-on and then served them, or a separate program for each measurement (`p4-pps-bench` and the other `-bench`
  directories). Changing such a test means a new build and a flash, and what it shows is about that firmware and not the one that flies.
- **Libraries first,** and say what was looked at and passed over.
- **Say which of "broken", "works" and "works, not proven" you mean.** They lead to different decisions.
- Get instruction semantics from the vendor's documentation, not from probing hardware or forum posts.
- Public text (PRs, issues, READMEs) states mechanics only: no licence or legal framing, and nothing about where he is. Real questions go to him in the chat.
- Keep track of the bench's physical state from what he says before proposing a step that depends on it.
