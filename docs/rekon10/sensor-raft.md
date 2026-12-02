# Sensor raft

## Background

The compute parts are stock raspberry pi parts or clones, and the cameras are commercial
modules. I've either painted conformal
silicone or put a layer of kapton tape over the most at risk bare conductors, but no
full housings or anything.

Current cooling expectation is that they simply don't get hot enough to matter.
Conceptually it's "propwash will handle in-flight, and we'll figure it out for
the bench", but in practice the units on the bench haven't had any observed heat
problems during testing, so I haven't looked at it further. collectd has
monitoring here.

## Base: Cheeseplate

The sensor raft base is a cheeseplate. Current unit is a Artcise CP200 ([B&H](https://www.bhphotovideo.com/c/product/1907895-REG/innorel_cp200_precision_machined_large_size_cheese.html).

* Aluminum
* Dimensions: 7.9 x 3.9 x 0.4" / 20 x 10 x 1 cm
* Weight: 0.7 lb / 300 g

It has 1/4-20 and 3/8-16 threaded holes and a few slots. Modeled as `artcise-cp-200`
in Fusion in the "Admin" project.

## Basic Design: 1/4-20 Forest

The cheese plate is suspended from the frame with 4 rubber
isolators. The battery rides on the raft: on top of the frame it was upsetting the compass
when the motors ran. The camera mounts attach directly (corner mounts for the campod
modules, and the centerline truncated-wedge mount for the blackfly when it
is in use). Several 6" 1/4-20 bolts screw into the cheeseplate with a nut
jammed down against the surface to lock them; I'm still iterating on the
layout and whether to use any 3/8" bolts. Current thinking is to accept that
1/4" bends in a crash, but be happy that consumes energy which would otherwise
be damaging the payload.

Compute nodes are hung on the landing gear bolts, since they don't need
the positional stability of the raft base itself, and maybe it helps stop
the legs from ringing too much on their own. Also it's better than loose or
zip-tied.

The raft is where the payload comes together: what it carries and how it hangs. The raft
itself (the 10 mm aluminum cheese plate, the rubber isolators it hangs on, the gimbal dampers
held in reserve) is in [flight-platform-build-log.md](flight-platform-build-log.md), "Sensor
raft material (2026-10-27)". Each pod's own mounts -- the camera wedges at the corners and the
Zero mounts on the landing-gear bolts -- are in [campod.md](../campod.md), *Mounting*.

## Battery holder

Holds the flight battery side to side on the raft, with a 7 mm tunnel under it so cables can
route from one side of the battery to the other without going up or around.

## Coordinator compute mounts

`coord-mount` in Fusion.

* v1 was just a hole for the bolt and a tab with a mounting hole on it. Worked okay
  for purpose, broke in the crash (not a problem).
* v2 tried to add a mount for the stack of power buses, didn't work in a few ways.
* v3: closer on power fit. Problems:
  * 1/4-20 is wrong position relative to the mounting hole we're targeting. Should
    be approx 1.5mm further away in both dimensions, but keep the upright and the tab
    shape which are correct.
  * Cut off the corners of the tab with teh M4 on it, there's a fillet on the mating
    surface that's making us stand off (only on the coner, not on the flats).
  * Move coordinator 1mm further away from the bolt to give a little more clearance
    where its bottom almost hits parts on the power thing.
  * Maybe: add a second tab for the other side of the two power things, so it's held
    in a U rather than just by a single tab on one side. But it's not really THAT
    heavy.
* v4: Fits the power unit nicely, but coord spacing isn't the same as power holes.
* v5: Changed to a slot for the coordinator instead of a single hole, see if that makes
  it adjustable enough. Trying to avoid needing explicit top and bottom mounts to
  offset in opposite directions.
* Planned (2026-12-02): the Coordinator on the side of the battery holder, which runs side to
  side, with all the cables run through its tunnel ([*Battery holder*](#battery-holder)).
