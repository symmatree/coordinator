#!/usr/bin/env bash
# Run the Python tests whose environment is the JupyterHub notebook image:
# analysis/ and harness/ tooling, and the device CLIs in device-sw/. CI runs this script in
# that image, which is where that code runs.
#
# They were written as standalone scripts run by hand, each exiting non-zero on
# failure, so this runs them rather than introducing a framework they do not use.
# Each runs from its own directory because several resolve paths relative to
# themselves.
#
# Code that ships inside a device image is tested at that image's build time
# instead; docs/ci.md lists both.

set -uo pipefail
cd "$(dirname "$0")" || exit 2

# The CLI tests import their subject out of device-sw/cli with SourceFileLoader, which
# writes a __pycache__ there -- and device-sw/cli is the install set, so nothing
# generated belongs in it.
export PYTHONDONTWRITEBYTECODE=1

TESTS=(
	analysis/test_analysis_modules.py
	mapping/test_mapping.py
	mapping/sim/test_sim.py
	device-sw/tests/test_coord_version.py
	device-sw/tests/test_coord_rtc.py
	device-sw/tests/test_coord_sessions.py
	device-sw/tests/test_coord_fc_log.py
	device-sw/tests/test_coord_fc_params.py
	device-sw/tests/test_coord_fc_mission.py
	device-sw/tests/test_coord_fc_reboot.py
	device-sw/tests/test_quadlet_units.py
	host/ansible/test_notifies.py
	packaging/test_build_ansible.py
	containers/fleet-control/step/test_run_playbook.py
	host/ansible/test_syntax.py
	harness/test_bench_cycle.py
	.github/test_component_paths.py
	harness/test_input_replayer.py
	harness/test_router_stack.py
	harness/test_router_telem.py
)

pass=0
declare -a failed=()

for t in "${TESTS[@]}"; do
	printf '\n=== %s\n' "$t"
	if (cd "$(dirname "$t")" && python3 "$(basename "$t")"); then
		pass=$((pass + 1))
	else
		failed+=("$t")
	fi
done

printf '\n%s\n' "----------------------------------------"
if [[ ${#failed[@]} -eq 0 ]]; then
	printf '%d/%d passed\n' "$pass" "${#TESTS[@]}"
	exit 0
fi
printf '%d/%d passed, %d failed:\n' "$pass" "${#TESTS[@]}" "${#failed[@]}"
printf '  %s\n' "${failed[@]}"
exit 1
