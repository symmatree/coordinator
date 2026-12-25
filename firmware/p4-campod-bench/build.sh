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
		-o "p4-campod-bench-$name.bin"
	cp "build-$name/p4-campod-bench-$name.bin" "$OUT/"
}

build rev3 "sdkconfig.defaults"
build rev-lt3 "sdkconfig.defaults;sdkconfig.defaults.rev-lt3"
build rev-lt3-rollover "sdkconfig.defaults;sdkconfig.defaults.rev-lt3;sdkconfig.defaults.rollover"
build rev3-rollover "sdkconfig.defaults;sdkconfig.defaults.rollover"
build rev-lt3-overrun "sdkconfig.defaults;sdkconfig.defaults.rev-lt3;sdkconfig.defaults.overrun"
build rev3-overrun "sdkconfig.defaults;sdkconfig.defaults.overrun"
build rev-lt3-ledsweep "sdkconfig.defaults;sdkconfig.defaults.rev-lt3;sdkconfig.defaults.ledsweep"
build rev3-ledsweep "sdkconfig.defaults;sdkconfig.defaults.ledsweep"
