#!/usr/bin/env bash
# What needs no hardware, on the host, in the image the Dockerfile builds.
set -euo pipefail
cd "$(dirname "$0")/.."
WARN=(-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror)
DRONECAN=components/dronecan
T=$(mktemp -d)

cc "${WARN[@]}" -o "$T/pps_lock" test/test_pps_lock.c main/pps_lock.c -lm
"$T/pps_lock"
c++ -std=c++20 "${WARN[@]}" -o "$T/stream_format" test/test_stream_format.cpp main/stream_format.cpp
"$T/stream_format"

(cd "$T" && cc -I"$OLDPWD/$DRONECAN/include" -c "$OLDPWD/$DRONECAN"/src/*.c)
c++ -std=c++20 "${WARN[@]}" -isystem "$DRONECAN/include" -o "$T/can_node_host" \
	test/can_node_host.cpp main/can_node.cpp "$T"/*.o
PYTHONPATH=/opt/dronecan/pydronecan /opt/dronecan/venv/bin/python test/test_can_node.py "$T/can_node_host" dsdl
