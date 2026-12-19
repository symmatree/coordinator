# p4-sd-bench -- SD write throughput on the ESP32-P4-DevKit

The first step of the ESP32-P4 campod exploration (coordinator#824): can the Olimex
ESP32-P4-DevKit write full-frame IMX708 raw stills to its microSD card fast enough? One
RAW10-packed 4608x2592 frame is 14,929,920 bytes, so capture at one frame per second needs
about 15 MB/s sustained.

## What it does

At UHS-I SDR50 (100 MHz, 1.8 V) it writes ten frames from one buffer in PSRAM, four ways:

1. **Through FAT:** one file per frame in 1 MiB `write()` calls, with `fsync` and `close`
   counted. FatFs splits every direct write at a cluster boundary (`f_write` in
   `components/fatfs/src/ff.c`), so this is one card write command per cluster.
2. **Raw, one command per cluster:** the same command size, with FAT taken out.
3. **Raw, one command per MiB.**
4. **Raw, one command per frame:** a single multi-block write of 14.9 MB.

The raw writes go to the card's last GiB, which FAT32 fills last, so the filesystem is left
intact on a card that is not nearly full; anything stored there is overwritten. Each test
prints one line:

```
RESULT test="raw, one command per MiB" frames=10 sustained_MBps=... slowest_frame_MBps=... fastest_frame_MBps=... slowest_call_ms=...
```

and the card line gives the clock in use and the FAT cluster size.

On 2026-12-19 a PNY Elite-X 64 GB (U3, V30, A1) wrote through FAT at 5.95-8.42 MB/s at every
bus mode from 20 to 100 MHz, the fastest file never above 9.4 MB/s; V30 rates the card for
30 MB/s of sustained sequential writing. DDR50 was dropped: after an SDR50 run the card came
back without UHS-I, so the mode ran at 50 MHz and 3.3 V.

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
