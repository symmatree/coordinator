# The slcan bridge for the Adafruit RP2040 CAN Bus Feather (README.md):
#   docker build -t feather-slcan . && docker run --rm -v "$PWD/out:/out" feather-slcan
#   -> out/slcan_bridge.ino.uf2
FROM ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl python3 \
    && rm -rf /var/lib/apt/lists/*
ARG CLI_VERSION=1.6.1
ARG CLI_SHA256=dfc19ec8da960ac5ab8b527a8964ce1ba9252b29bf025971c496efc3294f24c4
RUN curl -fsSL -o /tmp/cli.tgz \
      https://github.com/arduino/arduino-cli/releases/download/v${CLI_VERSION}/arduino-cli_${CLI_VERSION}_Linux_64bit.tar.gz \
    && echo "${CLI_SHA256}  /tmp/cli.tgz" | sha256sum -c - \
    && tar -xzf /tmp/cli.tgz -C /usr/local/bin arduino-cli && rm /tmp/cli.tgz
# Earle Philhower's RP2040 core and Adafruit's MCP2515 library, pinned.
RUN arduino-cli config init \
    && arduino-cli config add board_manager.additional_urls \
       https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json \
    && arduino-cli core update-index \
    && arduino-cli core install rp2040:rp2040@6.5.0 \
    && arduino-cli lib install "Adafruit MCP2515@0.2.1"
WORKDIR /project
COPY slcan_bridge slcan_bridge
CMD ["sh", "-c", "arduino-cli compile --fqbn rp2040:rp2040:adafruit_feather_can --output-dir /out slcan_bridge"]
