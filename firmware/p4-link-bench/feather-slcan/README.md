# feather-slcan -- the CAN bus as an slcan device, on an Adafruit RP2040 CAN Bus Feather

The host side of the p4-link-bench bus. The Feather (Adafruit 5724: RP2040 with an MCP25625,
which is an MCP2515 controller with its transceiver) bridges CAN to an slcan (LAWICEL) serial
device over USB. Linux attaches one with `slcand` and gets a SocketCAN interface (`can0`);
`python-can` talks to it directly with its `slcan` interface, without the kernel driver.

## Build and flash

```sh
docker build -t feather-slcan . && docker run --rm -v "$PWD/out:/out" feather-slcan
```

That builds with arduino-cli 1.6.1 (checked against its SHA-256), the Earle Philhower RP2040
core 6.5.0 and Adafruit MCP2515 0.2.1, and writes `out/slcan_bridge.ino.uf2`. To flash it,
open the Feather's serial port at 1200 baud and close it, which reboots the RP2040 into its
USB bootloader as a drive named `RPI-RP2`. Copy the UF2 onto that drive. The board comes back
as a new USB device (239a:812f, "Feather RP2040 CAN"), so a usbipd attachment has to be made
again.

## What it answers

- `S0`-`S8`: the bitrate, 10k to 1M. The default is 1 Mbit/s.
- `O`: open. `L`: open listen-only. `C`: close.
- `t`/`T`/`r`/`R`: send a frame, standard or extended, data or remote.
- `V`, `N` and `F`: version, serial number and status.
- Anything else is accepted and ignored.

Received frames come back as `tIIILDD..` or `TIIIIIIIILDD..`, terminated by `\r`; there are no
timestamps. At startup the firmware takes the MCP25625 out of standby (`PIN_CAN_STANDBY` low)
and resets the controller.

## Bench result (2026-12-20)

The P4 (p4-link-bench at 250 kbit/s, through an Adafruit CAN Pal) and this Feather were on a
short bus, terminated at both ends, with the Feather on the workstation's USB.
`cantest.py /dev/ttyACM1 250000`:
- python-can received every heartbeat (ID 0x110, count and uptime in step).
- 50 of 50 echo requests (ID 0x200) came back as 0x201 with the same data.
- The round trip had a median of 10.3 ms (9.3-12.4). Most of that is the P4 bench loop's 10 ms
  poll and the USB serial hops; a frame is about 0.5 ms on the wire at this rate.

The workstation's WSL kernel has the CAN core but not the slcan or gs_usb drivers, so
`slcand` was not tried there. On the coordinator, `slcand` at 250 kbit/s brought up `can0`:
heartbeats arrived, `cansend can0 200#..` came back as 0x201, and the bus was error-active.

## At 1 Mbit/s, on the coordinator (2026-12-25)

The P4 cabled to the coordinator as on the vehicle, the Feather on the coordinator's USB,
`slcand -o -c -s8`:
- 28 heartbeats in 28 s, none missing.
- 5 of 5 `cansend can0 200#..` frames came back as 0x201, 4-7 ms later in `candump`.
- The bus stayed error-active, with no errors on either side while `can0` was open.

## Bursts (2026-12-25)

A frame at a time is all the runs above sent. With a pod's 8-frame status message going out back to back at
1 Mbit/s, `candump` showed every second frame of it missing, in 20 messages of 20. The frames that came through were
0.2-0.45 ms apart; at 1 Mbit/s an extended frame of 8 bytes takes about 0.13. The pods and the coordinator use
250 kbit/s, where it takes about 0.5.
