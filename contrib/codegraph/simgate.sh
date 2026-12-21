#!/usr/bin/env bash
# simgate.sh FDBSERVER TOML SEED... -- runs each seed twice with buggify, several at once; needs equal Unseed values.
set -uo pipefail
server=$1 toml=$(realpath "$2"); shift 2
out=$(mktemp -d "${TMPDIR:-/tmp}/simgate.XXXX")
for seed in "$@"; do for r in a b; do echo "$seed $r"; done; done |
 xargs -P "${JOBS:-4}" -L1 bash -c 'd='"$out"'/$0$1; mkdir -p $d; cd $d; timeout 900 '"$server"' -r simulation -f '"$toml"' -s $0 -b on >out.log 2>&1; echo $? >code'
bad=0
for seed in "$@"; do
 ca=$(cat $out/${seed}a/code) cb=$(cat $out/${seed}b/code)
 ua=$(grep -oE 'Unseed: [0-9]+' $out/${seed}a/out.log | tail -1) ub=$(grep -oE 'Unseed: [0-9]+' $out/${seed}b/out.log | tail -1)
 t=$(grep -oE '[0-9]+ tests passed; [0-9]+ tests failed' $out/${seed}a/out.log | tail -1)
 v=ok; [ "$ca$cb" = 00 ] && [ -n "$ua" ] && [ "$ua" = "$ub" ] && grep -q ' 0 tests failed' $out/${seed}a/out.log || { v=BAD; bad=1; }
 echo "$v seed $seed exit $ca/$cb  $ua | $ub  $t"
done
echo "logs $out"; exit $bad
