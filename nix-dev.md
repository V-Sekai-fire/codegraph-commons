# Nix dev loop (fast `fdbserver` iteration)

This fork builds `fdbserver`/`libfdb_c` from scratch (~702 TUs, ~40 min cold). The hermetic
`nix build` uses `src = self`, so **any** repo change (a branch, a rebase, an edit) rehashes the
derivation and recompiles everything. For day-to-day iteration use the `nix develop` shell, which
keeps a persistent incremental build tree and recompiles only the TUs you touched.

## The loop

```sh
nix develop            # same toolchain + inputs as the hermetic build

# once per checkout — merge Apple's tree in, then configure into a persistent, gitignored build/ dir:
fdb-use-upstream
cmake -G Ninja -B build -S . $FDB_CMAKE_FLAGS

# after every edit — rebuilds only changed TUs (seconds, not 40 min):
ninja -C build fdbserver
ninja -C build lib/libfdb_c.so   # the client lib instead
```

`build/` persists across shells, branches and rebases, so a rebuild touches only the changed
translation units plus the final link. `build/` and `result*` are gitignored.

## The checkout is the overlay

The repository carries only its own files and the few upstream files it modifies; Apple's tree at the
pinned release is fetched by `flake.nix` (`upstreamFdbSource`) and laid under them at build time. So `flow/`, `fdbrpc/`, `fdbclient/`, fdbserver's core subsystems and `tests/` are absent from a
fresh clone, and `cmake -S .` has nothing to add until they are there.

`fdb-use-upstream` builds `.#fdb-source` — that same combined tree, as a store path — and merges it
into the checkout with `cp -rn`, which never overwrites a file that is already there. The overlay's
copies therefore win, and the merge leaves no diff in the tracked files. The paths it brings in are
untracked, and it lists them in `.git/info/exclude` rather than in the tracked `.gitignore`, so
`git status` stays clean. Re-run it after switching branches: the merge follows the tree, and a branch
that changes an upstream file changes what the merge lays down.

`fdb-use-upstream` and `fdb-use-local-deps` are functions of the interactive shell. A script has to load them first:

```sh
nix develop --command bash -c 'eval "$shellHook"; fdb-use-upstream && ninja -C build fdbserver'
```

## Adding a file

`fdb-use-upstream` makes git ignore the directories it brings in, and a flake build sees only files git knows. So a
new file under `fdbserver/`, or a copy of an Apple file you want to change, is left out without a warning until you
add it by force:

```sh
git add -f fdbserver/codegraph/NewFile.cpp
```

## The compiler cache

The shell compiles through sccache with its two unsafe defaults corrected, so a cached object is always the one the
compiler would write now (`sccacheCoherent` in `flake.nix`). To check that it is online and correct:

```sh
nix develop --command bash .github/scripts/check_sccache.sh
```

If you configured `build/` before the shell's sccache changed, the check says so: configure it again.

## Why the shell matches the hermetic build

`nix develop` pulls the derivation's exact inputs via `inputsFrom = [ fdb ]`: the gcc-16 stdenv,
`cmake`/`ninja`/`pkg-config`/`git`/`which`/`dotnet-sdk_9`/the jinja2 python, and
`openssl`/`lz4`/`zlib`/`jemalloc` with their `NIX_CFLAGS_COMPILE`. That last part matters — a bare
`ninja` outside the shell fails on `openssl/evp.h: No such file`, because the nix gcc-wrapper ignores
`/usr/include` and only the shell's `NIX_CFLAGS_COMPILE` carries the `-I` for the build inputs.

The configure flags come from `$FDB_CMAKE_FLAGS`, which is the **same** `fdbCmakeFlags` list the
derivation configures with (shared in `flake.nix`). It is a `Release` build with **no**
`-ffast-math` / `-ffp-contract=fast`, so a shell-built binary is functionally equivalent to the gate
binary and simulation determinism holds.

## Dependency sources (boost / fmt / msgpack / toml11)

The hermetic build pins these four and rewrites the cmake URLs to local store tarballs (no network in
the sandbox). The dev shell exposes the same pins as `$BOOST_TARBALL`, `$FMT_TARBALL`,
`$MSGPACK_TARBALL`, `$TOML11_TARBALL`.

- Default: the first `cmake` configure fetches them over the network — the exact same versions, from
  the same URLs the cmake files already hardcode.
- Offline / store-backed: run `fdb-use-local-deps` (a function the shell defines) **before**
  configuring; it rewrites the four cmake URLs to the `$*_TARBALL` store paths, mirroring the
  derivation's `postPatch`. To undo it, delete those four files
  and run `fdb-use-upstream` again.

## The other shells

| Shell | What it is for |
|---|---|
| `nix develop` | the fdbserver and libfdb_c loop above |
| `nix develop .#format` | `prek run --all-files`, with the clang-format 19 `format.yml` uses |
| `nix develop .#tidy` | clang-tidy 21 over the compile database `tidy.yml` builds |

## Dev shell vs. the gate — keep them separate

| | Use | Command |
|---|---|---|
| **Dev shell** | fast iteration, incremental | `nix develop` → `ninja -C build fdbserver` |
| **Hermetic gate** | the BUGGIFY determinism gate, reproducibility | `nix build .#fdbserver` |

The dev-shell binary is for iterating. The final BUGGIFY determinism gate (and any reproducibility
claim) **always** runs the hermetic `nix build .#fdbserver` — sandboxed, pinned deps, no host
leakage. The two share flags, so a green dev build is a good predictor of a green gate build, but the
gate is the source of truth.
