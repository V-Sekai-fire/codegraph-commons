# Where the work stands, and what comes next

**Parked again on 2026-12-21 at the owner's request, who does not want to spend effort on it now.** Work resumes when the
owner asks. Nothing was failing.

It stopped at the first part of "Next" below, HTTP with a token check. The branch `dev/code-graph-http` holds a request
parser, the token rule and their property tests. **None of it has been compiled or run**, and the planted build
`http_takes_malformed` passes too many arguments to `planted_test`. The listener, its knobs and its role code are not
written. Start by running `contrib/codegraph/properties/run.sh` there.

## What has run

- The stripped FoundationDB: `CycleTest` on eight seeds, each run twice with the same end state, and a one-process
  database that took a write and returned it.
- The server with the code graph roles, built in the dev shell. `CodeGraphGate` passes on eight seeds, each run twice,
  and its control fails on all eight because no writer appears.
- One server and one indexer: the `steady` level on eight seeds, each run twice, with its control caught on all eight.
  On a real cluster of four processes the traces show the manager and both workers.
- The Lean kernels and the property tests, with every planted defect caught.
- In CI on `main` (`ac7677d`): the Windows cross-build, `fdb-runtime` and `fdb-runtime-asan`.

## What has not

- The server with the roles has only been built in the dev shell. The final determinism gate runs on the `nix build`
  binary.
- The levels that grow, shrink and lose workers. Workers start and report, but parse nothing and answer no real
  question.
- `fdbserver-lib` and `fdb-sidecar` in CI. `fdb-sidecar` may reach its 240-minute limit on a cold cache, which would
  not mean that the code is wrong.

## To run the gates again

In `nix develop`, with `FS` and `FC` set to `build/bin/fdbserver` and `build/bin/fdbcli`:

```sh
fdb-use-upstream && cmake -G Ninja -B build -S . $FDB_CMAKE_FLAGS && nice ninja -C build -j14 fdbserver bin/fdbcli
contrib/codegraph/simgate.sh $FS fdbserver/workloads/CodeGraphGate.toml 1 2 3 4 5 6 7 8
contrib/codegraph/simgate.sh $FS fdbserver/workloads/CodeGraphGate-control.toml 1 2 3 4 5 6 7 8   # all 8 must be BAD
contrib/codegraph/frontier/scaling.py $FS steady
contrib/codegraph/local-cluster.sh $FS $FC 4 --knob_code_graph_enabled=true -- \
  bash -c 'sleep 20; grep -hoE "Type=\"(CodeGraph|CCStartCodeGraph)[A-Za-z]*\"" $LOGS/*.xml | sort | uniq -c'
```

Fourteen jobs suit 16 threads and 125 GB of memory; one compiler can take more than 4 GB. The build took 41 minutes
from a partly built tree.

## Next

1. The smallest whole product: Claude Code asks who calls a function in one small Python file, and gets the same
   answer as SpannerCG. First HTTP with a token check, then one file uploaded and parsed, then `codegraph_callers`
   over MCP.

Later steps, in order: any Python file, a whole repository, every tool, many workers (`frontier/SCALING.md`), many
shards and failures, then the other languages and full resolution. Each starts only after the one before it runs on a
real cluster.
