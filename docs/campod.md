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

Future iteration adds a **vertical ring** of cameras to complement this horizontal (downward-looking) ring. The idea would be to provide **360-degree side-scan**
in a plane approximately perpendicular to the direction of travel, covering the full azimuthal circle. Combined with the horizontal ring, the vertical ring extends coverage upward from the upper limit of the downward facing camera and provide a full "tunnel" as it travels; target use case for this vertical ring is collection missions in the understory where there are features of interest (trees) as well as lots of
hazards that we would like to model. We could also potentially use these upward cameras to detect canopy gaps for safely "surfacing" into better GPS coverage as a "logical loop closure".

Intent, not built: Each Zero is responsible for triggering its camera and recording the results locally. USB is used for upstream communication (simulated network device), including low-rate telemetry, NTP, and libcamera sync messages from some pacesetter. The **Coordinator** (the Raspberry Pi 4B that also runs VIO -- see [central-hub.md](rekon10/central-hub.md)) bridges the USB network to the sibling Zeros and serves NTP for "absolute" time initialization. It also collects telemetry and informationally reports successful captures back through MAVLink. Those capture times can get stamped into the telemetry and dataflash logs. This is NOT a load-bearing timestamp signal, just telemetry for the operator to know the system thinks it is capturing.

### Aim geometry

