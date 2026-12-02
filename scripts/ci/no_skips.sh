#!/usr/bin/env bash
# The device tests ran without skipping anything (07 §7): in the CI image every program they need
# (socat, mosquitto, …) is installed, so a `SKIP: <reason>` line means a broken image, not a
# machine without hardware. One exception (owner, 2026-12-03): the MIDI loopback needs the
# snd-seq-dummy kernel module ("Midi Through"), which a CI container cannot load.
#
#   no_skips.sh [PRESET]   (default dev; the preset must be built)
set -euo pipefail
cd "$(dirname "$0")/../.."
preset="${1:-dev}"
log="$(mktemp)"
trap 'rm -f "$log"' EXIT
ctest --preset "$preset" -L devices --output-on-failure -V >"$log" 2>&1 || {
  tail -50 "$log"
  exit 1
}
allowed='no Midi Through port'
if grep -E '^[0-9]+: SKIP: |^SKIP: ' "$log" | grep -v -F "$allowed"; then
  echo "error: device tests were skipped (see the SKIP lines above)" >&2
  exit 1
fi
echo "device tests: no skips"
