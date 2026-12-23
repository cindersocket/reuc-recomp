#!/usr/bin/env bash
# Profile-guided console build, in three steps (docs/spikes/V1-vita-cpu-and-translator.md):
#   pgo.sh generate <cmake options>    builds build-vita-pgo-gen: counts branches; play the recording with it, it leaves ux0:data/umbrella/pgo.stream
#   pgo.sh merge <pgo.stream>          turns that file into .gcda files next to the objects
#   pgo.sh use <cmake options>         builds build-vita-pgo with them. A function changed since the recording is compiled as in the normal build
# The profile fits only the same sources, options and compiler, so it is made locally and never committed.
set -euo pipefail
cd "$(dirname "$0")/../.."
gen=build-vita-pgo-gen use=build-vita-pgo step=${1:-}; shift || true
build() { local dir=$1; shift; cmake -S . -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=Release --toolchain "$PWD/cmake/toolchains/vita.cmake" "$@"; ninja -C "$dir" -j "${CMAKE_BUILD_PARALLEL_LEVEL:-8}"; }
case $step in
  generate) build $gen -DUC_VITA_PGO=generate "$@" ;;
  merge)
    find $gen -name '*.gcda' -delete
    "${VITASDK:-$HOME/vitasdk}/bin/arm-vita-eabi-gcov-tool" merge-stream "$1"
    mkdir -p $use
    find $use -name '*.gcda' -delete
    (cd $gen && find . -name '*.gcda' -print0 | tar --null -cf - -T -) | tar -xf - -C $use
    find $use -name '*.obj' -delete   # ninja does not know that the objects depend on the profile
    echo "$(find $use -name '*.gcda' | wc -l | tr -d ' ') profiled source files" ;;
  use) build $use -DUC_VITA_PGO=use "$@" ;;
  *) sed -n '2,7p' "$0"; exit 1 ;;
esac
