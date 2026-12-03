#!/usr/bin/env bash
# Installs what a CI job needs on a Debian image (01-architecture §9).
#
#   install-deps.sh PROFILE
#
# Profiles (each includes the one before it, except `cross`):
#   base   git, make, python3                      qt-modules, docs index, vendored-file hashes
#   core   base + compiler, cmake, ninja           core-only: no Qt, no device libraries
#   build  core + Qt 6, Python 3.14, OpenCV, device libraries of 01 §5
#   tidy   build + clang-format, clang-tidy        format-tidy
#   cross  core + aarch64 cross compiler           aarch64 on pull requests (no run)
#   all    tidy + cross                            the CI image (scripts/ci/Dockerfile)
#
# On the plain `debian:forky-slim` image this installs the packages (about a minute for `build`).
# On the prebuilt image everything is present already and the script returns at once, so a job
# does not change when the image does. Needs root (Bitbucket build containers run as root).
set -euo pipefail

profile="${1:-}"

base=(ca-certificates git make python3)
core=("${base[@]}" g++ cmake ninja-build pkgconf)
# Qt >= 6.8 (HyFeatures.cmake): Core/Gui/Widgets/Network/Test are in qt6-base-dev; the others are
# the whitelisted LGPL modules of 01 §4. The offscreen platform plugin comes with libqt6gui6.
qt=(qt6-base-dev qt6-websockets-dev qt6-serialport-dev qt6-connectivity-dev)
# One package per pkg-config name probed by hy_feature() in cmake/HyFeatures.cmake.
libs=(python3-dev pybind11-dev python3-numpy python3-jedi libopencv-dev libturbojpeg0-dev libpng-dev librtmidi-dev libmosquitto-dev
      libmodbus-dev libgpiod-dev socat)
build=("${core[@]}" "${qt[@]}" "${libs[@]}")
tidy=("${build[@]}" clang-format clang-tidy)
cross=("${core[@]}" g++-aarch64-linux-gnu)

case "$profile" in
  base)  packages=("${base[@]}") ;;
  core)  packages=("${core[@]}") ;;
  build) packages=("${build[@]}") ;;
  tidy)  packages=("${tidy[@]}") ;;
  cross) packages=("${cross[@]}") ;;
  all)   packages=("${tidy[@]}" g++-aarch64-linux-gnu) ;;
  *)
    echo "usage: $0 base|core|build|tidy|cross|all" >&2
    exit 2
    ;;
esac

missing=()
for p in "${packages[@]}"; do
  dpkg -s "$p" >/dev/null 2>&1 || missing+=("$p")
done

if [ "${#missing[@]}" -eq 0 ]; then
  echo "install-deps: profile '$profile': all ${#packages[@]} packages present"
  exit 0
fi

if [ "$(id -u)" -ne 0 ]; then
  echo "install-deps: profile '$profile' needs ${missing[*]}; run as root to install" >&2
  exit 1
fi

export DEBIAN_FRONTEND=noninteractive
echo "install-deps: profile '$profile': installing ${missing[*]}"
apt-get update -qq
apt-get install -y -qq --no-install-recommends "${missing[@]}"
