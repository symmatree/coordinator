# campod Overview

## Overview

Each of the four corners of the sensor raft carries a campod: a Pi Zero 2 W driving an Arducam B0310 camera, reading a
pair of ADXL345 accelerometers on pigtails (where those are mounted changes between tests), and talking to the coordinator
over a gadget network on USB.

On the Zero 2 W's behaviour under load -- it becomes barely able to make progress when
the capture stack starts and when it stops, sometimes for minutes -- see
[analysis/pi-zero-unresponsiveness-experiments.md](../analysis/pi-zero-unresponsiveness-experiments.md).

**Mounting.** The camera sits on a wedge at a raft corner, and the Zero hangs on a landing-gear
bolt below the raft on its own mount; both are under *Hardware*, *Mounting*. The raft they hang
from is [sensor-raft.md](rekon10/sensor-raft.md).

Each Zero runs its own camera and accelerometers and records to its own SD card; nothing it
captures crosses the USB link during a flight. The gadget network carries everything else: time
from the coordinator's chrony, capture intent and status on the pod bus, and libcamera's sync
packets from the pod that paces the others (*Software*, below). The **Coordinator**, the
Raspberry Pi 4B at the hub ([central-hub.md](rekon10/central-hub.md)), bridges the campods onto
one segment ([coordinator-network.md](coordinator-network.md)). A one-line status of every pod
goes to the FC as STATUSTEXT (coordinator#683), so it reaches the ground and the dataflash log;
it is telemetry for the operator, not a timestamp anything depends on.

### Aim geometry

The key constraints are that the cameras should capture nadir just above the bottom of the frame (assuming say a 3m flight altitude at a minimum) and should cover a
complete "bowl" below the device, with enough overlap between cameras that a single "frame" can (generally) be aligned based on shared features. (The alternative is acceptable but worse: having
insufficient overlap means we can only reconstruct over time, not from a single position. This means we have to trust our extrinsics to be correct and stable, and that we couldn't do any kind of
point-in-time partial panorama.

#### The four B0310s

Four Arducam B0310s, one per raft corner, facing out at 45 degrees from the nose, landscape, on
wedges that hold the module plane 20.5 degrees from horizontal: the optical axis is 69.5 degrees
below horizontal (*Mounting*, below). The lens is a fisheye, so a frustum
is a poor stand-in for its view: the image edges bow outward and the corners reach about 75 degrees
off axis, against 62 for a frustum matched at the edge midpoints.

From ODM's self-calibration on the 2026-11-07 stills (three runs, each pod fitted separately),
focal about 2080 px, and from the optical axis to the middle of each image edge about 65 / 59
degrees left / right and 36 / 34 degrees up / down; the principal point sits about 110 px right of
centre. [`analysis/campod-coverage.ipynb`](../analysis/campod-coverage.ipynb) takes those lenses and
sweeps the tilt, and draws the maps behind these numbers. From 20 m, everything scaling with
height:

- **Overlap.** At 69.5 degrees every ground point within 31 m is in at least two cameras, and 64%
  of the ground within 20 m in three. Tilting the axis up to 60 degrees keeps two cameras on
  everything within 37 m. At 55 degrees a thin X of single-camera ground opens under the vehicle,
  along the diagonals; at 50 it is about 15 m across. No tilt in that range leaves ground within
  40 m unseen, or puts more than 1% of the image above the horizon.
- **Ground GSD does not depend on the tilt.** At a ground point it is `range^2 / height` times the
  pixel angle, about 1 cm straight down; the tilt only decides whether the point is in frame. 2 cm
  or better ends about 1x the height out, 3 cm about 1.5x, so ground further out than that is in
  frame but coarse.
- **Sides of things.** The side of a trunk at ground level is resolved at 2 cm or better from
  about 13 m to 30 m out, at any of these tilts. Partway up it is the tilt that matters: for a
  trunk 10 m up, the share of the ground within 40 m where two cameras resolve it at 2 cm goes
  from 25% at 69.5 degrees to 52% at 60 and 61% at 55.

The notebook models no occlusion, blur or rolling shutter.

### Pod camera assignment

The cameras face "outward" from each NE / SE / SW / NW pointing direction.

## Hardware

### Mounting

#### Camera corner mounts

Modeled in fusion as `cp200-picam`. The same basic model can be used with different
mounting hole layouts if needed. `cp200-arducam-b0310` is an assembly showing the
camera module mounted.


v2: attempted unification. Single mount, zero "facing" away from camera so ribbon cables
don't need to twist.

v2 Good points

* post-and-hole mounts for camera, with two printed locating pins and two holes for threaded inserts; spacing worked perfectly, pins fit nicely.
* enough clearance to put cheese-attachment-bolts in, though a bit tight
* fits radxa zero 3 (enough clearance for the bottom-side-mounted ribbon cable)
* the one zero pin and two holes are correctly spaced.

v2 issues:

* TOO WEAK AS PRINTED. I laid the zero flat so "up" was away from the vehicle, and the side skirts just peeled off the campod unit with
  very little urging. Has to be sideways so the layers go through the full campod-to-zero path, and the weak direction would be coming
  apart laterally which has no reason to happen. Also slightly thicker side skirts.
* 3mm is too thick for under the zero, we have 2.55mm of clear thread on my standoffs after passing through the board and a nut, so
  reduce to 2.5mm for the boss
* could use SLIGHTLY more standoff; keep the total boss height up to 3.2mm but with a 45-degree waist after the first 2.5mm,
  and a countersink to hold the nut
* Tedious that we can't pre-mount the camera and computer and then attach it, but teh 1/4-20 is buried so deep.
* Would be nice if campods didn't have heatset inserts. Can't be through-bolts unless we get a different way to attach to cheese plate.

v1 cam mount: separate components, just the wedge.

- **Body:** a truncated wedge. The angled face is the camera support, rotated and tilted
  to the pod's facing.
- **Facing:** pointed out at 45 degrees, and down so that nadir sits at the bottom edge of
  the frame. The down angle was set from the Camera Module 3 standard lens's 41-degree vertical
  field of view: with the module landscape the optical axis is 69.5 degrees below horizontal
  (`90 - 41/2`). What the B0310s see from this facing, and how overlap and GSD change with the
  tilt, is under "The four B0310s" above.
- **Position:** the camera support plane is centred over the outer hole of the pair, so
  the bolt is behind the camera.




v1 zero mount: separate component, Essentially a Y with a bolthole in the center and each arm reaching to the the two end holes
in the pi zero footprint. `zero-quarter-mount` in Fusion.

* Original version in service on campods. Didn't fit the radxa zero due to lack of clearance
  for parts around the mounting holes - the "real" zeros have lower neighbors.
* v2 adds a little step to give more clearance; untested as of 2026-11-25.

### Electrical

#### Power

It gets power over the USB power-in connection; in flight this is a pigtail from the payload's
5 V BEC, whose rating and distribution are in [central-hub.md, *5V supply and
distribution*](rekon10/central-hub.md#5v-supply-and-distribution). In testing it may be a USB charger or the pigtail
powered from a wall barrel jack.

#### Connectivity

Two paths: the gadget network over USB, on the second USB port, and WiFi. fleet-control
reaches a campod through the coordinator over the gadget network, so a pod answers with its
radio closed; WiFi is the pod's own route to the internet, which a converge needs because the
coordinator does not route for the pods. A converge opens the radio and leaves it open
([containers/fleet-control/README.md](../containers/fleet-control/README.md), *A node reached
through another*). No external comms go through the 40-pin.

It has a serial console available for bring-up monitoring.

#### Camera connector

The Zero 2 W's camera connector is a 22-pin, 0.5 mm-pitch FPC connector with a slide-out
actuator. Raspberry Pi does not publish a BOM, and the
[reduced schematic](https://pip-assets.raspberrypi.com/categories/584-raspberry-pi-zero-2-w/documents/RP-008360-DS-1-raspberry-pi-zero-2-w-reduced-schematics.pdf)
gives no part number for it.

**It is the Molex 54548-2271**, by the product photos and its height (Seth, 2026-12-02), as a
source he found had said. Digi-Key lists the 54548-2271 as retired, with the
[54548-2272](https://www.digikey.com/en/products/detail/molex/0545482272/16629968) as its
replacement and the same listed parameters: bottom contact, 1.20 mm above the board, slide lock.
Digi-Key sells the -2272 only on full reels. The new part is a donor for a replacement actuator,
in place of a donor Zero.

Raspberry Pi's camera documentation says the Zero series' 22-pin CSI connector "is compatible
with Amphenol F32Q-1A7H1-11022"
([pinouts.adoc](https://github.com/raspberrypi/documentation/blob/develop/documentation/asciidoc/accessories/camera/pinouts.adoc));
that part is top contact and 2.00 mm high, a different connector.

#### Accelerometers

Each campod reads (up to) a pair of ADXL345 accelerometers on pigtails, logged as `accel1` (CE0)
and `accel2` (CE1). Where they are mounted changes between tests, and each flight's README
says where they were. Captures made before the reader carried these names label CE0 `camera` and
CE1 `arm` (`accel-camera.jsonl`, `accel-arm.jsonl`); those names say nothing about placement either.

Sourced from [3d west](https://west3d.com/products/adxl345-accelerometer?variant=41129750888616) but the text on the page
is wrong, this is not the Adafruit unit with the level shifter; only active components is a "4B2K" regulator-looking chip
and the main chip itself. Traces are visible and go directly to the ADXL pins.

Looking down at board on the populated side, header-spaced holes, from top to bottom

* GND
* VCC
* CS
* INT1
* INT2
* SDO
* SDA
* SCL

#### From PI (logical)

Serial console on 6/8/10

Connections to socket breakout board

* 17 VCC
* 18 (n/c)
* 19 MOSI
* 20 GND
* 21 MISO
* 22 (n/c)
* 23 SCLK
* 24 CE0 (CS0, accel1)
* 25 (n/c)
* 26 CE1 (CS1, accel2)

**One ground, on pin 20.** An earlier plan paired a ground with each chip select -- GND0 with
CS0 on 24/25, GND1 with CS1 on 26 -- so each CS could be twisted with its own return. It has
never been built that way: both sets run a single ground line and both work. The ADXL345
breakout has one GND pad anyway, so the second line had nowhere of its own to land, and a
ground that is shared at both ends is not a return for one signal in any case. Pin 25 is
not connected.

#### Header board

A small board over the Zero's 40-pin, connecting header pins to ports; the first spin was ordered from OSHPark on 2026-12-13
([build log](rekon10/flight-platform-build-log.md#first-custom-pcbs-ordered-2026-12-13)). The
KiCad project is [rekon10/campod-header/](rekon10/campod-header/README.md). The
[Coordinator HAT](rekon10/coordinator-hat.md) is the Coordinator's counterpart.

- **In:** a side-entry 3-pin JST XA from the Coordinator HAT carrying 5 V, GND and PPS. PPS
  goes to pin 37 (GPIO26) with no capacitor on it; the 1k is at the HAT end.
- **5 V** goes to pins 2 and 4 through an ideal diode (LM74700 with an IRLML0030), so the Zero's
  gadget USB, or a supply on its micro-USB, cannot drive current back up the cable. A 22 uF bulk
  capacitor sits after the diode.
- **Out:** the two accelerometers on SPI0, CE0 (accel1) and CE1 (accel2) each to its own 8-pin GH
  socket, in the pigtail's order (*Electrical*, above). Each socket has two footprints in
  parallel: a side-entry one on the board edge and a vertical one just inboard of it, with one
  of the pair fitted. The vertical ones are the ones to fit; the side-entry footprint keeps the option
  of cables leaving sideways.
- **Serial console:** no port. The header pins are left proud through the board, and a 3-pin
  Dupont clips onto 6, 8 and 10.

It runs the Zero's full length and 21 mm of its 30 mm depth from the header edge toward the
ports, with the connectors along that edge. It covers the two mounting holes on the header edge,
so it is held at two points rather than resonating off one standoff. Through-hole on the 2.54 mm grid, soldered directly onto the
male headers already on the Zeros.

##### Pi connection refinements

Interesting question (if we do the PCB for the breakout, below) is if it changes how we want to connect back to the pi. I could have a block
of headers and a 5x2 plug of some kind that either terminated in the same shape on the PCB, or turned it into a 1x10 ribbon, and then the board
would be a lot less coupled to this particular layout and pin assignment, as long as it was still reasonably low profile, I could use right-angle
headers for example.

Perhaps a better general solution in [this thread](https://forums.raspberrypi.com/viewtopic.php?t=386435). The headline, which is an option
but I'm not sure about it, suggests JST XH connectors are close enough to fit the spacing. (This might be a good solution for making generic
serial-pin cables that go from the 6/8/10 pins to my standard 4-pin layout that I use for FC connections.) But the more interesting idea
is the one using individual Dupont connections to whatever, and then rehousing them into a 40-pin dupont connector shell - so we could
have a single spec for the connections, and make up 4x of those shells-to-whatever (I think I'd want to use chunks of ribbon cable whenever I could,
unless they needed to switch to something like silicone wire or to be twisted in pairs for transit). But we could just have normal headers
on the zeros at all times, whether straight or right angle, rather than have to solder stuff or have sketchy single-connectors floating.
In the case of the breakout below, I'd still have to connect to something at the other end, but it could be a header block for the same kind
of shells, OR it could be a 8-pin or 10-pin JST of some kind I guess.

Honestly multi-pin dupont shells and a good strategy for working with them might be exactly what I'm looking for, even for things like the FT232H
where I have headers and I have my UART connector soldered to it, but something I need other versions and I don't have a great way to make them up.

#### SMT socket breakout board

2x JST GH 1.25mm, 8-wire SMT. Male/female is less obvious with this spec but the side you move around has the male retention fixture, which I will call
the plug, and the other is mounted on the board, has a place for it to clip into, and I will call the socket.

One the backside of the board, U-shaped patch wires connect in order, since the connectors go the same way. (It's very tempting physically to put them face-to-face
but it makes the wiring go in a star, and also it doesn't QUITE fit without riding up on BOTH of the connector rows, whereas facing the same way lets them fit with
only overhang on the 9-16 row where we can do all soldering from below). I cut pieces of random wire I had around, but solid rather than stranded would be better
since we need to solder multiple wires to the same through-hole.

#### Needs Optimised: breakout assembly process

With stranded wire, moderate success by stripping maybe 2mm at most, tinning it, then tinning a small amount of solder across the hole, then pushing the wire against the
remaining depression and hitting both with the iron. (I was trying to minimize how much it stuck up above the upper surface so I didn't want to do a normal through-hole
join). This worked for the patches and let me keep them close to the body of the pcb even though it was very soft wire.

From the Pi, I connected excess length of some very nice silicone wire I have, it's very flexible and shouldn't transmit any vibration at all. I ended up just cutting those
to length, stripping 1.5mm or less, and just tack soldering them to the topside like a flight controller.

This worked (as far as we know so far; waiting on replacement plugs before I can actually make up a test unit). However the patch cables were a ton of annoying iterations
(stripping, tinning, soldering, cutting to length, stripping and tinning the other end, soldering) and I got one wrong (patched across the GND lines which is fine but I was
planning to use the two GND from the pi separately). And perhaps worse, the joins from the pi are only solder, there's no mechanical attachment to the through hole. Which is
probably fine, but still since we HAVE a through hole I'd sooner use it.

The sockets are SMT parts, "vertical" with the plug coming in normal to the PCB (since there's no room for them to exit to the sides). The SMT pin-side
is toward the 1-8 side of the PCB, with the retention toward 9-16. Both aligned the same way, with a strip of kapton on the bottom to avoid shorting across them.
First attach the connections and then solder down the sockets, starting with the one closest to 9-16 since its traces will be partially covered by the body
of the other one.

#### Breakout Assembly improvements

Proposed for next round: solid-core hookup wire for the patches. Solder in from the pi FIRST, from above on pins 1-8, from below on the GND and CS pin on the 9-16 side (which
don't need patches anyway). Second, cut the hookup wires, strip 2mm and push through into the hole from below while melting the pool with the iron. This should work better
than pushing the (stranded) pi wires in did, the pi wires will be mechanically through the hole and much more anchored, and the patch wires won't need to be tinned before use.

The REAL answer is to have a small run of these made up at JLBPCB or wherever, with the patch wires replaced by traces and the pi wires brought out to a single row of header-spaced
through-holes, and the sockets mounted so they can egress to the sides for a lower profile and less mechanical stress when unplugging. I'll wait for that until we have a
story on the PPS timing signals, which might also need some place to put a few traces and maybe a couple of passive components.

#### sensors to connectors

JST GH 1.25mm "plug" (but actually it turns out that's not what I have so these are on hold for the moment)

With pins down, looking at back of connector, L to R

VCC, CS, INT1, MOSI, GND, MISO, GND, SCL

Note: this does not match the pin order on the accelerometer PCBs, so the pigtail is not a
straight-through. The module reads `GND, VCC, CS, INT1, INT2, SDO, SDA, SCL` top to bottom;
`MOSI` lands on `SDA` and `MISO` on `SDO` (the silkscreen carries the I2C names). The second
`GND` position is unused -- see above, one ground line -- and `INT2` is not carried. Max run length is the part of the length of an arm,

### Thermal

The Zeros run with no heatsinks, in open air. Observed SoC temperature (collectd
`thermal_zone0`, 7 s samples) and throttle state:

| regime | sessions | median | peak |
|---|---|---|---|
| bench and long ground sessions, powered for an hour or more | `bench-20261107-simflight-1`; the long sessions in `2026-10-30-boots`, `2026-10-30-afternoon-boots` and `2026-11-07-crash` | 38-41 C | 45-53.7 C |
| booted cold at the field on a flight day | the short sessions in `2026-11-07-crash`, which span that flight, and in `2026-10-30-boots` | 22-27 C | 26-32 C |

The flight sessions are short and start cold, so they show no steady state. In the one flight
whose armed window lines up with the samples (2026-11-07, 45 s armed) the reading is flat. Every
`coord-throttle-log` record across the campod journals reads `0x0`: no throttling, no soft
temperature limit, no undervoltage.
  provenance: the vehicle-health notebook's `derived/vehicle-health.json` in each of those flight
  directories under `flights/rekon10/` on the NAS (`nodes.<pod>/<session>.collectd.temperature_c`
  and `.throttle`)

- **Hardware sources:** Pi Zero 2 W, ribbon cables and heatsinks from PiShop; the cameras are Arducam B0310s.

### PPS leg (the pod end)

This section is the **pod end** of a PPS leg: the cable, the header pins, and what an
unconnected pin reads. The signal itself -- the DS3234 SQW, the buffer tree, which output
drives which pod, the leg's 1k series resistor, and which edge is the second -- is in
[central-hub.md, *PPS*](rekon10/central-hub.md#pps). What chrony does with it is in
[time-base.md](time-base.md).

Each leg is a **twisted pair** from a hub-board buffer output: signal wire plus its own signal ground. This keeps the loop area near zero and prevents ESC EMI from corrupting the pulse.

It lands on a **1x2 at header pins 37 and 39** -- pin 37 is `GPIO26` and takes the signal, pin 39 is the ground. Both are in the odd row at the far end, clear of the accelerometer's 2x5 at pins 17-26 (*From PI (logical)*, above) and of the serial console at pins 6/8/10, so the three connectors do not foul each other and each cable disconnects on its own. The boot overlay that follows from this choice is `dtoverlay=pps-gpio,gpiopin=26,assert_falling_edge=1`, which belongs to the campod image rather than to this repo and is in `config.append.txt` (dotfiles-symm#84).

BCM 9-27 come up pulled down, so an absent or unpowered distribution board reads as "no
pulses" rather than a floating line inventing edges.

The signal ground goes straight through, with nothing in series. An earlier revision put a
100-ohm resistor here against a "high-current shortcut during a motor failure"; there is no
path by which a motor fault reaches this wire, and each pod already returns through the USB
cable and the 5 V pigtail as well, neither of which is protected that way. The PPS ground is
not special and the part bought nothing.


## Vibration

The raft the cameras sit on hangs from the frame on rubber isolators
([sensor-raft.md](rekon10/sensor-raft.md); the isolator choices are in the build log, "Sensor raft
material (2026-10-27)"). What reaches the cameras is measured, not estimated: the method, the
sensors' properties and the modes found so far are in
[vibration-testing.md](rekon10/vibration-testing.md), and the measured band RMS at the camera
mountings against image quality is in
[image-quality-experiments.md](../analysis/image-quality-experiments.md).

The B0310 has a fixed M12 lens, so there is no autofocus voice coil to move inside the module; what
matters is the whole module's motion during the exposure and readout. A fixed lens still has a
focus setting, and the B0310's factory one is not known (image-quality-experiments.md, *The two
cameras*).

## Rolling shutter

The B0310's IMX708 is an **electronic rolling shutter** sensor: it reads out line by line, 68.1 ms
over 2592 rows ([image-quality-experiments.md](../analysis/image-quality-experiments.md), *The two
cameras*). Motion of the camera during readout writes itself into the frame two ways:

- **Shear from translation:** systematic parallelogram distortion from forward flight, predictable
  and correctable given the readout time. What it means for mapping, and ODM's correction for it,
  is in [mapping.md](rekon10/mapping.md), *Rolling shutter*.
- **Bands from vibration:** a periodic disturbance during readout shows as horizontal bands, at a
  pitch set by its frequency; the arithmetic is in image-quality-experiments.md, *Rolling shutter
  arithmetic*.

## Software

A campod runs the `campod` stack, [`stacks/campod/`](../stacks/campod/): podman quadlet units,
where each value is set beside the comment that says why.

- **`campod-camera`** runs `campod-capture`, the C++ still capture, and **`campod-accel`**
  the ADXL345 reader. Both come from the `coordinator-campod-camera` image and are `PartOf`
  `campod-stack.target`. What they do and how they are configured:
  [containers/campod-camera/README.md](../containers/campod-camera/README.md).
- **`pod-link`** is the pod's link to the bus ([pod-bus.md](pod-bus.md)). It is outside the
  target, so stopping collection leaves the pod on the bus. It writes the capture flag both
  readers gate on: they run from boot and keep frames and samples only while capture intent
  is on.

Every unit is `Restart=no`: a unit that dies stays down until the next boot. The target is
enabled, so a boot starts collection again; `coord stop` stops it until then. The units wait
for `time-sync.target`, so a boot's first frames are stamped after chrony has set the clock.

**Where the rest lives.** How a card is flashed and the order devices come up:
[fleet-bringup.md](fleet-bringup.md). What provision and deploy each do, and what is a copy and
what a symlink: [deployment-model.md](deployment-model.md). The gadget network, its addresses
and MACs, and reaching a pod through the coordinator:
[coordinator-network.md](coordinator-network.md). Time: [time-base.md](time-base.md). The
btrfs card layout: [power-loss-filesystem.md](power-loss-filesystem.md).

**Device tree is the image's.** The serial console, the `dwc2` gadget and `dtparam=spi=on` are
in the campod image's `config.append.txt` (dotfiles-symm `pi-image/roles/campod/`), with the
reason for each line; ansible writes nothing under `/boot/firmware`. Loading `dwc2` and
`g_ether` and pinning the gadget MACs is `roles/campod-hardware`.

**`/var/lib/campod` is where the image mounts the `@data` subvolume**, and `roles/campod`
puts the stack's state there (`coord_state_root`). The two names are in two repos, and when
they disagree nothing errors: captures land on `@var`. `findmnt /var/lib/campod` shows which.
The role refuses to run on a card that still mounts `@data` at the pre-rename `/var/lib/pod`.

**Camera sync.** libcamera's software sync, one pod pacing the rest, is on for every campod;
`CAMPOD_SYNC_LEADER` in `campod-camera.container` names the pacesetter, which has to be a pod
whose camera is detected. The camera unit runs in the host network namespace and
`roles/campod-hardware` routes the sync multicast group onto `usb0`; each says why.

### On the device

`coord status` and `coord logs` cover the stack's units (`coord logs` takes no unit name and
follows all of them). Reading a running pod costs it: [AGENTS.md](../AGENTS.md), "Touching the
devices".

| Symptom | Check |
|---|---|
| `capture: libcamera reports NO cameras` | The ribbon, both ends. The sensor is probed once at boot, so a reseat needs a reboot. The capture's message names the kernel-log check |
| `accel: ... DEVID 0x00, expected 0xE5` | Wiring or chip select. Both chip selects reading `0x00` can be one miswired CS: a module whose CS is held low drives MISO through the other's reads |
| `no ADXL345 answered on either chip select` | `ls /dev/spidev*` should list `spidev0.0` and `spidev0.1`; if not, the card's image lacks `dtparam=spi=on` |
| `accel: <label>: DEVID ok, self-test FAIL` | The sensor answers but does not deflect: a supply-pin joint or a dead part. The reader keeps logging |
| `capture: CAMPOD_SYNC_LEADER is required` | The unit names no pacesetter; the capture exits rather than writing unsynced frames |
| Captures not on `@data` | `findmnt /var/lib/campod`, above |

## Simulated flight on the bench: end-to-end procedure

A full-stack exercise with no vehicle and no FC arm event: collection is started and stopped from
the coordinator (`coord collect`), through the FC, so the real capture-intent path runs with the FC
link up throughout, and the run ends with an actual collect-and-retrieve. The
point is to exercise the whole chain -- intent -> capture -> session -> package -> transfer --
rather than any one component, and to find out what breaks when all of it runs at once.

### Running it

The cycle is the `bench-simflight` workflow in tiles
(`tanka/environments/fleet-control/main.jsonnet`), whose stages are
[`harness/bench_cycle.py`](../harness/bench_cycle.py): converge every node together, reboot
the FC and every node, close the radio of every pod reached through the coordinator, wait for each campod's `ready`,
start collection through the FC and wait for its echo, a measured window with nothing touched,
stop it,
reboot the FC, then every node, and collect the sessions and the FC's log of the run (the
cycle sets `LOG_DISARMED` 1 for that log and back to 3 at disarm; `harness/bench_cycle.py`). What each stage does, why each wait is there, and how to submit the workflow
are in that file's docstring; the fleet-control routes it calls, and what each costs the
devices, are [containers/fleet-control/README.md](../containers/fleet-control/README.md).

The cycle cannot produce a tlog or FC dataflash logs: `coordinator-mavlink` writes the tlog and
the arm stage stops it, and whether the FC is powered is outside the cycle. Their absence is
the procedure working.

A converge copies the stack's units into `/etc/containers/systemd` and never removes one
(`host/ansible/roles/coord-stack`), so a unit deleted from `stacks/` keeps starting at boot
until it is removed by hand, and the quiesce before arming does not stop a unit outside
`POD_LINK_COLLECTION_UNITS`.

**Then read the bundle off the NAS** (`/mnt/flights` in-cluster, `~/datasets/flights` from a
workstation), in this order:

1. `manifests/campod-camera` -- `ORG_OPENCONTAINERS_IMAGE_REVISION`. **First, every time.**
   Analysing a bundle without checking which code wrote it produced two wrong conclusions in
   one day, in both directions.
2. `journal.log` -- whether the capturers started, and the tracebacks if they did not.
3. the sidecars -- `second_offset_us`, `frame_wall_clock_ns`, `frame_duration_us`, `clk`.

The collect stage picks each node's session by `last_activity_utc`; why not by frame count
or sidecar times is `pick_session`'s docstring.

### What a campod's session shows

- JPEGs with sidecars and a `frames.jsonl` ledger from the camera, and `accel-<label>.jsonl`
  from the accelerometers (layout: [flight-data-layout.md](flight-data-layout.md)). The
  ledger has a line for every frame, kept or not, with its `decision`; a session whose
  ledger says `paused` throughout means capture intent never reached the pod.
- The camera and the accelerometers are separate units, so a session with samples and no
  images is a camera that died or never started, and the reverse is the accel reader; the
  journal says which.
- Whether the pods' cameras were paired is answered from the bundle: each frame's
  `frame_wall_clock_ns` against the other pod's, and `frame_duration_us`, which is off the
  pinned value on a frame the sync corrected. libcamera's SyncReady and SyncTimer are a
  countdown to a shared start frame, not a measure of alignment, and are not recorded
  (coordinator#862). The bus carries `sync_settled`, part of the pod's `ready`, which the
  cycle waits on before arming.
