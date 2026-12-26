# What has needed a fresh flash

*Every image put on the P4 since 2026-12-25, why it took a flash, and what it would be on a base
firmware that is always there: on the CAN bus, sending its heartbeat and reports, whatever else it is
doing. A pod on the vehicle has no USB. Add a line for each flash.*

**Kinds:**
- **setting:** a value the base could take over CAN.
- **command:** something the base could be told to do.
- **code:** new behaviour. It needs an image however it is delivered.

| when | image | what it was for | kind | on the base |
|---|---|---|---|---|
| 12-25 | `p4-link-bench` 08129b6 | CAN heartbeat and echo; PPS intervals | code | this is the start of the base |
| 12-25 | `p4-pps-bench` 74c5cfd | camera free-running, encoder and card unused, eight frame-length steps | setting, command | lock off; encode and write off; set the frame length; report each frame's and pulse's stamp |
| 12-25 | `p4-campod-bench` f764dc9 | the PPS lock | code | -- |
| 12-25 | `p4-pps-bench` 74c5cfd again | to stop f764dc9's reset loop | none | see *A board that keeps resetting* |
| 12-25 | `p4-campod-bench` 74c5cfd, f764dc9, 74c5cfd | the brownout, build against build | code | comparing builds is flashing builds |
| 12-25 | `p4-imx708-bench` 74c5cfd | to leave the sensor in standby before a boot | command | sensor to standby; reboot |
| 12-25 | `p4-campod-bench` e00e0a9 | the card's switch-on timed in hardware | code | -- |
| 12-25 | `p4-campod-bench` bb21f21 | that and the lock together | code | -- |
| 12-25 | `p4-campod-bench` 27e8fbc | 120 frames, not 240; the steps before the first frame timed | setting, code | start and stop; the timings in the report |
| 12-25 | `p4-campod-bench` 3b67b61, rollover | the next file reserved in the background; 600 frames; frames padded to 5 MB | code, setting | start and stop; the padding as a test setting |
| 12-25 | `p4-campod-bench` rollover-quiet | when the next file is reserved | code | the trigger could be a test setting |
| 12-25 | `p4-campod-bench` 4ef8f15, overrun | commits and labels; frames padded to 7.6 MB and painted by number | code, setting | padding and painting as test settings |
| 12-25 | `p4-campod-bench` d658db1, ledsweep | the lock point stepped through +/-32 ms; exposure 5 ms | setting | lock offset; exposure |
| 12-25 | `p4-campod-bench` ledsweep again | exposure 20 ms, not 5 | setting | exposure |
| 12-25 | `p4-campod-bench` c8bd6c1, 8c6ba13 | on the bus; start, stop, time and settings over it | code | the base |
| 12-26 | `p4-campod-bench` with two slots | the last over USB: the flash layout changes | code | what updates over CAN need |

**Not a flash, but only possible over USB today:** the console and its logs, every reset between trials, and
the sensor's register partition, once per board.

## A board that keeps resetting

f764dc9 reset about 1 s after its firmware started, on every boot, for as long as it was powered
(`20261225-brownout-loop`). USB flashing gets in through the chip's ROM. An update over CAN has to
come from the firmware that is running, which here never ran for more than a second.
