#!/usr/bin/env bash
# Build both chip-revision images and write each as one merged image (flash at 0x0) to $OUT.
set -euo pipefail
OUT=${OUT:-/out}
mkdir -p "$OUT"

build() {
    local name=$1 defaults=$2
    idf.py -B "build-$name" -D SDKCONFIG="build-$name/sdkconfig" \
        -D SDKCONFIG_DEFAULTS="$defaults" set-target esp32p4 build
    idf.py -B "build-$name" -D SDKCONFIG="build-$name/sdkconfig" merge-bin \
        -o "p4-sd-bench-$name.bin"
    cp "build-$name/p4-sd-bench-$name.bin" "$OUT/"
}

build rev3 "sdkconfig.defaults"
build rev-lt3 "sdkconfig.defaults;sdkconfig.defaults.rev-lt3"
