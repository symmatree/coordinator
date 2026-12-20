# p4-sd-bench -- SD write throughput on the ESP32-P4-DevKit

The first step of the ESP32-P4 campod exploration (coordinator#824): can the Olimex
ESP32-P4-DevKit write full-frame IMX708 raw stills to its microSD card fast enough? One
RAW10-packed 4608x2592 frame is 14,929,920 bytes, so capture at one frame per second needs
about 15 MB/s sustained.

## What it does

At UHS-I SDR50 (100 MHz, 1.8 V), with the SD host's DMA burst set to 16 beats (FIFOTH
`dma_multiple_transaction_size` 3, `tx_wmark` 256; IDF's P4 driver leaves single-beat
transfers), bypassing FAT, one command per frame:

1. **Raw read**, ten frames.
2. **Raw writes, sixty frames**, each on an allocation-unit boundary, every 512-byte sector
   stamped with its frame and sector number.
3. **Read-back check** of every sector written: stamp and pattern.

Earlier runs tested FAT, erase, per-MiB writes, CMD20 and a FIFOTH sweep; their results are
below.

The card's last GiB is filled last by FAT32, so the filesystem is left intact on a card that
is not nearly full; anything stored there is overwritten. Each test prints one line:

```
RESULT test="SDR50: write, AU-aligned, tx_wmark=256 msize=5 fifoth=0x50000100" frames=10 sustained_MBps=... slowest_frame_MBps=... fastest_frame_MBps=... slowest_call_ms=...
```

and the card lines give the clock in use; the fifoth lines give the register as mounted.

At every boot the card is power-cycled: LDO VO4 is set to 3.3 V, then the card is held off
for 1 s with its bus lines driven low. A chip reset leaves the card powered, and a card that
switched to 1.8 V in the last run fails identification. GPIO45, the card's power switch, is
in the VDDPST_5 IO domain, which this board feeds from VO4 (U1 pin 85 on `/ESP_LDO_VO4`). With
VO4 at 1.8 V, driving GPIO45 high leaves FET1's gate about 1.5 V below its 3.3 V source, and
the P-FET stays on. Three warm boots failed that way; a cold USB power-up worked.

### Measured, 2026-12-19, PNY Elite-X 64 GB (U3, V30, A1), FAT32 with 32 KiB clusters

V30 rates the card for 30 MB/s of sustained sequential writing.

- **Through FAT, 1 MiB `write()` calls, every bus mode:** 5.95-8.42 MB/s sustained, the
  fastest file never above 9.4 MB/s from 40 to 100 MHz. DDR50 was dropped: it came back
  without UHS-I after the SDR50 mode (the power cycle above), so it ran at 50 MHz and 3.3 V.
- **At SDR50, sustained (fastest frame):**

  | Write | MB/s |
  |---|---|
  | FAT, 1 MiB `write()` calls | 7.36 (9.22) |
  | Raw, one command per 32 KiB cluster | 6.70 (9.73) |
  | Raw, one command per MiB | 8.46 (11.20) |
  | Raw, one command per frame | 8.61 (11.25) |

  FAT is not the limit; a single 14.9 MB command peaks at 11.25 MB/s.
- **Raw, one command per frame, at SDR50 (4d9a85d, warm boot):**

  | Test | Sustained MB/s | Fastest frame | Slowest frame |
  |---|---|---|---|
  | Read | 32.83 | 32.90 | 32.81 |
  | Write, each frame on a 4 MiB AU boundary | 9.55 | 11.22 | 6.17 |
  | The same after erasing the region | 9.61 | 11.20 | 6.14 |
  | The same, one command per MiB | 8.33 | 11.13 | 5.31 |

  The host path carries 32.8 MB/s; the limit is this card's writing, about 11.2 MB/s with
  stalls of up to 2.4 s a frame on top. The card reports a 4 MiB AU. The erase took 54 ms for
  168 MB, so it marks blocks rather than erasing them.
- **After CMD20 "start recording" (77ae7fb):** V30's 30 MB/s is promised under Speed Class
  Control. The card accepted it (R1 0x00000800: transfer state, no error bits), and AU-aligned
  frame writes after it sustained 9.75 MB/s, fastest frame 11.24, slowest 6.40: no change.
  On this card nothing the host sends gets past about 11.2 MB/s.

