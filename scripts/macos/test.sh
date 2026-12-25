#!/usr/bin/env bash
# Builds and runs the tests on macOS (after scripts/macos/build.sh, which makes build-macos). Extra arguments go to ctest: scripts/macos/test.sh -R netplay
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/scripts/macos/localenv.sh"
BUILD="$ROOT/build-macos"
[[ -f "$BUILD/CMakeCache.txt" ]] || { echo "Run scripts/macos/build.sh first." >&2; exit 1; }
cmake --build "$BUILD" --target all
exec ctest --test-dir "$BUILD" -j "$(sysctl -n hw.ncpu)" --timeout 300 --output-on-failure "$@"