This discussion was for 8 cameras and "normal" camera modules; the current prototype is using Wide camera modules and only 4 units. So the principles below hold, but the actual tilt angles and
coverage will be different. The key constraints are that the cameras should capture nadir just above the bottom of the frame (assuming say a 3m flight altitude at a minimum) and should cover a
complete "bowl" below the device, with enough overlap between cameras that a single "frame" can (generally) be aligned based on shared features. (The alternative is acceptable but worse: having
insufficient overlap means we can only reconstruct over time, not from a single position. This means we have to trust our extrinsics to be correct and stable, and that we couldn't do any kind of
point-in-time partial panorama.

#### 8-camera

All 8 cameras are aimed at **-70 degrees depression** (20 degrees from nadir), distributed azimuthally at 45-degree increments offset 22.5 degrees from the flight line. Using compass-point naming (forward = N): **NNE, ENE, ESE, SSE, SSW, WSW, WNW, NNW**.

No camera points straight down. The array captures sides of vertical structures (walls, tree trunks, terrain relief) that a nadir camera cannot see. This is the fundamental design intent -- heightfields and dense point clouds require viewing geometry from many angles, not just overhead.

**Why -70 degrees:** The Camera Module 3 standard has 66 degrees horizontal / 41 degrees vertical FOV (75 degrees diagonal). At -70 degrees depression with 20.5-degree vertical half-FOV:

- **Bottom edge:** -70 - 20.5 = -90.5 degrees. Just past nadir -- by design, the bottom edge kisses straight down. No nadir gap exists in the array.
- **Top edge:** -70 + 20.5 = -49.5 degrees. Well below horizon; every pixel looks at least 49.5 degrees below horizontal.

The oblique projection at the top edge widens the effective azimuthal footprint: the 66-degree horizontal FOV sweeps approximately 86 degrees of azimuth at the -49.5-degree top edge. With 8 cameras at 45-degree spacing, adjacent cameras overlap by ~41 degrees in the far field -- nearly complete double coverage everywhere. Cameras mirrored through a plane perpendicular to the axis of travel (e.g. ENE and WSW) see opposite sides of the same objects (at different points in time).

#### 4-camera, B0310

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

For the 4 camera design, the initial assumption is "outward" facing from each NE / SE / SW / NW pointing direction. The "cross-eyed" alternatives could be considered to either give better nadir coverage, or
to work around landing gear or other interferenece.

#### 8-camera version

Again, I put a lot of thought into this but i want to get a 4-node version working first (and if it's sufficient, that would be nice!)

Two design constraints govern which cameras share a pod. These are choices imposed for specific benefits, not inherent requirements of the system.

**Constraint 1 -- no angularly-adjacent cameras in the same pod (for baseline):** Adjacent cameras in the azimuthal ring are less than an inch apart if co-located on the same arm. Requiring non-adjacent cameras in each pod guarantees that each adjacent pair has ~4-5 inches of baseline in overlap regions. This baseline is not useful for stereo at 25 m altitude, but could be valuable for nearfield depth (twigs, obstacles).

**Constraint 2 -- each pod holds cameras exactly 90 degrees apart (for mounting simplicity):** This is stricter than constraint 1 and implies it. Each pod holds one "forward/back-ish" and one "side-ish" camera (e.g. NNE + ESE). Benefits: landing/ground-protection feet can stay in camera blind spots and be roughly identical (rotated) across all 4 legs; 90-degree pairs are easier to validate visually and mechanically; more common parts across pods despite arm geometry requiring at least mirroring.

Final angle-to-node assignment is TBD and iterable; these constraints define the feasible set.

## Hardware

### Mounting

#### Camera corner mounts

Modeled in fusion as `cp200-picam`. The same basic model can be used with different
mounting hole layouts if needed. `cp200-arducam-b0310` is an assembly showing the
camera module mounted.

- **Body:** a truncated wedge. The angled face is the camera support, rotated and tilted
  to the pod's facing.
- **Facing:** pointed out at 45 degrees, and down so that nadir sits at the bottom edge of
  the frame. The down angle follows from the module's vertical field of view: the Camera
  Module 3 standard lens is 66 x 41 degrees (*Aim geometry*, above), so with the module
  landscape the optical axis is 69.5 degrees below horizontal (`90 - 41/2`). *Aim geometry*
  works with -70. What the B0310s see from this facing, and how overlap and GSD change with
  the tilt, is under "4-camera, B0310" above.
- **Position:** the camera support plane is centred over the outer hole of the pair, so
  the bolt is behind the camera.

#### Zero mounts

Essentially a Y with a bolthole in the center and each arm reaching to the the two end holes
in the pi zero footprint. `zero-quarter-mount` in Fusion.

* Original version in service on campods. Didn't fit the radxa zero due to lack of clearance
  for parts around the mounting holes - the "real" zeros have lower neighbors.
* v2 adds a little step to give more clearance; untested as of 2026-11-25.

### Electrical

#### Power

It gets power over the USB power-in connection; in flight this is a pigtail from a BEC providing 10A @ 5V to the whole payload.
In testing it may be a USB charger or the pigtail powered from a wall barrel jack.

#### Connectivity

Main paths are gadget network through USB via the second USB port, and Wifi for initial bring-up and out of band comms when
the coordinator is not available. Only mentioned here to clarify the second USB port is in use for that, and that no external
comms currently go through the 40-pin.

It has a serial console available for bring-up monitoring.

#### Accelerometers

Each campod reads (up to) a pair of ADXL345 accelerometers on pigtails, logged as `camera` (CE0)
and `arm` (CE1). Where they are mounted changes between tests.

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
* 24 CE0 (CS0, camera)
* 25 (n/c)
* 26 CE1 (CS1, arm)

**One ground, on pin 20.** An earlier plan paired a ground with each chip select -- GND0 with
CS0 on 24/25, GND1 with CS1 on 26 -- so each CS could be twisted with its own return. It has
never been built that way: both sets run a single ground line and both work. The ADXL345
breakout has one GND pad anyway, so the second line had nowhere of its own to land, and a
ground that is shared at both ends is not a return for one signal in any case. Pin 25 is
not connected.

#### Header board (planned, 2026-11-22)

A small board over the Zero's 40-pin, connecting header pins to ports: serial console, the two
accelerometers (CE0 and CE1 each to its own socket) and PPS, with room for anything else. It
covers the 40-pin and a little area beside it, not the whole Zero, and its ports face sideways,
over the body of the Zero.

Through-hole on the 2.54 mm grid with solderable pads on both sides, soldered directly onto the
male headers already on the Zeros. The [Coordinator HAT](rekon10/coordinator-hat.md) is the
Coordinator's counterpart.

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

These are all unproven claims about load and thermals.

- **Camera Module 3:** Not a thermal concern. Pulling still frames at 1-2 Hz for photogrammetry is very low duty cycle.
- **Pi Zero 2 W:** The real thermal bottleneck. The quad-core CPU runs very hot under load (chrony, network, USB gadget, SD writes). Will hit 80 degrees C throttling if it can't breathe.
- **Solution:** Full-length aluminum heatsinks on the Zeros, with the pod design leaving the center channel open for prop-wash cooling.
- **Hardware sources:** Pi Zero 2 W, Camera Module 3 (standard), ribbon cables, and heatsinks from PiShop.

### PPS leg (the pod end)

This section is the **pod end** of a PPS leg: the cable, the header pins, and what an
unconnected pin reads. The signal itself -- the DS3234 SQW, the buffer tree, which output
drives which pod, the leg's 1k series resistor, and which edge is the second -- is in
[central-hub.md, *PPS*](rekon10/central-hub.md#pps). What chrony does with it is in
[time-base.md](time-base.md).

Each leg is a **twisted pair** from a hub-board buffer output: signal wire plus its own signal ground. This keeps the loop area near zero and prevents ESC EMI from corrupting the pulse.

It lands on a **1x2 at header pins 37 and 39** -- pin 37 is `GPIO26` and takes the signal, pin 39 is the ground. Both are in the odd row at the far end, clear of the accelerometer's 2x5 at pins 17-26 ([campod-electrical.md](campod-electrical.md)) and of the serial console at pins 6/8/10, so the three connectors do not foul each other and each cable disconnects on its own. The boot overlay that follows from this choice is `dtoverlay=pps-gpio,gpiopin=26,assert_falling_edge=1`, which belongs to the campod image rather than to this repo and is in `config.append.txt` (dotfiles-symm#84).

BCM 9-27 come up pulled down, so an absent or unpowered distribution board reads as "no
pulses" rather than a floating line inventing edges.

The leg's 1k series resistor is on the hub board, not in the pigtail; the pod end of the cable is bare wire to the header.

The signal ground goes straight through, with nothing in series. An earlier revision put a
100-ohm resistor here against a "high-current shortcut during a motor failure"; there is no
path by which a motor fault reaches this wire, and each pod already returns through the USB
cable and the 5 V pigtail as well, neither of which is protected that way. The PPS ground is
not special and the part bought nothing.


## Vibration and camera mounting rationale

This section documents the analysis and design alternatives so future reviewers don't re-litigate the vibration question from scratch. See also [oak-d-mount.md](rekon10/oak-d-mount.md) for the OAK-D's current vibration isolation approach (bobbins).

### Spectrum of isolation approaches

**Extreme isolation (gondola/pendulum):** Hang the cameras on a suspended platform below the drone, decoupled from frame vibration by compliant tethers. Cameras stay rigid to each other. Not the preferred path.

**Moderate isolation (bobbins, like the OAK-D mount):** Elastomeric isolators absorb high-frequency vibration while maintaining macro-scale pose rigidity. This empirically worked to make stills from the OAK-D legible
but it still has bands of vibration. Equivalent isolation for the pi camera modules would need to account for the much lighter mass of the cameras.

**Rigid mounting:** Clamshell around the carbon arm + bolted to frame mounting holes at the arm-frame junction. Cameras become part of the frame's rigid body. This maximizes the available mass to couple to, but
only if it doesn't decompose into nodes and modes. Empirically this was unusable for the OAK-D; no conclusive cause established due to the "howling nightmare" imagery being hard to decompose into causes.

### First-principles displacement analysis: Probably wrong

This is an interesting argument but expected to be wrong in practice. We have 2- and 3-blade props and hover at way under 50% throttle, at present. We will evaluate this logic with a series of instrumented
flights once the accelerometers are working, but the unusable images from the OAK-D (prior to isolation) and the fact that every single drone I can find details on does SOME kind of soft mounting for its
cameras makes me think this is an attractive but low-odds analysis. Note that versions of this analysis have tried to defend "why the oak-d is different" but ignore that the key evidence from the oak-d was
specifically on its usability for still imagery not VIO.

The dominant vibration source is the 2-blade props. At hover (~50% throttle), the motors spin at roughly 900 KV * 22 V * 0.5 = ~9900 RPM, giving a 2-per-rev fundamental of ~330 Hz. At this frequency, vibration amplitude on a stiff carbon fiber structure at the arm-frame junction (not the motor end) is expected to be in the tens-of-microns range.

*Measured 2026-10-25 (fc-log-22, hover, three-blade set B):* throttle output 0.18; motors 4964 to
6899 rpm, so once-per-rev lines at 83 to 115 Hz and blade-pass at 250 to 345 Hz. The per-motor
figures and the camera-mount accelerations are in
[`analysis/image-quality-experiments.md`](../analysis/image-quality-experiments.md), *Measured baseline*.

At ~1 cm GSD, one pixel corresponds to ~7.5 mm of camera displacement. Even 0.1 mm (100 microns) of vibration amplitude at the camera = ~0.013 pixels. Millimeter-scale displacement would be needed for visible effects in imagery, and at 330 Hz that would be catastrophically violent -- audible, tactile, and likely destructive.

The harmonic notch filter (fed by bidirectional DShot RPM telemetry from the AM32 ESCs) removes motor vibration from the FC's control loop, preventing the FC from amplifying vibration through feedback. This doesn't physically reduce frame vibration, but it prevents the control system from making it worse.

**Cantilever mode shape (first bending):** A carbon arm is roughly a **cantilever**: the **motor end** is an **antinode** for the lowest bending mode (large transverse motion); the **bolted root** is near a **displacement node** for that same mode. Pods at the **arm-frame junction** therefore see **less** of that mode's tip flapping than pods at mid-arm or at the motor would. This is **not** isolation from **all** motion: the root is not a perfect clamp, **higher-order** bending modes and **torsion** still move the junction, and **whole-body** attitude motion moves the hub and arms together.

**Control-loop coupling (separate from prop-line resonance):** Vibration can appear on **gyros**; the attitude loop can then **command torque** at frequencies where **phase margin** is thin, adding energy into the airframe. That is a real failure mode in FPV tuning lore, but blaming **D alone** at a fixed **30-80 Hz** is oversimplified -- **P, I, D, filters, and delays** set the limit-cycle frequency together. **Harmonic notch** (above) targets **blade-pass** from **RPM**; **gyro low-pass**, **D-term filtering**, **gain discipline**, and the **FC soft mount** are the other usual mitigations. For sinusoidal motion, **peak acceleration ~ amplitude * (2*pi*f)^2** -- **1 mm** at **50 Hz** is **~10 g** peak (the formula Gemini used is correct). Whether the **hub** ever reaches **1 mm** at those frequencies in your build is an empirical question; it would be **obvious** in flight and in logs long before "mythical" extremes. **Whole-hub** motion at **smaller** amplitude or **lower** frequency can still matter for stills before anything that dramatic.

### Autofocus voice coil (VCM) vs whole-body vibration

The campods' current B0310s have a fixed M12 lens and no VCM, so this section does not apply to
them; it applies to the Camera Module 3 and to the OAK-D's colour camera. A fixed lens still has a
focus setting -- the B0310's factory one is not known
([image-quality-experiments.md](../analysis/image-quality-experiments.md), *The two cameras*).

The body of this section is pre-flight analysis, and should be viewed with caution. And the distinctions between "lens glued in place", "lens held in place by VCM", and "auto-focus algo actively running" must be
kept sharper than presented here. Autofocus in flight is likely to be massively compromised by vibration reading as defocus.

---

Camera Module 3 autofocus uses a **voice coil motor (VCM)**: the focusing lens group is suspended and translated axially relative to the sensor package. It is not a rigidly locked cine lens. That adds an **internal** mechanical degree of freedom in addition to rigid-body motion of the pod.

This is a **different failure mode** from rolling shutter geometry:

- **Rolling shutter shear / line-time jello** come from **rigid-body** motion (and readout order) during exposure. The first-principles argument above is about **whole-camera** displacement at the arm-frame junction; it does not bound motion **inside** the lens stack.
- **VCM-related blur** would come from **axial** (focus) drift or small **relative** motion of the lens group **with respect to the sensor** during integration. That widens the point spread (defocus-like or generalized blur). **Micron-scale** axial error can hurt sharpness before millimeter-scale whole-body motion dominates the RS discussion.

**Why this is expected to be benign at operating RPM:** Phone-class VCM actuators (the CM3 uses the same construction) have a mechanical resonance set by the lens mass and leaf-spring stiffness, typically in the **80-200 Hz** range. The prop fundamental at hover (~330 Hz for 2-blade, higher for 3-blade) sits **above** that resonance by roughly 2-4x. Above resonance, transmissibility **rolls off** -- the lens group is too heavy to follow the housing, so the VCM suspension acts as a **passive lowpass filter** at operating RPM. The lens stays relatively still while the housing vibrates around it. During motor spinup the RPM sweeps **through** resonance transiently, but mapping captures do not happen during spinup.

*Measured 2026-10-25:* the once-per-rev lines sit at 83 to 115 Hz, inside the 80-200 Hz range given
above for the VCM resonance. From 2026-10-26 the campods carry Arducam B0310 modules (IMX708 behind a
fixed M12 lens, no VCM); the paragraphs in this section apply to the Camera Module 3 and to the OAK-D
colour camera.

**Survivability:** The VCM will not be physically damaged by frame vibration at these amplitudes. Phone cameras with the same actuator architecture survive walking, pocket vibration, car rides, and drop impacts -- environments with far more energy at far more problematic (low) frequencies than a carbon fiber frame at ~330 Hz and tens-of-microns amplitude. Tens of microns of axial lens shift also produce no detectable defocus at mapping altitudes (depth of field at 25 m AGL is meters deep). "Destroy the VCM" or "overwhelm its ability to hold focus" would require energy orders of magnitude beyond what the arm-frame junction delivers.

Whether prop-band vibration actually excites the VCM suspension enough to cause **subtle** image softness on this mount remains an **empirical** question. The **Pod-integrated vibration logging** plan ties mechanical spectra **at the camera load path** to image quality (sharpness, AF behavior) so this is testable rather than hand-waved.

**Mitigations if tests show a problem:** Prefer **fixed-focus** mapping captures -- lock lens position after one AF cycle, or use a constant-focus / manual mode in software so the VCM is not hunting while the shutter is open; avoid AF moves immediately before each shot on a vibrating airframe.

### What we don't know

- **Actual vibration amplitudes.** The first-principles estimate above is reasonable but unverified. The FC has floating-hole isolator mounts, but its accelerometer and gyro data will still be useful for characterizing frame vibration when the motors first spin up. *Measured 2026-10-25* at the camera mounting on each campod: band RMS 0.5 to 0.8 m/s^2 at the once-per-rev lines and up to 4.0 m/s^2 at blade-pass, against a bench floor of 0.02 to 0.03 m/s^2 in the same bands (`analysis/image-quality-experiments.md`, *Measured baseline*).
- **2-blade vs 3-blade props.** 3-blade props shift the fundamental to 3x RPM (potentially different amplitude and frequency). Comparing FC vibration data between 2-blade and 3-blade configurations would be informative.
- **VCM suspension at prop-band frequencies (Camera Module 3 and OAK-D).** Whether the floating lens group picks up enough relative motion during a still exposure to soften imagery is unknown without correlation between **pod-path accel** logs and sharpness / AF state.

---

## Rolling shutter considerations

The campods' B0310s, like the Camera Module 3 before them, use the Sony IMX708, which is an **electronic rolling shutter** sensor, so everything in this section applies to them. It reads out line-by-line from top to bottom, not all at once: 68.1 ms over 2592 rows ([image-quality-experiments.md](../analysis/image-quality-experiments.md), *The two cameras*, which also has the band arithmetic). This section distinguishes between "has a rolling shutter sensor" (a hardware fact) and "exhibits rolling shutter problems" (an empirical question that depends on speed, vibration, and processing).

### "Has RS" vs "has RS problems"

The DJI Mini 3 Pro also has a rolling shutter sensor. It was flown at 5.6 m/s (20 km/h) at 25 m AGL for house-mapping experiments documented in [experiments-house-model.md](https://github.com/symmatree/fables/blob/main/Datasets/experiments-house-model.md). The best result (house-2) reconstructed 400/446 shots with 0.86 px reprojection error, **without rolling shutter correction enabled in ODM**. The problems identified exhaustively in that document -- autofocus locking on treetops, nearfield parallax, turnaround gimbal instability, boundary tuning -- are not rolling shutter artifacts. RS correction was never enabled because there was no evidence it was needed.

The Rekon array at 3-5 m/s with similar or shorter readout times should have less forward-flight RS displacement than the DJI at 5.6 m/s.

### Forward-flight displacement

At 3-5 m/s with the 68.1 ms readout: 20-34 cm of physical camera displacement during readout. At ~1 cm GSD this is 20-34 pixels of systematic affine shear (parallelogram distortion). This is predictable, not random, and is exactly what ODM's rolling shutter correction models.

### Look-angle geometry

The simple "v * t_readout" is the naive worst case. Actual RS displacement per pixel depends on the angle between the velocity vector and each camera's line of sight.

With all 8 cameras at -70 degrees depression, the depression is steep enough that the geometry is still nadir-like: the cos^2 correction factor ranges from 0.88 (near-along-track cameras like NNE) to ~0.94 (cross-track cameras like ENE). The cross-track cameras (ENE, ESE, WSW, WNW) see the most RS because forward velocity is nearly perpendicular to their line of sight. The along-track cameras (NNE, SSE, SSW, NNW) see ~6% less RS because some velocity is along their line of sight.

The DJI comparison is slightly conservative: the DJI at -70 forward-facing had its velocity partially along the LOS, giving it ~12% less RS than pure nadir. The Rekon's cross-track cameras are modestly worse off. Net: the DJI at 5.6 m/s forward-facing likely saw comparable or slightly less RS distortion per pixel than the Rekon's worst-case cross-track cameras at 3-5 m/s. The DJI produced usable photogrammetry without RS correction. The Rekon should too -- but enabling RS correction in ODM is free accuracy, especially for the cross-track cameras.

### Vibration-induced jello vs forward-flight shear

Two distinct RS artifacts with different signatures:

- **Forward-flight shear:** Systematic parallelogram distortion from camera translation during readout. Predictable, correctable given readout time. Signature: consistent lean of vertical lines in the direction of flight.
- **Vibration jello:** Periodic waviness from camera oscillation during readout. Signature: sinusoidal waviness in lines that should be straight.
- **Internal lens motion (VCM), Camera Module 3 and OAK-D only:** Camera Module 3 autofocus suspends the lens on a voice coil. Relative axial or lateral motion of the lens group during integration causes **defocus-like or generalized blur**, which is **not** the same artifact as RS shear or line-time jello. See **Autofocus voice coil (VCM) vs whole-body vibration** under *Vibration and camera mounting rationale*.

### Processing: ODM rolling shutter correction

ODM supports `--rolling-shutter` with a readout time parameter. The IMX708 readout is 68.1 ms over 2592 rows (above). Enabling RS correction is a free accuracy improvement -- it models the affine shear and removes it from the bundle adjustment.

### Multi-camera spatial advantage

8 cameras with inter-camera overlap provide the dense feature matching that RS correction models rely on. This is coverage a single-camera platform cannot match.

### Multi-camera temporal advantage

This is arguably the most important advantage of the synchronized array.

With PPS-synchronized capture (microsecond alignment via chrony), all 8 cameras freeze the scene at the same instant. A single camera (like the DJI) doing two crosshatch passes captures the same area minutes apart -- shadows shift, leaves move, twigs change position between passes.

The matching problems identified in the DJI experiments (nearfield parallax, "parallax soup," wind-induced twig movement, inconsistent features across captures) are fundamentally **single-camera sequential problems**. With synchronized multi-camera capture:

- **Twig features are frozen** at one physical position across all 8 images. Within a single synchronized capture, even transient nearfield objects are perfectly stable features.
- **Intra-pod stereo baseline** (~4-5 inches between cameras in the same pod) produces small, manageable parallax even for nearfield objects, vs meters of baseline between sequential single-camera captures.
- **Forward-and-back cameras** capture opposite sides of a tree within seconds of passing overhead, vs a lawnmower grid where front and back come from different passes (a full track-width of lateral displacement, minutes apart).
- **Feature tracks** may not extend across captures taken seconds later (wind moves things), but within each synchronized burst the stitching web should be far more robust than sequential grids.

## Simulated flight on the bench: end-to-end procedure

A full-stack exercise with no vehicle and no FC arm event: the arm file is written by hand so
the real capture-intent path runs, and the run ends with an actual collect-and-retrieve. The
point is to exercise the whole chain -- intent -> capture -> session -> package -> transfer --
rather than any one component, and to find out what breaks when all of it runs at once.

### Running it

The cycle is the `bench-simflight` workflow in tiles
(`tanka/environments/fleet-control/main.jsonnet`), whose stages are
[`harness/bench_cycle.py`](../harness/bench_cycle.py): converge every node together, reboot,
wait for each campod's `ready`, stop the FC talker and write the arm file, a measured window
with nothing touched, disarm, reboot, collect. What each stage does and why each wait is
there is in that file's docstring; the fleet-control routes it calls, and what each costs
the devices, are [containers/fleet-control/README.md](../containers/fleet-control/README.md).
There is no argo CLI on the notebook: submit a `Workflow` with a `workflowTemplateRef` via
`kubectl create`.

**Then read the bundle off the NAS** (`/mnt/flights` in-cluster, `~/datasets/flights` from a
workstation), in this order:

1. `manifests/campod-camera` -- `ORG_OPENCONTAINERS_IMAGE_REVISION`. **First, every time.**
   Analysing a bundle without checking which code wrote it produced two wrong conclusions in
   one day, in both directions.
2. `journal.log` -- whether the capturers started, and the tracebacks if they did not.
3. the sidecars -- `sync_ready`, `second_offset_us`, `frame_wall_clock_ns`, `clk`.

### Refinements from running it

- **Pick the session by `last_activity_utc`.** `frames`/`files` picks the session with the
  most junk in it, and `first_utc`/`last_utc` come from sidecar contents -- null when a
  session has no frames, and the image's build epoch when the frames predate chrony's lock.
  Three cycles were analysed from the wrong session before this field existed.
- **Read the image revision before anything else.** See the bundle order above.
- **A green build run does not mean the component built.** Check the job.
- **The cycle cannot produce a tlog.** `coordinator-mavlink` writes it and the cycle stops it,
  so its absence is the procedure working, not a fault. FC dataflash logs likewise.
- **`sync_ready` does not reach the bus while a pod is disarmed**, because the metadata read
  sits after the paused-path `continue`. Pod status says nothing about sync until capture is
  actually running; the sidecars are where that answer lives.
- **The camera's crash signature is an accel-only session.** The two are separate units, so
  if the camera dies the accel keeps writing and the session has samples and no images.
  Sizes alone tell you that before you open anything: on a pod with accelerometers, roughly
  20 MB per minute of samples and ~1.8 MB per image.

### What each part is expected to show

- The campods should hold a session of roughly four minutes: JPEGs with sidecars, and accel
  JSONL with batch records. An empty session means the intent path did not reach the pod; a
  session with accel batches but no frames, or the reverse, isolates which gate failed.
- The sidecars carry `sync_mode`, `sync_ready` and `sync_timer_us`, so whether libcamera sync
  actually converged is answered from the bundle rather than from a log pull on a live pod.
- The FC dataflash logs and the tlog are not expected: the talker was stopped for the whole
  run, and whether the FC was powered is a separate question. Their absence is not a failure
  of this procedure.

### Notes from running it

Append per run: what broke, what the waits actually needed to be, what the bundle did or did
not contain. This section is the point of writing the procedure down.

#### 2026-10-15, first run

The procedure itself held: every step worked as written, and the waits were right -- all three
nodes were back on the bus inside two minutes of the reboots, and capture intent reached both
pods within 30 s of the arm file being written. What the run found was in the system, not in
the procedure.

**It is worth running with nothing wrong, because the bundle is the instrument.** Every
finding below came out of the three bundles after the fact, read off the NAS. Nothing was
diagnosed by logging into a pod.

- **`campod-sw` (sync server) captured; `campod-se` (client) did not.** sw wrote 302 frames
  over a 4m41s window, last file two seconds after the disarm. se wrote none: its log says
  `waiting for sync as client, 700 frames so far, SyncTimer None us`, so it was capturing and
  discarding the whole time, and no sync packet ever arrived. The `SyncReady` gate behaved
  exactly as specified -- what it exposed is that the client cannot hear the server.
- **Cause, measured on both pods:** `ip route get 239.255.255.250` answers `dev wlan0`. The
  libcamera sync socket binds no interface (`IP_MULTICAST_IF` unset on the server,
  `imr_interface = INADDR_ANY` on the client), so the kernel resolves the group through the
  only route that matches it, which is the WiFi default route. Asked with a gadget source
  address the same kernel answers `dev usb0`, so the gadget path and the coordinator's bridge
  are not implicated.
- **Achieved frame rate was ~1.1 fps against a 5 fps pin.** Steady: 60 frames per 60 s across
  four consecutive samples. Unexplained as of this run.
- **The coordinator was running two units that had been deleted from the stack definition.**
  `vio-estimator` and `vio-tracker` started at boot from quadlet files left in
  `/etc/containers/systemd`, because the stack role copies units and never prunes. They are
  not in `POD_LINK_COLLECTION_UNITS`, so the quiesce before arming did not stop them, and the
  OAK-D wrote 54 12 MP stills into the coordinator's session during a window that was
  believed to be quiesced. Removed by hand; the mechanism that leaves them behind is
  unchanged.
- **`campod-se` has no working accelerometers.** `DEVID 0x00, expected 0xE5` on both chip
  selects, so the reader exits 1 and `Restart=no` leaves it down for the boot. Not a software
  gate, and not new -- se has no `accel-*.jsonl` in any session on the card.
  **Resolved 2026-10-19: wiring.** `CE1` was landed on header pin 25 rather than 26. Pin 25 is
  a ground, so that module's `CS` sat low permanently, leaving it selected for every
  transaction and driving MISO through the other module's reads -- which is why *both* chip
  selects read `0x00` when only one was miswired. Re-landed on 26. Both pods now report all
  four devices `present`, `self_test: pass`, 0 dropped and 0 errs.
- **Collect worked end to end** for all three nodes: package, transfer, verify, delete, into
  one flight directory. 1123 MB, 36 MB and 150 MB freed on device.

Two procedure notes for next time. The arm file has to be written over ssh because no
fleet-control verb writes it, and that remains the only imperative step. And `GET /status` is
the right call after the run but is not free -- it probes each node and pays a quiesce to do it,
which is exactly what you want after a run and exactly what you must not do during one.