Board specifics, from the Rev F schematic: GPIO45 switches the card's power (a P-channel FET,
low = on), and the SD lines' pull-ups run from the on-chip LDO channel 4, which is what lets
UHS-I switch the IO to 1.8 V.

## The card

FAT32, with at least 150 MB free. The firmware never formats the card; it writes and then
deletes `bench00.raw` to `bench09.raw` in the root. An exFAT card (most cards over 32 GB) fails
the mount.

## Build

CI builds it (`build-firmware`, artifact `p4-sd-bench-firmware`):

```sh
gh run download -n p4-sd-bench-firmware
```

or locally:

```sh
docker build -t p4-sd-bench .
docker run --rm -v "$PWD/out:/out" p4-sd-bench
```

Either gives two merged images. ESP-IDF builds for one P4 chip-revision family at a time, and
an image for one does not boot on the other:

- `p4-sd-bench-rev3.bin` for chip revision v3.0 and later;
- `p4-sd-bench-rev-lt3.bin` for revisions below v3.0.

`esptool --chip esp32p4 chip-id` prints the revision. Flashing the wrong one fails at boot with
a chip-revision message.

## Flash and run

ESP-IDF is not needed to flash: esptool alone does it, on Windows (a COM port) as well as
Linux (`/dev/ttyACM0`). Espressif publishes standalone esptool binaries on its GitHub releases,
or `pip install esptool`. esptool 4.x spells the commands `chip_id` and `write_flash`.

```sh
esptool --chip esp32p4 -p COM5 chip-id
esptool --chip esp32p4 -p COM5 write-flash 0x0 p4-sd-bench-rev3.bin
python -m serial.tools.miniterm COM5 115200    # or any serial terminal at 115200
```

Under WSL2 the board has to be attached first with `usbipd-win` (`usbipd attach --wsl`),
again after any reset that re-enumerates USB.

The console is on UART0 and on the USB Serial/JTAG port. The run starts at every boot and
takes a few minutes. A reset re-enumerates the USB port, so a terminal on it drops and misses
whatever is printed before it reconnects. So when the run finishes, the firmware prints a
summary (each card line and `RESULT` line) every 5 seconds, indefinitely: connect any time
after the run and copy one summary block.

- **FIFOTH sweep (d31c883):** IDF's P4 `sdmmc_ll_init_dma` never sets FIFOTH (the S31's sets a
  64-beat burst), so the DMA ran single-beat. Writes, AU-aligned, one command per frame:

  | `tx_wmark` | Burst (beats) | Sustained MB/s | Fastest frame | Slowest frame |
  |---|---|---|---|---|
  | 0 (as mounted) | 1 | 8.62 | 11.24 | 6.27 |
  | 256 | 1 | 8.68 | 11.24 | 6.07 |
  | 256 | 16 | 24.80 | 43.55 | 8.98 |
  | 256 | 64 | 17.49 | 43.80 | 9.21 |
  | 448 | 64 | 17.99 | 44.13 | 9.67 |

  The burst size is the fix; the watermark alone changed nothing. A clean frame now takes
  about 340 ms, 87% of SDR50's 50 MB/s. The slow frames (9-10 MB/s) come in pairs: the card's
  own pauses. DDR50 failed to mount (tuning read timeouts, then `send_scr` 0x106).
- **16-beat burst, sixty frames, read back (e24f503):** setting FIFOTH's burst to 3 also took
  the IDMAC's `bmod.pbl` from 0 to 3 (bmod 0x82 to 0x382).

  | Test | Sustained MB/s | Fastest frame | Slowest frame |
  |---|---|---|---|
  | Read, 10 frames | 45.03 | 45.12 | 44.98 |
  | Write, 60 frames, AU-aligned, stamped | 19.03 | 43.81 | 8.67 |
  | Read-back check | 0 bad of 1,749,600 sectors | | |

  After the first frames the writes repeat every six frames: one of 0.58-0.89 s, three of
  about 342 ms (43.7 MB/s), two of 1.0-1.7 s; a six-frame cycle takes 4.5-4.7 s. Replaying
  those times against frames arriving once a second, up to three frames are in flight at once
  and the queue does not grow; at one every 0.75 s it falls behind. Three RAW10 frames are
  44.8 MB, more than the 32 MB of PSRAM.
