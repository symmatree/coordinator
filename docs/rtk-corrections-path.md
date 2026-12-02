# RTK corrections delivery path (base station -> NTRIP -> mLRS -> F9P)

How RTCM3 corrections get from the ground base station to the rover's ZED-F9P, and the
rates involved. They go over a dedicated mLRS link from the attic: a RadioMaster Ranger to a
second receiver on the FC's SERIAL7, which takes the handheld radio out of the path (the case
and the numbers:
[coordinator#209](https://github.com/symmatree/coordinator/issues/209#issuecomment-6430447924)).
It does not address Float-not-Fixed, which is
[coordinator#195](https://github.com/symmatree/coordinator/issues/195). The Boxer's ELRS link,
through its WiFi backpack, carries telemetry to a logging mavproxy and no corrections; what
breaks on that hop is under [The ELRS backpack hop](#the-elrs-backpack-hop).

The failure sections distinguish what was observed from what was read in firmware. The
physical ground kit (radio, backpack, IPs, ELRS profiles) is inventoried in
[`rekon10/ground-station.md`](rekon10/ground-station.md); the FC-side RTK/serial wiring in
[`rekon10/ardupilot.md`](rekon10/ardupilot.md); the under-canopy operational doctrine ("RTCM must
flow continuously") in [`rekon10/canopy-ops.md`](rekon10/canopy-ops.md).

## The path, hop by hop

```
ZED-F9P base (ttyACM0)                              [ tiles cluster, node acebase ]
   -> str2str  (serial -> tcp 127.0.0.1:5015)
   -> str2str  (tcp 5015 -> local NTRIP caster :2101/ATTIC)         rtkbase pod (ntrip ns)
   -> NTRIP caster  ntrip.tiles.symmatree.com:2101/ATTIC
   -> mavproxy ntrip module  (NTRIP client)                         mavproxy-mlrs pod (mavproxy ns)
   -> mavproxy serial master  (/dev/mlrs, 115200; sysid 254/190)
   === USB-C ===
   -> RadioMaster Ranger, mLRS Tx  (CP2102 10c4:ea60; attic, 12 V on XT30)
   -> mLRS RF uplink  (2.4 GHz, 31 Hz mode)
   -> RadioMaster RP4TD, mLRS Rx  (SERIAL7, R7/T7, 57600, MAVLink2 = MAV4)
   -> ArduPilot FC  (GPS_RTCM_DATA)
   -> ZED-F9P rover  (SERIAL2)  -> RTK Float/Fixed
```

Workloads that implement it (in **tiles**):

| Hop | Repo path | Notes |
|-----|-----------|-------|
| Base station + local caster | `tanka/environments/ntrip/`, `containers/rtkbase/` | RTKBase; `str2str` chain off the ZED-F9P base on `acebase`. Serves `ATTIC`. |
| Correction injector | `tanka/environments/mavproxy/` (`mavproxy-mlrs`), `containers/mavproxy/` | MAVProxy on `acebase`, master `/dev/mlrs` (udev symlink from tiles `tf/nodes/patches/acebase-gnss.yaml`); NTRIP client -> `GPS_RTCM_DATA` on its one link. Starts the NTRIP client only once the FC reports a 3D fix (`mavproxy_ntrip.py` waits for a position). Logs to `ground-tlogs/mlrs/`. |
| Air link | mLRS, Ranger -> RP4TD (`ardupilot/inputs/mlrs-link.param`) | **Not a cluster workload** -- firmware on the two radios, v1.4.04. Carries telemetry down as well. |
| ELRS link (logging only) | `tanka/environments/mavproxy/` (`mavproxy`) | The backpack instance: `hostNetwork`, `udpin:0.0.0.0:14550`, no NTRIP. Logs to `ground-tlogs/`. |

Endpoints: caster `ntrip.tiles.symmatree.com:2101/ATTIC`; Mission Planner TCP
`mavproxy-mlrs.tiles.symmatree.com:5770` (mLRS) or `mavproxy.tiles.symmatree.com:5760` (ELRS),
one client each, Mission Planner as sysid 255; backpack `http://boxer-txbp.local.symmatree.com`
(`10.0.6.120`). The tiles hostnames resolve to 10.x on the site LAN.

**Confirmed end to end on 2026-11-03/04**, bench, Boxer off: the FC's GPS_RAW_INT in the mLRS
tlog (`ground-tlogs/mlrs/20261103T225140Z`) goes 3D at 23:57:15Z, DGPS at 00:00:21Z, then RTK
float most of the time with brief DGPS dips, and RTK fixed at 00:45:38Z and 02:12:31-02:13:56Z
(17-24 satellites). The first boot with corrections over mLRS (2026-11-02) had started NTRIP at
12:47:54Z but only ever reached a 3D fix on 4 satellites.

## Rates and message set

- **RTCM3 from the base**: the message set is `local_ntripc_msg` in tiles
  `tanka/environments/ntrip/settings.conf`, currently `1005(10),1074,1094` -- station coords
  (0.1 Hz) and MSM4 for GPS and Galileo (~1 Hz). That file also records why GLONASS and BeiDou
  were cut (the experiment in
  [coordinator#199](https://github.com/symmatree/coordinator/issues/199), measured against the
  ELRS uplink) and the line to revert to. Base position
  `40.5323232197 -80.0418241688 327.892`.
- **mLRS budget** (31 Hz mode): one frame each way every 32 ms, 64 B of serial payload up and 82
  B down (mLRS `frame_types.h`, `setup.h`): **2000 B/s up, 2560 B/s down** at full link quality.
  The current set is ~17% of that uplink, the six-message set ~32%; coordinator#676 is the
  review of the constellations and messages on this link.
- **Backpack MAVLink ports** (default): sends on **14550**, listens on **14555**.
  mavproxy's `udpin` binds **14550**, so the backpack's broadcast lands on mavproxy;
  mavproxy replies to the backpack's `:14555`. (This reply is what anchors the
  backpack -- see below.)

## The ELRS backpack hop

The backpack carries telemetry to the `mavproxy` logging instance and no corrections. Below is
what was observed on it while it was the corrections path.

The failure -- rover never reaches RTK, mavproxy shows `no link` for the whole flight,
everything upstream verified healthy
([coordinator#99](https://github.com/symmatree/coordinator/issues/99) 2026-07-12, tiles#664
2026-07-30) -- has been seen on the backpack's own status endpoint since, and it is
**the backpack's WiFi association**, not where its MAVLink goes once associated.

**1. Association, observed 2026-08-03 (coordinator#99).** The backpack had fallen back to its own AP
(an `ExpressLRS TX Backpack` SSID visible in the yard), acebase could not reach it, and
its ARP entry was stale. From the 1.5.9 source: a `WL_CONNECTION_LOST` went straight to AP
fallback with no reconnect, and WiFi power-save was left on. The build in
[`firmware/backpack/`](../firmware/backpack/README.md) (upstream 1.5.9 plus our patch,
coordinator#173/#204) reconnects instead of falling back, disables power-save, and exposes the link
state on `/mavlink`. The reconnect was seen working on 2026-08-12 (`reconnects` incremented
while still in STA). It is reduced, not gone: on 2026-09-23 the backpack rebooted
mid-session (`uptime_ms` reset, counters reset) and re-associated 23 s before arm.

**2. Coverage, observed 2026-08-14 (coordinator#196, 2026-09-08 comment).** Walking into the woods,
backpack RSSI went -72 -> -87 dBm, it stopped answering at FC t~137 s and never came back;
`GPA.RTCMFU` stopped advancing across the deep-woods window; RTK coasted ~40 s on the last
corrections and collapsed. `overflows_down` was 0 throughout, so it was not congestion. This
is the one in-flight loss of corrections in the record. (The 2026-08-12 "RTCM lost between
mavproxy and the FC" finding was retracted on coordinator#195: `RTCMFU` counts only fragmented RTCM,
and the byte stream was continuous.)

**3. The GCS latch: real in the source, never caught, easy to avoid.** The backpack
broadcasts MAVLink until the first UDP packet from any GCS arrives, then unicasts to that
address only, and `gcsIPSet` is never cleared until it reboots
([`lib/WIFI/devWIFI.cpp`](https://github.com/ExpressLRS/Backpack/blob/1.5.9/lib/WIFI/devWIFI.cpp),
byte-identical in 1.5.9 and master). So a Mission Planner with UDP auto-connect on the
same subnet could capture the stream. Every `ip.gcs` sample taken since the endpoint became
readable has shown the mavproxy host, including through the 2026-08-14 loss and across the
whole 2026-09-23 armed window (Mimir, `backpack_mavlink_gcs_info`). The avoidance is not
running another GCS against the backpack's subnet while flying. It was never a major
problem; it stays here so nobody re-derives it from the source.

## Reading the backpack's status endpoint

`GET http://boxer-txbp.local.symmatree.com/mavlink` (route `server.on("/mavlink", ...)`,
`WebMAVLinkHandler`) returns:

```json
{ "enabled": true,
  "counters": { "packets_down": N, "packets_up": N, "drops_down": N, "overflows_down": N },
  "ports":    { "listen": 14555, "send": 14550 },
  "ip":       { "gcs": "10.0.99.14" },   // a sample, not a constant -- see below.
                                        // "IP UNSET" == still broadcasting, unlatched
  "protocol": "UDP",
  "link":     { "rssi": -78, "ssid": "...", "bssid": "...", "reconnects": 1, "uptime_ms": 211727 } }
```

The `link` block is our patch's addition, not stock -- its presence is also how you tell
which firmware is on the unit.

- `ip.gcs` is the GCS it latched to. It should be the address of whichever host is running
  mavproxy. **Resolve that address rather than comparing against a remembered one:**
  acebase's is DHCP-assigned and has changed. `"IP UNSET"` means it hasn't latched yet.
- `link.rssi`, `link.bssid` and `link.reconnects` are the association story. `reconnects`
  lands at 1 on a clean boot; only increments above that are link losses.
- `counters` need care, and have already produced wrong readings. `drops_down` is one
  global sequence counter across three interleaving MAVLink sources, so per-source gaps
  read as huge losses -- **use `overflows_down`**. And `packets_up` is **not** proof of
  delivery: on 2026-08-12 it climbed steadily at ~6/s through a window when the FC was
  receiving nothing.
- `link.uptime_ms` distinguishes a power-cycle from a link drop across a gap in sampling
  -- compare its delta against wall-clock, not just whether it went backwards.

Record it per flight rather than curling by hand; `analysis/tools/backpack-link-watch` (coordinator
[#201](https://github.com/symmatree/coordinator/pull/201)) does that and documents the
traps above in more detail.

## Recovery

Read `/mavlink` first, or the `job="backpack"` series in Mimir, before power-cycling anything.

- **Not answering at all**, or an `ExpressLRS TX Backpack` AP is visible: it is off the house
  WiFi. Power-cycle the Boxer; the patched firmware should then associate and stay. Entering
  the home WiFi credentials at flash time has been more reliable than setting them at runtime.
- **Answering, `ip.gcs` is not the mavproxy host:** the latch went elsewhere. Take that host
  off the link and power-cycle the backpack so it re-broadcasts. Not yet seen in practice.
- **Answering, `ip.gcs` correct, RSSI falling:** that is coverage, and there is nothing to
  reset. Corrections do not depend on it; they go over mLRS.

The backpack's Telem mode must be **WiFi** for any of this to apply; a reflash resets it to
Off, and "Enable Backpack WiFi" in the Lua is the config/update session, not the bridge.

## Related

- Backpack association bug: [coordinator#99](https://github.com/symmatree/coordinator/issues/99).
  Closed occurrence: [tiles#664](https://github.com/symmatree/tiles/issues/664).
- Ground kit inventory (radio, backpack, ELRS profiles, IPs):
  [`rekon10/ground-station.md`](rekon10/ground-station.md).
- FC-side RTK/serial (F9P on SERIAL2, ELRS serial modes):
  [`rekon10/ardupilot.md`](rekon10/ardupilot.md); path summary in [`rekon10/flight-platform.md`](rekon10/flight-platform.md).
- Under-canopy correction doctrine (why RTCM must flow continuously):
  [`rekon10/canopy-ops.md`](rekon10/canopy-ops.md).
- Backpack firmware: what we build and flash is [`firmware/backpack/`](../firmware/backpack/README.md)
  (tag 1.5.9 + WiFi patch). `~/expresslrs-backpack` is a convenience clone of upstream
  **master** for reading `lib/WIFI/devWIFI.cpp` -- check the tag before citing it as what runs.
