#!/usr/bin/env bash
# check_sccache.sh -- in the dev shell, sccache is online and coherent: it serves cached objects, and each one is
# byte for byte what the compiler would write now. Run it from the repository root:
#   nix develop --command bash .github/scripts/check_sccache.sh
# Exit: 0 OK, 1 offline or not caching, 2 misconfigured, 3 a stale object.
set -uo pipefail

fail() { # code, detail
	echo "FAIL  sccache: $2"
	exit "$1"
}

sccache="$(command -v sccache)" || fail 2 "not on PATH; run this inside 'nix develop'"
compiler="$(command -v g++)" || fail 2 "no g++ on PATH"

# Online: the server answers. --start-server fails when one already runs, which is fine.
timeout 20 "$sccache" --start-server >/dev/null 2>&1
stats="$(timeout 20 "$sccache" --show-stats 2>&1)" || fail 1 "the server does not answer: $(tail -1 <<<"$stats")"
if grep -q '^Version (server)' <<<"$stats"; then
	fail 2 "client and server versions differ; run 'sccache --stop-server' when no build is running"
fi

# The build tree, when there is one, compiles through this sccache and no other cache.
if [ -f build/build.ninja ]; then
	launchers="$(sed -n 's/^ *LAUNCHER = *//p' build/build.ninja | sed 's/ *$//' | sort -u)"
	[ "$launchers" = "$sccache" ] || fail 2 "build/ compiles through '${launchers:-nothing}', want $sccache; configure it again"
fi

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/bin" "$work/first" "$work/second"
# A compiler that logs each real compile, so a cache hit is a call that logs nothing. Its path is new on every run,
# which makes it a compiler the cache has never seen: every case starts with a miss.
cat >"$work/bin/g++" <<SCRIPT
#!$BASH
case " \$* " in *" -E "*) ;; *) echo compile >>"$work/compiles" ;; esac
exec "$compiler" "\$@"
SCRIPT
chmod +x "$work/bin/g++"
cat >"$work/unit.cpp" <<'SOURCE'
#include "value.h"
#include <cstring>
int copyAndReport(char* destination, const char* source) {
	char buffer[32];
	strcpy(buffer, source);
	strcpy(destination, buffer);
	return VALUE;
}
SOURCE
cd "$work" || exit 2

passed=0
check() { # label, extra compiler arguments
	local label="$1" before after round
	shift
	local arguments=(-O2 "$@" -Ifirst -Isecond -c unit.cpp -o)
	"$compiler" "${arguments[@]}" fresh.o || fail 2 "$label: the compiler failed"
	# If the change does not alter the object, comparing objects cannot catch a stale one.
	if [ -f previous.o ] && cmp -s fresh.o previous.o; then
		fail 2 "$label: the change did not alter the object, so this case proves nothing"
	fi
	for round in first second; do
		before="$(wc -l <compiles)"
		"$sccache" "$work/bin/g++" "${arguments[@]}" unit.o 2>sccache.err || fail 1 "$label: $(tail -1 sccache.err)"
		after="$(wc -l <compiles)"
		cmp -s unit.o fresh.o || fail 3 "$label: sccache returned a stale object"
	done
	[ "$before" = "$after" ] || fail 1 "$label: the same compile ran twice, so nothing was cached"
	cp fresh.o previous.o
	passed=$((passed + 1))
}

: >compiles
echo '#define VALUE 1' >second/value.h
check "first compile"
echo '#define VALUE 2' >second/value.h
touch -r unit.cpp second/value.h
check "header edited, same size and an old time"
echo '#define VALUE 3' >first/value.h
check "new header that shadows the old one"
rm first/value.h
check "shadowing header removed"
check "compiler argument" -falign-functions=64
# The Nix compiler wrapper adds flags from the environment, which the compiler's arguments do not show. These
# leave the preprocessed source alone, so only the cache key can tell them apart.
NIX_CFLAGS_COMPILE="${NIX_CFLAGS_COMPILE-} -falign-functions=128" \
	check "NIX_CFLAGS_COMPILE"
NIX_HARDENING_ENABLE="" check "NIX_HARDENING_ENABLE"
echo "OK    sccache: online, $passed of $passed cached objects match a fresh compile"
