# can-pods

The coordinator's end of the ESP32-P4 pods' CAN bus. What a pod is told and what it says is
[docs/pod-model.md](../../docs/pod-model.md); this sends the coordinator's part of it, over DroneCAN
with [pydronecan](https://github.com/dronecan/pydronecan).

- **Addresses.** A pod says nothing until it has one. This runs pydronecan's address server, which
  gives each board the same address every time, by the chip's own ID. The list is
  `/var/lib/coordinator/can/addresses.sqlite`. It is the only allocator on the bus: a second one, such as the
  DroneCAN GUI's, has to be off.
- **The time.** 0.4 s after each pulse it sends `dronecan.protocol.GlobalTime` naming the second that
  pulse began. The second is the DS3234's, from the file `coord-rtc feed` writes after every pulse
  ([docs/time-base.md](../../docs/time-base.md)). With no pulse, or a chip that has lost its time,
  it sends nothing.

Its journal says which board has which address, and when one comes or goes:
`journalctl -u can-pods`.

## How it runs

`can-bridge.service` on the host makes `can0` out of the USB bridge when that is plugged in
(`host/ansible/roles/coordinator-hardware`). `can-pods.service` starts and stops with it, and with
nothing else: stopping the collection stack leaves the pods with the time.

`test_can_pods.py` runs at image build, against a second DroneCAN node over the library's UDP bus.
