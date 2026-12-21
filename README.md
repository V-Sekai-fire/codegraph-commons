# codegraph-commons

A FoundationDB 8.0 server with a code graph built in. Coding agents ask it who calls a function, what a change
would affect, and where a symbol lives, and one shared database answers for every repository a team works on.

The code graph is a port of [SpannerCG](https://github.com/cloudspannerecosystem/spannercg) that runs as roles inside
`fdbserver` and stores its graph in FoundationDB instead of Spanner.

## Status

**This is early work: the code graph roles start and are kept running, but they do not read code or answer questions
yet.**

| Part | State |
|---|---|
| FoundationDB 8.0.1 built from source with Nix: `fdbserver`, `fdbcli`, `libfdb_c` | Works on x86_64 Linux. `CycleTest` passes on eight seeds, each run twice with the same end state, and a one-process database takes and returns a write |
| The Flow runtime and `fdbserver` as C++ libraries for programs built elsewhere | The runtime works: CI builds a program against it and runs it. `fdbserver` as a library is not yet confirmed here |
| RPM install labels for SELinux, so `backup_agent` can reach the cluster | Included |
| Code graph roles: a manager that recruits servers and indexers as load grows, with MCP over HTTP | The manager starts one server and one indexer, and hands over when it is stopped. This passes in simulation on eight seeds, each run twice, and starts on a real four-process cluster. Growing, shrinking and recovering from lost workers are written but not yet tested. No parsing and no MCP yet. Off by default: `--knob_code_graph_enabled=true` |
| Other languages, then framework resolution and cross-repository links | Planned |
| Windows binaries | The toolchain is wired, but FoundationDB itself does not compile with it |

## Build

You need [Nix](https://nixos.org/download/) with flakes enabled.

```sh
nix build .#fdbserver   # result/bin/fdbserver and result/bin/fdbcli
nix build .#libfdb_c    # result/lib/libfdb_c.so
```

The first build compiles FoundationDB from source and takes a long time. `packaging/nix-docker` builds the same
outputs inside Docker.

To work on the code, use the dev shell. It has the same compiler and libraries, and rebuilds only what you changed:

```sh
nix develop
fdb-use-upstream                                # once: merges Apple's tree into the checkout
cmake -G Ninja -B build -S . $FDB_CMAKE_FLAGS   # once
ninja -C build fdbserver                        # after each edit
```

`nix-dev.md` has the details and the other shells.

## How the repository is laid out

This is an overlay, not a copy of FoundationDB. `flake.nix` fetches Apple's 8.0.1 release and lays the files here
over it, so everything you see is either new or a deliberate change to an upstream file.

## License

Apache License 2.0, the same as FoundationDB. See [LICENSE](LICENSE). FoundationDB is copyright Apple Inc. and the
FoundationDB project authors. This project is not affiliated with Apple or Google.
