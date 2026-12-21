#!/usr/bin/env bash
# Runs a command against a new database on this machine, then stops it:
#
#   local-cluster.sh FDBSERVER FDBCLI PROCESSES [--knob_NAME=VALUE...] -- COMMAND...
#
# Every process listens on 127.0.0.1 only. COMMAND gets FDB_CLUSTER_FILE, and LOGS, the folder of the trace files. Set
# KEEP to a folder to keep the logs. Fails if the database does not become available within two minutes.
set -euo pipefail

server=$1 cli=$2 processes=$3
shift 3
knobs=()
while [ "$1" != -- ]; do
  knobs+=("$1")
  shift
done
shift

work=$(mktemp -d)
pids=()
stop() {
  [ ${#pids[@]} -eq 0 ] || kill "${pids[@]}" 2>/dev/null || true
  wait 2>/dev/null || true
  [ -z "${KEEP:-}" ] || cp -r "$work/logs" "$KEEP/"
  rm -rf "$work"
}
trap stop EXIT

# A run of ports that nothing listens on.
base=$((20000 + RANDOM % 20000))
while ss -ltnH | awk '{print $4}' | grep -qE ":($(seq -s'|' "$base" $((base + processes - 1))))\$"; do
  base=$((base + processes))
done
export FDB_CLUSTER_FILE=$work/fdb.cluster LOGS=$work/logs
echo "local:local@127.0.0.1:$base" >"$FDB_CLUSTER_FILE"
mkdir "$LOGS"
for i in $(seq 0 $((processes - 1))); do
  # Each process counts as a machine of its own, so that it does not share memory with other servers here.
  id=$(printf '%032x' $((base + i)))
  mkdir "$work/data$i"
  "$server" -p "127.0.0.1:$((base + i))" -C "$FDB_CLUSTER_FILE" -d "$work/data$i" -L "$LOGS" -i "$id" "${knobs[@]}" \
    >"$LOGS/process$i.out" 2>&1 &
  pids+=($!)
done

timeout 60 "$cli" -C "$FDB_CLUSTER_FILE" --exec 'configure new single memory' >&2
for _ in $(seq 60); do
  # The wording has ", but has issues" until the database has settled.
  if [[ "$(timeout 30 "$cli" -C "$FDB_CLUSTER_FILE" --exec 'status minimal')" == *"The database is available."* ]]; then
    "$@"
    exit
  fi
  sleep 2
done
timeout 60 "$cli" -C "$FDB_CLUSTER_FILE" --exec 'status details' >&2 || true
exit 1
