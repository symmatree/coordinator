// The SD card: its power, and mounting it. ../../p4-sd-bench/README.md.
#pragma once

#define CARD_MOUNT "/sd"
#define RECORDINGS CARD_MOUNT "/p4cap"

// Power-cycles the card, unless this is a power-on, and mounts it at CARD_MOUNT: at SDR50 or, failing
// that, at high speed.
bool card_mount();
