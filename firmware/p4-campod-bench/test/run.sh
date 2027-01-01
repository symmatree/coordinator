#!/usr/bin/env bash
# The host tests, in the image the Dockerfile builds: this directory's, and the pod model's.
set -euo pipefail
cd "$(dirname "$0")/.."
WARN=(-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
DRONECAN=components/dronecan
T=$(mktemp -d)

cc "${WARN[@]}" -Werror -o "$T/pps_lock" test/test_pps_lock.c main/pps_lock.c -lm
"$T/pps_lock"
c++ -std=c++20 "${WARN[@]}" -Werror -o "$T/stream_format" test/test_stream_format.cpp main/stream_format.cpp
"$T/stream_format"

c++ -std=c++20 "${WARN[@]}" -Werror -o "$T/pod" pod-model/{test_pod,pod,log_buffer}.cpp
"$T/pod"
(cd "$T" && cc -I"$OLDPWD/$DRONECAN/include" -c "$OLDPWD/$DRONECAN"/src/*.c)
c++ -std=c++20 "${WARN[@]}" -isystem "$DRONECAN/include" -o "$T/can_node_host" \
	pod-model/{can_node_host,can_node,pod,log_buffer}.cpp "$T"/*.o -lpthread
PYTHONPATH=/opt/dronecan/pydronecan /opt/dronecan/venv/bin/python \
	pod-model/test_can_node.py "$T/can_node_host" pod-model/dsdl
