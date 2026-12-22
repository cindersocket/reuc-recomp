#!/usr/bin/env bash
# Builds the PS Vita / Vita TV speed test: build-vita/vita/umbrella-speedtest.vpk. Needs VitaSDK (VITASDK, else ~/vitasdk) and the translated game in generated/
# (made by scripts/macos/build.sh). How to run it: vita/README.md.
set -euo pipefail
cd "$(dirname "$0")/../.."
cmake -S . -B build-vita -G Ninja -DCMAKE_BUILD_TYPE=Release --toolchain "$PWD/cmake/toolchains/vita.cmake" "$@"
ninja -C build-vita -j "${CMAKE_BUILD_PARALLEL_LEVEL:-8}"
ls -l build-vita/vita/umbrella-speedtest.vpk
