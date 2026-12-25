# Camera frame timing against the PPS on the Olimex ESP32-P4-DevKit (README.md).
#
#   docker build -t p4-pps-bench .
#   docker run --rm -v "$PWD/out:/out" p4-pps-bench
#   # -> out/p4-pps-bench-rev3.bin, out/p4-pps-bench-rev-lt3.bin (merged images, flash at 0x0)
FROM espressif/idf:v6.1.1@sha256:2b4f966c37eaedc19542b0637a5f850b2eff9478d8e858192aa0073d92c2dc91

WORKDIR /project
COPY . .
CMD ["./build.sh"]
