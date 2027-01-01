# The pod model: what a camera pod can be told, and what it says

One set of operations, state and rules for a camera pod, whatever carries the messages. A channel
(CAN, HTTP, MQTT) translates to and from it and adds no meaning of its own.

The ESP32-P4 pod's firmware is written to this ([coordinator#1020](https://github.com/symmatree/coordinator/issues/1020)), on
[containers/pod-model](../containers/pod-model), which is the part of it any pod can use.
The Pi campods' contract over MQTT is [pod-bus.md](pod-bus.md).

## Rules for every channel

- **What is allowed depends on what the pod is doing,** never on how it was asked.
- **No channel needs another to be up.** In flight a P4 pod has CAN and no network; on the bench it can
  have both.
- **An operation names the result,** so repeating it changes nothing. "Record as X" while recording as X
  is already done.
- **The pod reports measurements.** Whether they are good enough is worked out by whoever reads them.

## Retained and one-off

A message is one or the other, and says which.

- **Retained:** what is wanted, or what is so. Whoever joins late, or restarts, gets the current value.
- **One-off:** something to do once. It is never retained: a retained reboot is a boot loop.

| message | direction | kind |
|---|---|---|
| record as `<stream id>`, or don't record | to all pods | retained |
| settings | to one pod | retained |
| status | from a pod | retained |
| the time | to all pods | repeated each second, being new each second |
| note: text for the recording | to all pods, or one | one-off |
| reboot | to one pod | one-off |
| update the firmware | to one pod | one-off |
| list, read, delete recordings | to one pod | one-off |
| log line | from a pod | one-off |

The sender marks a message retained and gives it a refresh period. How it is kept is the channel's:

- **MQTT** has retained messages.
- **CAN** has not, so the sender's channel code sends the current value again every period.
- **HTTP** answers a GET with the current value.

If the refreshes stop, the last value stands. Losing the bus does not end a recording.

## Recording

The pod holds what is wanted beside what it is doing, and acts when they differ.

| wanted | doing | the pod |
|---|---|---|
| record as X | idle | starts X as soon as it can |
| record as X | recording X | nothing |
| record as Y | recording X | ends X, starts Y |
| don't record | recording X | ends X |

- **It can record** once it has the time, the camera, and a file set aside on the card. Until then status
  says what it is waiting for.
- **The stream ID** comes from the coordinator and names the recording on every pod. To the pod it is
  only a name: letters, digits, `-` and `_`, up to 32.
- **An ID already on the card is carried on,** in a new file beside the old ones. That is how a pod
  that restarts resumes, and how a recording too long for one file goes on.
- **A recording that fails** leaves wanted and doing different, so the pod tries again.
- **Which corner a pod is on** is not its business. The recording carries the board's own ID, and
  which ID was on which corner is written down with the flight.

While it records, or while it takes an update, the pod refuses to start an update and to list, read or delete
recordings. It does not record while it takes an update.

## Status

One whole document each second:

- **Wanted and doing:** the stream ID wanted, the one being recorded, and why they differ if they do.
- **The recording:** the second of its first frame; frames good, and lost by reason; files.
- **Timing:** the last frame's second and its offset from the pulse; pulses that did not come a second
  after the last.
- **Card:** bus mode, free space, slowest write since the last status, most of the buffer used since then.
- **Sensor:** exposure, gain, frame length, I2C errors, camera link errors, temperature.
- **The board:** chip temperature, reset reason, uptime, bus errors, firmware on trial, held back after
  quick resets.

Firmware build, chip revision and board ID don't change while it runs, and are answered when asked for.

## Settings

A setting has a name, a value, a default and a range. A value out of range is refused, and the answer
says what the setting is. They are not saved on the pod, so any pod can stand in for another: after a restart it has the defaults
until the retained values reach it.

What only a bench test uses is a setting whose name starts with `test_`, off by default. It is not a message.

## The log

The log is records in the recording ([p4-jpeg-bench](../firmware/p4-jpeg-bench/README.md)), not a file of its own.

- **The bus carries a subset of the log.** There is one log. A record can be marked to go out on the bus as
  well, and what goes out is made from that record.
- **Status is logged,** as are the messages the pod is sent and each change of a setting.
- **When nothing is being recorded,** records wait in memory and go at the front of the next recording. If
  they outgrow it the oldest go, and how many is logged. A reset loses the ones that are waiting, so
  the bus can then have carried some that the card never gets.

## On each channel

| | CAN: DroneCAN | HTTP |
|---|---|---|
| record or don't | our own broadcast, every second | GET, PUT |
| settings | `uavcan.protocol.param.GetSet`, every 10 s | GET, PUT |
| status | our own broadcast, every second | GET |
| the time | `dronecan.protocol.GlobalTime`, after each pulse | -- |
| note, log line | `uavcan.protocol.debug.LogMessage` | POST a note; the log is in the recording |
| build, chip, board ID | `uavcan.protocol.GetNodeInfo` | GET |
| reboot | `uavcan.protocol.RestartNode` | POST |
| update | `uavcan.protocol.file.BeginFirmwareUpdate`, and the pod reads the image | PUT the image |
| list, delete | `uavcan.protocol.file.GetDirectoryEntryInfo`, `Delete` | GET, DELETE |
| read | not offered: an update of 739 KB took 152 s at 250 kbit/s | GET |

On CAN the coordinator is whoever sends the time, and only its `LogMessage`s are notes: the pods' own log lines are
`LogMessage`s too.

The time has no HTTP form because it says which second a pulse was, and has to arrive before the next one.
