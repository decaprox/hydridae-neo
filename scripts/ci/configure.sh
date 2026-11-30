#!/usr/bin/env bash
# Configures a CMake preset and fails if Qt was wanted but not found.
#
#   configure.sh PRESET
#
# HyFeatures.cmake only warns when HY_QT=ON finds no Qt, so that a machine without Qt can still
# configure `dev`. A CI image without Qt would then build and pass with every Qt module missing;
# this turns that warning into a failure. HY_CI_ALLOW_NO_QT=1 lifts it (the aarch64 cross build
# has no aarch64 Qt: it builds the Qt-free modules only).
set -euo pipefail

preset="${1:?usage: configure.sh PRESET}"
log="$(mktemp)"
trap 'rm -f "$log"' EXIT

cmake --preset "$preset" | tee "$log"

if grep -q 'HY_QT: ON (active: OFF)' "$log" && [ "${HY_CI_ALLOW_NO_QT:-0}" != 1 ]; then
  echo "configure.sh: preset '$preset' wants Qt >= 6.8 but CMake did not find it:" \
       "the CI image is incomplete (scripts/ci/install-deps.sh)." >&2
  exit 1
fi
