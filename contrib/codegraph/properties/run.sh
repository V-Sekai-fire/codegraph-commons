#!/usr/bin/env bash
# Builds and runs the property tests in `nix develop .#lean`: once on fixed seeds, then the real code once more on a new
# seed, which is printed. Set PROPERTY_SEED to repeat a run.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
build=${BUILD_DIR:-$(mktemp -d)}
[ -n "${BUILD_DIR:-}" ] || trap 'rm -rf "$build"' EXIT

mkdir -p "$build"
cmake -S "$here" -B "$build" -G Ninja >"$build/configure.log" 2>&1 || { cat "$build/configure.log"; exit 1; }
cmake --build "$build" -j "${JOBS:-4}"
PROPERTY_SEED=${PROPERTY_SEED:-20261221} ctest --test-dir "$build" -j "${JOBS:-4}" --output-on-failure

new_seed=$(od -An -N8 -tu8 /dev/urandom | tr -d ' ')
echo "new seed: PROPERTY_SEED=$new_seed"
PROPERTY_SEED=$new_seed ctest --test-dir "$build" -j "${JOBS:-4}" --output-on-failure -E '^planted_'
