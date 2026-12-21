# Parked on 2026-12-21

Work stopped here at the owner's request, partway through step 1 below. Nothing was failing.

## What has run

- The stripped FoundationDB, built with `nix build`: `CycleTest` on eight seeds, each run twice with the same end state, and
  a one-process database that took a write and returned it.
- The Lean kernels and the property tests, with every planted defect caught.
- In CI on `main` (`ac7677d`): the Windows cross-build, `fdb-runtime` and `fdb-runtime-asan`.

## What has not

- **The server with the code graph roles has never been linked or run.** Its files pass a syntax check. The first build was
  stopped at about 43 of 288 steps, without errors.
- `CodeGraphGate.toml`, its control, and the levels in `contrib/codegraph/frontier/scaling.py` have never run.
- `kernels.yml` has not run its `properties` job on GitHub.
- `fdbserver-lib` and `fdb-sidecar` were still building on GitHub when work stopped. Read their results before relying on them.
  `fdb-sidecar` may reach its 240-minute limit on a cold cache, which would not mean that the code is wrong.
- `README.md` on `main` still says that nothing has passed. The corrected table is on this branch.

## To resume

Work resumes when the owner asks for it. Start at 1 and do not skip ahead.

1. Build the server, in `nix develop`:
   `fdb-use-upstream && cmake -G Ninja -B build -S . $FDB_CMAKE_FLAGS && nice ninja -C build -j14 fdbserver bin/fdbcli`.
   Fourteen jobs suit 16 threads and 125 GB of memory; one compiler can take more than 4 GB.
2. The manager:

   ```sh
   FS=$PWD/build/bin/fdbserver FC=$PWD/build/bin/fdbcli
   contrib/codegraph/simgate.sh $FS tests/fast/CycleTest.toml 1 2 3 4 5 6 7 8
   contrib/codegraph/simgate.sh $FS fdbserver/workloads/CodeGraphGate.toml 1 2 3 4 5 6 7 8
   contrib/codegraph/simgate.sh $FS fdbserver/workloads/CodeGraphGate-control.toml 1 2 3 4 5 6 7 8   # all 8 must be BAD
   ```

3. One server and one indexer:

   ```sh
   contrib/codegraph/frontier/scaling.py $FS steady
   contrib/codegraph/local-cluster.sh $FS $FC 4 --knob_code_graph_enabled=true -- \
     bash -c 'sleep 20; grep -hoE "Type=\"(CodeGraph|CCStartCodeGraph)[A-Za-z]*\"" $LOGS/*.xml | sort | uniq -c'
   ```

   The traces must show the manager and both workers.
4. Merge what passed to `main` with the README table, and push it once, because CI compiles from scratch.
5. The smallest whole product: Claude Code asks who calls a function in one small Python file, and gets the same answer as
   SpannerCG. First HTTP with a token check, then one file uploaded and parsed, then `codegraph_callers` over MCP.

Later steps, in order: any Python file, a whole repository, every tool, many workers (`frontier/SCALING.md`), many shards and
failures, then the other languages and full resolution. Each starts only after the one before it runs on a real cluster.
