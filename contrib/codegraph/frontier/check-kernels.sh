#!/usr/bin/env bash
# Checks the CodeGraph kernels: the proofs build on the standard axioms, the committed C is what they print, and the
# compiled C passes every level. Run it in `nix develop .#lean`.
set -euo pipefail

role=$(cd "$(dirname "$0")/../../../fdbserver/codegraph" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/printed/include/fdbserver/codegraph" "$work/levels"

cd "$role/lean"
lake build
lake env lean --run Export.lean "$work/printed" &
export_pid=$!
lake env lean --run Axioms.lean &
axioms_pid=$!
lake env lean --run Vectors.lean "$work/levels" &
vectors_pid=$!
wait "$export_pid"
wait "$axioms_pid"
wait "$vectors_pid"

# Both directions, so that a kernel removed from the specifications does not leave its C behind.
(cd "$work/printed" && find . -name '*_gen.[ch]' | sort) >"$work/printed.txt"
(cd "$role" && find . -name '*_gen.[ch]' -not -path './lean/*' | sort) >"$work/committed.txt"
diff "$work/committed.txt" "$work/printed.txt"
while read -r file; do
	diff "$role/$file" "$work/printed/$file"
done <"$work/printed.txt"
echo "the committed C matches the specifications"

"$(dirname "$role")/../contrib/codegraph/frontier/kernels.py" "$work/levels"
