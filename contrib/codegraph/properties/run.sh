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

# Both runs at once. Each keeps its own log, printed when it ends.
new_seed=$(od -An -N8 -tu8 /dev/urandom | tr -d ' ')
run() { # SEED LOG [ctest options]
  PROPERTY_SEED=$1 ctest --test-dir "$build" -j "${JOBS:-4}" --output-on-failure --output-log "$2" "${@:3}" >/dev/null
}
fixed=0 fresh=0
run "$new_seed" "$build/new-seed.log" -E '^planted_' &
run "${PROPERTY_SEED:-20261221}" "$build/fixed-seed.log" || fixed=$?
wait $! || fresh=$?
cat "$build/fixed-seed.log"
echo "new seed: PROPERTY_SEED=$new_seed"
cat "$build/new-seed.log"
exit $((fixed | fresh))
