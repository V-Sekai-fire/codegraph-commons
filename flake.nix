{
  # Built from source, not an overrideAttrs of nixpkgs' foundationdb: nixpkgs has no foundationdb_8, and
  # 8.0 dropped the mono actor compiler (Flow actors are C++20 coroutines), so this is a plain gcc-16
  # derivation. A one-line description is what `nix flake show` and FlakeHub display.
  description = "FoundationDB 8.0 built from source with a code graph role: fdbserver, fdbcli, the libfdb_c client, and the Flow runtime and fdbserver as reusable C++ libraries";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};

      # 8.0's cmake fetches these three over the network (CompileBoost ExternalProject, GetFmt
      # FetchContent, GetMsgpack ExternalProject). A sandboxed build has no network, so each is pinned
      # as a fixed-output source and the cmake URL is rewritten to a local file:// path in postPatch.
      # boost is exactly nixpkgs' already-fetched boost_1_89_0 tarball (1.89.0 matches 8.0's pin).
      boostTar = pkgs.boost189.src;
      fmtTar = pkgs.fetchurl {
        url = "https://github.com/fmtlib/fmt/archive/11.1.4.tar.gz";
        hash = "sha256-rDZre0wunw3eY6WbP+te5Ztnl0sU7l3J6orXiqLB7h4=";
      };
      msgpackTar = pkgs.fetchurl {
        url = "https://github.com/msgpack/msgpack-c/releases/download/cpp-3.3.0/msgpack-3.3.0.tar.gz";
        hash = "sha256-bhFNEqXduMsR9mn4PzIkbkhKit3QzpPydJlvGUHB8Hs=";
      };
      # toml11 3.8.1 EXACT — nixpkgs' toml11 isn't that version, so 8.0's FDBComponents.cmake falls
      # back to a FetchContent download; pin it (sha256 is the cmake's own URL_HASH).
      toml11Tar = pkgs.fetchurl {
        url = "https://github.com/ToruNiina/toml11/archive/v3.8.1.tar.gz";
        sha256 = "6a3d20080ecca5ea42102c078d3415bef80920f6c4ea2258e87572876af77849";
      };
      # RocksDB for the ssd-rocksdb-v1 storage engine (fdbserver only; memory/ssd are blocklisted for the
      # gate). WITH_ROCKSDB's ExternalProject fetches this at build time from GitHub; the build sandbox has no
      # network, so the pinned v11.1.2 tarball (version + sha from cmake/RocksDBVersion.cmake) is vendored here
      # and the download URL rewritten to it, the same tactic the boost/fmt/msgpack pins use.
      rocksdbTar = pkgs.fetchurl {
        url = "https://github.com/facebook/rocksdb/archive/refs/tags/v11.1.2.tar.gz";
        sha256 = "3aba946031d27734eeea68ced7dd6f46629ba23a7b49945eb29aea68d1595311";
      };

      # Shared by the hermetic derivation AND the `nix develop` shell so a shell-driven build
      # configures with byte-identical flags — same Release build, no -ffast-math/-ffp-contract=fast —
      # keeping a dev-built fdbserver determinism-equivalent to the `nix build` gate binary.
      fdbCmakeFlags = [
        "-DCMAKE_BUILD_TYPE=Release"
        "-DWITH_ROCKSDB=OFF" # avoids the rocksdb 11.1.2 ExternalProject; unused by libfdb_c
        "-DWITH_SWIFT=OFF"
        "-DBUILD_TESTING=OFF"
        "-DWITH_PYTHON_BINDING=OFF"
        "-DWITH_JAVA_BINDING=OFF"
        "-DWITH_GO_BINDING=OFF"
        "-DWITH_RUBY_BINDING=OFF"
        "-DWITH_TLS=ON"
        # nixpkgs splits openssl (dev=headers, out=libs); FindOpenSSL finds the version but not
        # libcrypto, so point it at both outputs explicitly.
        "-DOPENSSL_ROOT_DIR=${pkgs.openssl.dev}"
        "-DOPENSSL_INCLUDE_DIR=${pkgs.openssl.dev}/include"
        "-DOPENSSL_CRYPTO_LIBRARY=${pkgs.lib.getLib pkgs.openssl}/lib/libcrypto.so"
        "-DOPENSSL_SSL_LIBRARY=${pkgs.lib.getLib pkgs.openssl}/lib/libssl.so"
        "-Ddotnet_EXECUTABLE=${pkgs.dotnet-sdk_9}/bin/dotnet"
        # the bench/ dirs call find_package(benchmark); point it at nixpkgs gbenchmark so configure
        # doesn't git-clone google/benchmark (no network in the sandbox). The bench targets aren't in
        # libfdb_c's dep graph, so they configure but never build.
        "-Dbenchmark_ROOT=${pkgs.gbenchmark}"
      ];

      # Files no build step reads stay out of src, so CI-, flake- and docs-only changes keep every
      # derivation hash (and so its binary-cache entry). packaging/fdb-runtime and packaging/fdbserver-lib
      # reach only the derivations that name them.
      fdbFileset = pkgs.lib.fileset.difference ./. (
        pkgs.lib.fileset.unions (map pkgs.lib.fileset.maybeMissing [
          ./.github
          ./flake.nix
          ./flake.lock
          ./design
          ./AGENTS.md
          ./nix-dev.md
          ./README.md
          ./LICENSE
          # The Nix-in-Docker build driver reads no source at build time (it clones the
          # tree inside the container and calls `nix build`), so keep it out of src to
          # hold every derivation hash — and so its Cachix entry — steady.
          ./packaging/nix-docker
          ./packaging/windows
          ./packaging/fdb-runtime
          ./packaging/fdbserver-lib
          # The generated C is source; the proofs and the parity tools are not.
          ./fdbserver/codegraph/lean
          ./contrib/codegraph
        ])
      );
      # Apple's tree at 8.0.1, the release this fork is based on and the base of every source below.
      # This repository carries only the overlay: files identical to upstream are fetched rather than
      # committed, so moving to a newer upstream release is a hash change here.
      upstreamFdbSource = pkgs.fetchgit {
        url = "https://github.com/apple/foundationdb.git";
        rev = "9aaa93799b2b897c518ce6ffc91d8ed129c9a6d4"; # the 8.0.1 tag
        hash = "sha256-3Kifr9kslQ3XGiVOBZIm1KAGvQ3Tej9bUsv6Yz6pmtM=";
      };

      # The overlay laid over that tree: this repository's files. Where it carries an upstream file, the
      # copy here takes upstream's place.
      overlaySource = pkgs.lib.fileset.toSource {
        root = ./.;
        fileset = fdbFileset;
      };

      mkFdbSource = overlay:
        pkgs.runCommand "fdb-source" { } ''
          cp -a ${upstreamFdbSource} "$out"
          chmod -R u+w "$out"
          cp -a ${overlay}/. "$out"/
          chmod -R u+w "$out"
        '';

      fdbSource = mkFdbSource overlaySource;

      # The default nixos-unstable stdenv is already gcc 16.2.0, which has the -fcoroutines FindCoroutines
      # needs (clang 21 dropped the flag); no stdenv override required.
      # .#libfdb_c, and the base every other output overrides.
      fdb = pkgs.stdenv.mkDerivation {
        pname = "foundationdb-codegraph";
        version = "8.0.1";
        src = fdbSource;

        nativeBuildInputs = with pkgs; [
          cmake
          ninja
          pkg-config
          git # FDB stamps the build version via git at configure (required find_package(Git))
          which # boost's bootstrap.sh calls `which` to locate the compiler when building b2
          dotnet-sdk_9 # vexillographer (net9.0; its .csproj has no PackageReference, so dotnet builds offline)
          # jinja2/markupsafe: FDB's code generation. build/wheel/setuptools: so bindings/python's
          # `python -m build --version` probe succeeds and configure skips its network venv+pip path
          # (the wheel target itself is never built — only lib/libfdb_c.so is).
          (python3.withPackages (ps: [ ps.jinja2 ps.markupsafe ps.build ps.wheel ps.setuptools ]))
        ];
        # No boost/fmt/msgpack here on purpose: letting find_package fail routes each to the patched
        # local-tarball fetch, so versions match 8.0's exact pins (boost 1.89.0 / fmt 11.1.4 / msgpack 3.3.0).
        buildInputs = with pkgs; [ openssl lz4 zlib jemalloc ];

        # dotnet, offline + writable home (vexillographer runs during the build)
        DOTNET_CLI_TELEMETRY_OPTOUT = "1";
        DOTNET_NOLOGO = "1";
        DOTNET_SKIP_FIRST_TIME_EXPERIENCE = "1";

        postPatch = ''
          substituteInPlace cmake/CompileBoost.cmake \
            --replace-fail 'https://archives.boost.io/release/1.89.0/source/boost_1_89_0.tar.bz2' 'file://${boostTar}'
          substituteInPlace cmake/GetFmt.cmake \
            --replace-fail 'https://github.com/fmtlib/fmt/archive/11.1.4.tar.gz' 'file://${fmtTar}'
          substituteInPlace cmake/GetMsgpack.cmake \
            --replace-fail 'https://github.com/msgpack/msgpack-c/releases/download/cpp-3.3.0/msgpack-3.3.0.tar.gz' 'file://${msgpackTar}'
          substituteInPlace cmake/FDBComponents.cmake \
            --replace-fail 'https://github.com/ToruNiina/toml11/archive/v3.8.1.tar.gz' 'file://${toml11Tar}'
          # FDBComponents sets WITH_DOCUMENTATION ON unconditionally (plain set(), overrides -D), and its
          # CMake does a sphinx venv + pip install (network). Gate the subdir out; docs aren't built here.
          substituteInPlace CMakeLists.txt \
            --replace-fail 'if(WITH_DOCUMENTATION)' 'if(FALSE)'
          # boost's bootstrap calls ./tools/build/src/engine/build.sh, whose shebang is
          # `#!/usr/bin/env sh`; the nix sandbox has no /usr/bin/env, so the kernel reports "not found".
          # Add an ExternalProject PATCH_COMMAND that rewrites the extracted scripts' shebangs to /bin/sh.
          substituteInPlace cmake/CompileBoost.cmake \
            --replace-fail 'URL_HASH           ''${BOOST_SRC_SHA}' 'URL_HASH           ''${BOOST_SRC_SHA}
      PATCH_COMMAND      find . -name "*.sh" -exec sed -i "1s|/usr/bin/env sh|/bin/sh|" {} +'
        '';

        preConfigure = ''
          export HOME="$TMPDIR/home"; mkdir -p "$HOME"
          export DOTNET_CLI_HOME="$HOME"
        '';

        cmakeFlags = fdbCmakeFlags;

        # Client library first: the dependency the cube-sandbox / VR-client session links.
        ninjaFlags = [ "lib/libfdb_c.so" ];

        installPhase = ''
          runHook preInstall
          mkdir -p "$out/lib" "$out/include"
          cp lib/libfdb_c.so "$out/lib/"
          cp "$src/bindings/c/foundationdb/fdb_c.h" "$out/include/" 2>/dev/null || true
          cp fdbclient/include/fdbclient/fdb_c_options.g.h "$out/include/" 2>/dev/null || true
          # <foundationdb/fdb_c.h> with the headers it includes, for consumers that use that spelling.
          mkdir -p "$out/include/foundationdb"
          cp "$src/bindings/c/foundationdb/fdb_c.h" "$src/bindings/c/foundationdb/fdb_c_types.h" "$out/include/foundationdb/"
          cp bindings/c/foundationdb/fdb_c_options.g.h bindings/c/foundationdb/fdb_c_apiversion.g.h "$out/include/foundationdb/"
          runHook postInstall
        '';

        dontStrip = false;
      };

      # fdbserver alone, the base of .#fdbserver-lib.
      fdbserverDrv = fdb.overrideAttrs (old: {
        pname = "foundationdb-codegraph-fdbserver";
        ninjaFlags = [ "fdbserver" ];
      });

      # The server and CLI from one compile of the tree: they share flow, fdbrpc and fdbclient, so two
      # derivations would compile those ~1000 translation units twice.
      fdbToolsDrv = fdb.overrideAttrs (old: {
        pname = "foundationdb-codegraph-fdbtools";
        ninjaFlags = [ "fdbserver" "fdbcli" ];
        # Unlike libfdb_c, this server carries the RocksDB engine. FindRocksDB sees no system copy — none is
        # in buildInputs — so CompileRocksDB's ExternalProject builds the vendored, pinned v11.1.2 tarball (lz4
        # is already a buildInput; the other compression libraries are off in RocksDB_CMAKE_ARGS).
        cmakeFlags = (builtins.filter (flag: flag != "-DWITH_ROCKSDB=OFF") old.cmakeFlags) ++ [ "-DWITH_ROCKSDB=ON" ];
        postPatch = old.postPatch + ''
          substituteInPlace cmake/CompileRocksDB.cmake \
            --replace-fail 'https://github.com/facebook/rocksdb/archive/refs/tags/v''${ROCKSDB_VERSION}.tar.gz' 'file://${rocksdbTar}'
        '';
        installPhase = ''
          runHook preInstall
          mkdir -p "$out/bin"
          cp "$(find . -name fdbserver -type f -executable | head -1)" "$out/bin/fdbserver"
          cp "$(find . -name fdbcli -type f -executable | head -1)" "$out/bin/fdbcli"
          runHook postInstall
        '';
      });

      # .#fdb-runtime — the Flow runtime for C++ programs built outside this tree: the flow, fdbrpc and
      # fdbclient archives with every archive and header they need, and lib/cmake/FdbRuntime, whose IMPORTED
      # target fdb::client carries the flags and defines the archives were compiled with. The build adds
      # packaging/fdb-runtime/export, a main() that links fdbclient, and export_runtime.py copies what
      # ninja's commands for it name.
      fdbRuntimeExport = ./packaging/fdb-runtime/export;
      fdbRuntime = fdb.overrideAttrs (old: {
        pname = "foundationdb-codegraph-fdb-runtime";
        postPatch = old.postPatch + ''
          echo 'add_subdirectory(${fdbRuntimeExport} fdb-runtime-export)' >> CMakeLists.txt
        '';
        ninjaFlags = [ "fdb_runtime_contract" ];
        # The archives include openssl's headers and link its libraries.
        propagatedBuildInputs = [ pkgs.openssl ];
        installPhase = ''
          runHook preInstall
          python3 ${fdbRuntimeExport}/export_runtime.py --prefix "$out" \
            --package FdbRuntime --target-name fdb::client \
            --compile-object fdb-runtime-export/CMakeFiles/fdb_runtime_contract.dir/contract.cpp.o \
            --link-output bin/fdb_runtime_contract \
            --template ${fdbRuntimeExport}/package-config.cmake.in
          runHook postInstall
        '';
      });

      # .#fdb-runtime-asan — .#fdb-runtime compiled with AddressSanitizer (FDB's USE_ASAN). Under
      # ADDRESS_SANITIZER FastAllocator hands its blocks to aligned_alloc and free, so ASan sees a freed
      # coroutine frame, and fdb::client carries -fsanitize=address and the ASan defines to the consumer.
      fdbRuntimeAsan = fdbRuntime.overrideAttrs (old: {
        pname = "foundationdb-codegraph-fdb-runtime-asan";
        cmakeFlags = old.cmakeFlags ++ [ "-DUSE_ASAN=ON" ];
      });

      # .#fdbserver-lib — fdbserver as a static library, for simulation programs built outside this tree:
      # libfdbserver_main.a (the objects of the fdbserver executable, main() included), every archive the
      # fdbserver link names, the headers a workload compiles with, and lib/cmake/FdbServer, whose IMPORTED
      # target fdb::server carries that compile and link. The tree does not change: export_runtime.py reads
      # ninja's commands for one upstream workload and for the fdbserver link.
      fdbServerLib = fdbserverDrv.overrideAttrs (old: {
        pname = "foundationdb-codegraph-fdbserver-lib";
        # The archives include openssl's headers, and the link names openssl's and jemalloc's libraries.
        propagatedBuildInputs = [ pkgs.openssl pkgs.jemalloc ];
        installPhase = ''
          runHook preInstall
          python3 ${fdbRuntimeExport}/export_runtime.py --prefix "$out" \
            --package FdbServer --target-name fdb::server \
            --compile-object fdbserver/workloads/CMakeFiles/fdbserver_workloads.dir/Cycle.cpp.o \
            --link-output bin/fdbserver --main-archive libfdbserver_main.a \
            --template ${fdbRuntimeExport}/package-config.cmake.in
          runHook postInstall
        '';
      });

      # .#fdb-runtime-probe — a NativeAPI and Net2 program built apart from the tree, the way another
      # repository builds against .#fdb-runtime: its own CMake project, find_package(FdbRuntime CONFIG)
      # and fdb::client. CI runs it; it needs no cluster.
      fdbRuntimeProbe = pkgs.stdenv.mkDerivation {
        pname = "fdb-runtime-probe";
        version = "8.0.1";
        src = ./packaging/fdb-runtime/probe;
        nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
        buildInputs = [ self.packages.${system}.fdb-runtime ];
      };

      # .#fdb-runtime-asan-probe — the same probe against .#fdb-runtime-asan. CI also runs it with
      # --touch-freed-memory, which AddressSanitizer must stop.
      fdbRuntimeAsanProbe = fdbRuntimeProbe.overrideAttrs (old: {
        pname = "fdb-runtime-asan-probe";
        buildInputs = [ self.packages.${system}.fdb-runtime-asan ];
      });

      # .#fdbserver-lib-probe — a simulation program built apart from the tree:
      # find_package(FdbServer CONFIG), fdb::server, and a workload of its
      # own. Its main() is fdbserver's. CI runs the workload under the simulator.
      fdbServerLibProbe = pkgs.stdenv.mkDerivation {
        pname = "fdbserver-lib-probe";
        version = "8.0.1";
        src = ./packaging/fdbserver-lib/probe;
        nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
        buildInputs = [ self.packages.${system}.fdbserver-lib ];
      };

      # ================================================================================================
      # Windows cross outputs (llvm-mingw): a Linux-hosted cross build on this same derivation, beside the
      # Linux outputs above, which it does not affect.
      #
      # STATUS (2026-12-03): the toolchain and ALL C/C++ deps (llvm-mingw, zlib, lz4, boost 1.89 with
      # target-os=windows, openssl static) cross-build to verified Windows COFF, and FDB's cmake
      # configure+generate fully PASS (after the OpenSSL find-root, Boost::url, C#-tools-via-host-dotnet
      # and MSVC->clang flag fixes below). The FDB compile then reaches flow's own headers and hits a
      # HARD blocker: flow only supports Windows via MSVC. flow/include/flow/Platform.h:74 does
      # `#error "Visual Studio 2010 required on this platform"` for _WIN32 without _MSC_VER, and
      # FastAlloc.h/swift.h/Traceable.h assume _aligned_malloc / pthread / MSVC transitive includes.
      # There is no clang-targeting-Windows (mingw) path in flow. Producing the PE32+ binaries needs an
      # invasive port of flow's platform layer to llvm-mingw (a separate, upstream-flavored effort); it
      # is NOT a flake/packaging gap. The two FDB outputs below are therefore wired and correct but
      # do not yet yield binaries; the dep outputs (.#{llvm-mingw,zlib,lz4,boost,openssl}-windows) do.
      # ================================================================================================

      # The real mstorsjo/llvm-mingw prebuilt toolchain (ucrt sysroot + clang/lld/libc++ + a working
      # windres). nixpkgs' own pkgsCross.mingw-ucrt-x86_64-llvm cannot build the .rc files its dep
      # closure needs (llvm-windres can't find winver.h; nixpkgs doesn't wrap windres) and drags a
      # second boost into the cross closure — the 7.3 attempt died exactly there. This release ships a
      # complete sysroot, and the from-scratch 8.0 tree has no .rc of its own, so the path is clean.
      llvmMingw = pkgs.stdenv.mkDerivation {
        pname = "llvm-mingw";
        version = "20261117";
        src = pkgs.fetchurl {
          url = "https://github.com/mstorsjo/llvm-mingw/releases/download/20261117/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64.tar.xz";
          sha256 = "00dp9fv2g32svracqxs7zc84nah5wnmwzl59v3ryk5gal94mm8g7";
        };
        nativeBuildInputs = [ pkgs.autoPatchelfHook ];
        # The deps clang/lld/windres actually dlopen at runtime; autoPatchelf rewrites their rpath to
        # these so the toolchain runs inside the sandbox. Unused binaries (lldb-server, …) want old
        # ABIs we don't provide — ignore those misses.
        buildInputs = [
          pkgs.stdenv.cc.cc.lib
          pkgs.zlib
          pkgs.zstd
          pkgs.ncurses
          pkgs.libxml2
        ];
        autoPatchelfIgnoreMissingDeps = true;
        dontConfigure = true;
        dontBuild = true;
        installPhase = ''
          mkdir -p "$out"
          cp -a . "$out/"
        '';
      };

      # A content-addressed copy of the cross toolchain file, so editing unrelated tracked files does
      # not change its store path and force the cross deps (boost/openssl/…) to rebuild.
      winToolchainFile = ./cmake/llvm-mingw.cmake;

      winPrefix = "${llvmMingw}/bin/x86_64-w64-mingw32";
      winCXX = "${winPrefix}-clang++";
      winCC = "${winPrefix}-clang";

      # zlib for Windows (static), built with llvm-mingw. FDB's FDBComponents.cmake does
      # find_package(ZLIB REQUIRED); we hand it this via -DZLIB_LIBRARY/-DZLIB_INCLUDE_DIR so no
      # Windows zlib has to live in the sysroot.
      zlibWin = pkgs.stdenv.mkDerivation {
        pname = "zlib-mingw";
        version = "1.3";
        src = pkgs.zlib.src;
        nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
        dontStrip = true;
        LLVM_MINGW = "${llvmMingw}";
        cmakeFlags = [
          "-DCMAKE_TOOLCHAIN_FILE=${winToolchainFile}"
          "-DCMAKE_BUILD_TYPE=Release"
        ];
        # zlib's cmake names the static archive libzs.a (older trees: libzlibstatic.a) on mingw and the
        # import lib libz.dll.a; FDB wants a static libz.a, so publish the real static archive as libz.a.
        postInstall = ''
          for n in libzs.a libzlibstatic.a; do
            if [ -f "$out/lib/$n" ]; then cp "$out/lib/$n" "$out/lib/libz.a"; break; fi
          done
          test -f "$out/lib/libz.a" || { echo "zlib: no static archive found"; exit 1; }
        '';
      };

      # lz4 for Windows (static), built with llvm-mingw via lz4's build/cmake project.
      lz4Win = pkgs.stdenv.mkDerivation {
        pname = "lz4-mingw";
        version = "1.9";
        src = pkgs.lz4.src;
        nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
        dontStrip = true;
        LLVM_MINGW = "${llvmMingw}";
        configurePhase = ''
          runHook preConfigure
          cmake -G Ninja -S build/cmake -B build-win \
            -DCMAKE_TOOLCHAIN_FILE=${winToolchainFile} \
            -DCMAKE_BUILD_TYPE=Release \
            -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DLZ4_BUILD_CLI=OFF \
            -DCMAKE_INSTALL_PREFIX="$out"
          runHook postConfigure
        '';
        buildPhase = ''ninja -C build-win'';
        installPhase = ''ninja -C build-win install'';
      };

      # OpenSSL (static) for Windows, built with llvm-mingw. FDB's FDBComponents.cmake does
      # find_package(OpenSSL REQUIRED) UNCONDITIONALLY -- WITH_TLS=OFF only drops the TLS transport
      # plugin, not the dependency: openssl is woven into flow core (StreamCipher, flow.cpp, md5),
      # so it cannot be gated out. Cross-build it and hand FDB the root.
      opensslWin = pkgs.stdenv.mkDerivation {
        pname = "openssl-mingw";
        version = "3";
        src = pkgs.openssl.src;
        nativeBuildInputs = [ pkgs.perl ];
        LLVM_MINGW = "${llvmMingw}";
        configurePhase = ''
          runHook preConfigure
          patchShebangs . || true
          # Pass the tools as full paths (no --cross-compile-prefix: it would be prepended to CC and
          # double the path). CC alone makes openssl's mingw64 target emit Windows objects.
          export CC=${winCC} CXX=${winCXX}
          export AR=${llvmMingw}/bin/llvm-ar RANLIB=${llvmMingw}/bin/llvm-ranlib
          export RC=${winPrefix}-windres
          perl ./Configure mingw64 no-shared no-tests no-docs no-apps \
            --prefix="$out" --openssldir="$out/etc/ssl"
          runHook postConfigure
        '';
        buildPhase = ''make -j$NIX_BUILD_CORES'';
        installPhase = ''make install_sw'';
        dontStrip = true;
      };

      # Boost 1.89.0 for Windows. CRUX: for WIN32, FDB's CompileBoost.cmake does NOT build boost from
      # source — it does find_package(Boost CONFIG) and expects a PREBUILT boost with BoostConfig.cmake.
      # So we cross-build boost here with b2 (bootstrapped with the host gcc, then the clang-mingw
      # toolset for the target) and hand FDB the result via -DBOOST_ROOT. Same six components FDB links.
      boostWin = pkgs.stdenv.mkDerivation {
        pname = "boost-mingw";
        version = "1.89.0";
        src = pkgs.boost189.src; # boost_1_89_0.tar.bz2 — mkDerivation unpacks it
        nativeBuildInputs = [ pkgs.which ];
        dontStrip = true;
        # bootstrap.sh / build.sh shebang is /usr/bin/env sh; the sandbox has none.
        postPatch = ''
          patchShebangs . || true
          find . -name "*.sh" -exec sed -i "1s|/usr/bin/env sh|/bin/sh|" {} + || true
        '';
        buildPhase = ''
          runHook preBuild
          # b2 itself is a host tool; bootstrap it with the sandbox gcc.
          ./bootstrap.sh --with-toolset=gcc \
            --with-libraries=context,filesystem,iostreams,serialization,program_options,url
          # Declare the cross toolset: `using clang : mingw : <compiler> : <tool overrides> ;` makes a
          # b2 toolset named clang-mingw targeting Windows via the mingw clang++ wrapper.
          cat > user-config.jam <<EOF
using clang : mingw : ${winCXX} :
  <archiver>${llvmMingw}/bin/llvm-ar
  <ranlib>${llvmMingw}/bin/llvm-ranlib
  <rc>${winPrefix}-windres
  <cxxflags>-ffp-contract=off <cxxflags>-fno-fast-math ;
EOF
          ./b2 --user-config=user-config.jam \
            toolset=clang-mingw target-os=windows \
            address-model=64 architecture=x86 binary-format=pe abi=ms \
            threading=multi link=static runtime-link=shared variant=release \
            --layout=system \
            -s NO_BZIP2=1 -s NO_LZMA=1 -s NO_ZSTD=1 -s NO_ZLIB=1 --disable-icu \
            --with-context --with-filesystem --with-iostreams \
            --with-serialization --with-program_options --with-url \
            --prefix="$out" install
          runHook postBuild
        '';
        dontConfigure = true;
        dontInstall = true; # b2 ... install runs in buildPhase
      };

      # The Windows cross of the from-scratch 8.0 derivation. overrideAttrs keeps `fdb`'s postPatch
      # (fmt/msgpack/toml11 local-tarball rewrites + the docs gate), preConfigure and host codegen
      # tools (dotnet/python/git); swaps the compiler (toolchain file), the deps (prebuilt boost/zlib/
      # lz4 via -D, TLS off, jemalloc off, msgpack boostless), the ninja target and the install.
      mkFdbWindows =
        { pname, ninjaTarget, installCmds }:
        fdb.overrideAttrs (old: {
          inherit pname;
          buildInputs = [ ]; # no Linux openssl/lz4/zlib/jemalloc; Windows deps come in via -D below
          LLVM_MINGW = "${llvmMingw}";
          # Cross-only cmake patches (on top of fdb's postPatch). FDB's C# code-gen tools take a
          # native-C#/Visual-Studio path under WIN32 (enable_language(CSharp) + add_executable), which
          # the Ninja + llvm-mingw cross cannot drive ("can not determine linker language"). Force the
          # host dotnet path instead: dotnet runs on the Linux build host and emits the generated
          # headers regardless of the target. Touches only the Windows build.
          postPatch = old.postPatch + ''
            substituteInPlace cmake/EnableCsharp.cmake \
              --replace-fail 'if(WIN32)' 'if(FALSE)'
            substituteInPlace cmake/CompileVexillographer.cmake \
              --replace-fail 'if(WIN32 AND FDB_USE_CSHARP_TOOLS)' 'if(FALSE)'
            substituteInPlace cmake/CompileCoverageTool.cmake \
              --replace-fail 'if(WIN32)' 'if(FALSE)'
            # CMakeLists' own WIN32 branch locates dotnet with find_program and so never includes
            # Finddotnet.cmake -- which is what DEFINES the dotnet_build() the (now un-WIN32'd) tool
            # modules call. Use find_package(dotnet) like the non-Windows path so dotnet_build exists.
            substituteInPlace CMakeLists.txt \
              --replace-fail 'find_program(dotnet_EXECUTABLE NAMES dotnet dotnet.exe)' 'find_package(dotnet)'
            # generate_coverage_xml's WIN32 branch runs $<TARGET_FILE:coveragetool>, but coveragetool
            # is now a dotnet custom target (not an .exe target), so use its run command like elsewhere.
            substituteInPlace cmake/FlowCommands.cmake \
              --replace-fail 'COMMAND $<TARGET_FILE:coveragetool> ''${target_file} ''${in_files}' 'COMMAND ''${coveragetool_command} ''${target_file} ''${in_files}'
            # FDB assumes WIN32 == MSVC: ConfigureCompiler's WIN32 branch emits MSVC "/" flags (/Zi /MP
            # /FC /Gm-) and hides the entire clang/gcc flag setup in its else(). We cross with clang
            # (llvm-mingw, GCC-style flags), so force the else() path. NOMINMAX is re-added via -D below.
            sed -i '148s/if(WIN32)/if(FALSE)/' cmake/ConfigureCompiler.cmake
          '';
          cmakeFlags = [
            "-DCMAKE_TOOLCHAIN_FILE=${winToolchainFile}"
            "-DCMAKE_BUILD_TYPE=Release"
            "-DUSE_JEMALLOC=OFF" # jemalloc also auto-off on Windows in ConfigureCompiler, belt+braces
            "-DWITH_TLS=OFF" # no openssl in the cross closure
            "-DMSGPACK_USE_BOOST=OFF" # boostless msgpack — FDB only uses packer/sbuffer/unpack
            # CMAKE_C/CXX_FLAGS (multi-token values: NOMINMAX, _WIN32_WINNT, -include cstdlib) go via
            # cmakeFlagsArray in preConfigure below -- a nix cmakeFlags list element is word-split.
            "-DWITH_ROCKSDB=OFF"
            "-DBUILD_TESTING=OFF"
            "-DWITH_SWIFT=OFF"
            "-DWITH_PYTHON_BINDING=OFF"
            "-DWITH_JAVA_BINDING=OFF"
            "-DWITH_GO_BINDING=OFF"
            "-DWITH_RUBY_BINDING=OFF"
            "-DWITH_DOCUMENTATION=OFF"
            "-DBOOST_ROOT=${boostWin}"
            # OpenSSL is a hard dep of flow core even with TLS off (see opensslWin).
            "-DOPENSSL_ROOT_DIR=${opensslWin}"
            "-DOPENSSL_INCLUDE_DIR=${opensslWin}/include"
            "-DOPENSSL_CRYPTO_LIBRARY=${opensslWin}/lib/libcrypto.a"
            "-DOPENSSL_SSL_LIBRARY=${opensslWin}/lib/libssl.a"
            "-DZLIB_INCLUDE_DIR=${zlibWin}/include"
            "-DZLIB_LIBRARY=${zlibWin}/lib/libz.a"
            "-DLZ4_ROOT=${lz4Win}"
            "-DLZ4_INCLUDE_DIR=${lz4Win}/include"
            "-DLZ4_LIBRARY=${lz4Win}/lib/liblz4.a"
            "-Ddotnet_EXECUTABLE=${pkgs.dotnet-sdk_9}/bin/dotnet"
            "-Dbenchmark_ROOT=${pkgs.gbenchmark}"
          ];
          # Multi-token compile flags, kept intact (not word-split). NOMINMAX + _WIN32_WINNT replace
          # what ConfigureCompiler's disabled MSVC branch set; -include cstdlib works around fmt 11.1.4
          # calling bare malloc/free (libc++ does not pull <cstdlib> in transitively like MSVC does).
          preConfigure = old.preConfigure + ''
            cmakeFlagsArray+=(
              "-DCMAKE_CXX_FLAGS=-DNOMINMAX -D_WIN32_WINNT=0x0601 -include cstdlib"
              "-DCMAKE_C_FLAGS=-DNOMINMAX -D_WIN32_WINNT=0x0601"
            )
          '';
          ninjaFlags = [ ninjaTarget ];
          installPhase = ''
            runHook preInstall
            ${installCmds}
            runHook postInstall
          '';
          dontStrip = false;
        });

      libfdbcWindows = mkFdbWindows {
        pname = "foundationdb-codegraph-libfdb_c-windows";
        ninjaTarget = "fdb_c";
        installCmds = ''
          mkdir -p "$out/lib" "$out/include"
          cp "$(find . -name 'fdb_c.dll' -type f | head -1)" "$out/lib/"
          cp "$(find . -name 'libfdb_c.dll.a' -o -name 'fdb_c.lib' -type f 2>/dev/null | head -1)" "$out/lib/" 2>/dev/null || true
          cp "$src/bindings/c/foundationdb/fdb_c.h" "$out/include/" 2>/dev/null || true
          cp fdbclient/include/fdbclient/fdb_c_options.g.h "$out/include/" 2>/dev/null || true
        '';
      };

      fdbserverWindows = mkFdbWindows {
        pname = "foundationdb-codegraph-fdbserver-windows";
        ninjaTarget = "fdbserver";
        installCmds = ''
          mkdir -p "$out/bin"
          cp "$(find . -name 'fdbserver.exe' -type f | head -1)" "$out/bin/"
        '';
      };

      # clang-format pinned at 19, the major the tree is formatted with, under the name the prek hook calls, so
      # the dev shell's LLVM 21 clang-format (earlier on its PATH) never formats the tree.
      clangFormat19 = pkgs.writeShellScriptBin "clang-format-19" ''
        exec ${pkgs.llvmPackages_19.clang-tools}/bin/clang-format "$@"
      '';

      # The prek hooks of .pre-commit-config.yaml with their system tools, for CI and the desk alike:
      #   nix develop .#format --command prek run --all-files
      formatShell = pkgs.mkShell {
        name = "fdb-format";
        packages = [
          pkgs.prek
          pkgs.git
          clangFormat19
        ];
      };

      # Builds the CodeGraph kernels' proofs, prints their C and tests it (.github/workflows/kernels.yml). elan and
      # lake download the Lean toolchain and Mathlib when first used.
      leanShell = pkgs.mkShell {
        name = "codegraph-lean";
        packages = [
          pkgs.elan
          pkgs.git
          pkgs.python3
          # For contrib/codegraph/properties.
          pkgs.cmake
          pkgs.ninja
          pkgs.doctest
        ];
        # The property-testing library, https://github.com/V-Sekai-fire/contract-witness-cpp.
        WITNESS_DIR = pkgs.fetchFromGitHub {
          owner = "V-Sekai-fire";
          repo = "contract-witness-cpp";
          rev = "8cab9e0bb9ecb2c09b4dc476d6241131225d91c8";
          hash = "sha256-OKTQJWQEVm1lfgCFNJI4OLqOzB6U/nJRRleOouz2yPs=";
        };
      };

      # clang-tidy's job (.github/workflows/tidy.yml): configures the tree with clang 21 for a compile database
      # and runs clang-tidy 21 on the changed files. gRPC/protobuf and a JDK let configure generate the .pb.h
      # headers and the Java binding targets that the database refers to.
      tidyShell = (pkgs.mkShell.override { stdenv = pkgs.llvmPackages_21.stdenv; }) {
        name = "fdb-tidy";
        inputsFrom = [ fdb ];
        packages = [
          pkgs.llvmPackages_21.clang-tools
          pkgs.llvmPackages_21.lld
          pkgs.grpc
          pkgs.protobuf
          pkgs.abseil-cpp
          pkgs.jdk
        ];
        DOTNET_CLI_TELEMETRY_OPTOUT = "1";
        DOTNET_NOLOGO = "1";
        # The OpenSSL and benchmark paths from fdbCmakeFlags; the rest of them would turn off targets the job
        # generates.
        FDB_DEPENDENCY_CMAKE_FLAGS = toString (
          builtins.filter (
            flag: pkgs.lib.hasPrefix "-DOPENSSL_" flag || pkgs.lib.hasPrefix "-Dbenchmark_ROOT=" flag
          ) fdbCmakeFlags
        );
      };

      # sccache for the dev shell, set so that a cached object is always the one the compiler would write now.
      # Two defaults break that. Direct mode looks up an object by the headers it read last time, so it misses a
      # new header that shadows one of them, which is what adding a file to this overlay does. And the Nix compiler
      # wrapper takes flags from the environment that sccache does not hash, so they go into the key here.
      # .github/scripts/check_sccache.sh tests both.
      sccacheCoherent = pkgs.writeShellScriptBin "sccache" ''
        export SCCACHE_DIRECT=false
        export SCCACHE_C_CUSTOM_CACHE_BUSTER="''${NIX_CFLAGS_COMPILE-}|''${NIX_CFLAGS_COMPILE_BEFORE-}|''${NIX_CFLAGS_COMPILE_FOR_TARGET-}|''${NIX_CXXFLAGS_COMPILE-}|''${NIX_HARDENING_ENABLE-}|''${NIX_ENFORCE_NO_NATIVE-}|''${NIX_ENFORCE_PURITY-}"
        exec ${pkgs.sccache}/bin/sccache "$@"
      '';

      # Fast incremental dev loop. Same toolchain and inputs as `fdb` (inputsFrom pulls in its
      # stdenv gcc-16, cmake/ninja/pkg-config/git/which/dotnet-sdk_9/python-with-jinja2, and
      # openssl/lz4/zlib/jemalloc with their NIX_CFLAGS_COMPILE), so a `ninja` build in the shell
      # sees the same -I/-L as the hermetic build — bare `ninja` otherwise fails on openssl/evp.h,
      # because the gcc-wrapper ignores /usr/include and only the shell's NIX_CFLAGS carries the -I.
      #
      # Split: this shell is for iteration; the determinism gate still uses `nix build .#fdbserver`
      # (hermetic, sandboxed, reproducible). Both share fdbCmakeFlags, so a dev binary is built with
      # identical flags (Release, no fast-math) and stays functionally equivalent.
      devShell = pkgs.mkShell {
        name = "fdb-dev";
        inputsFrom = [ fdb ];

        packages = [
          pkgs.prek
          sccacheCoherent
          pkgs.mold
          clangFormat19
        ];

        # CMake reads these at configure time, so a `cmake -B build` in this shell compiles through
        # sccache: the objects of an untouched translation unit come from the cache instead of being
        # compiled again. The hermetic build does not see them, so its derivation and hashes are unchanged.
        CMAKE_C_COMPILER_LAUNCHER = "sccache";
        CMAKE_CXX_COMPILER_LAUNCHER = "sccache";
        # A Release build still emits -g1 compressed DWARF, which is most of the cost of compiling a
        # thousand-odd translation units and is not what a simulation run reads. The shell's configure
        # drops it; the hermetic build keeps it, because its CPack debuginfo rpm depends on it.
        FDB_CMAKE_FLAGS_NO_DEBUG = toString (
          builtins.filter (flag: !(builtins.stringLength flag > 0 && builtins.match ".*DEBUG.*" flag != null)) fdbCmakeFlags
        );
        # mold links fdbserver, the largest link in the tree, in a fraction of the time lld takes. It
        # ships as ld.mold, which is what -fuse-ld looks for, and the shell puts its directory on PATH.
        FDB_CMAKE_LINK_FLAGS = "-fuse-ld=mold -DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=mold";

        DOTNET_CLI_TELEMETRY_OPTOUT = "1";
        DOTNET_NOLOGO = "1";
        DOTNET_SKIP_FIRST_TIME_EXPERIENCE = "1";

        # The exact pins the hermetic build routes in via postPatch, as local store paths, so a dev
        # configure can be pointed at them for an offline/cache-free resolve (see `fdb-use-local-deps`
        # in the shellHook). Without it, cmake fetches the identical versions from the same URLs.
        BOOST_TARBALL = boostTar;
        FMT_TARBALL = fmtTar;
        MSGPACK_TARBALL = msgpackTar;
        TOML11_TARBALL = toml11Tar;

        # Same flags the derivation configures with, for the one-time `cmake` below.
        FDB_CMAKE_FLAGS = toString fdbCmakeFlags;

        shellHook = ''
          # The nix bintools wrapper exports WINDRES=RC=windres for the boost-windows cross build.
          # On the Linux fdbserver/libfdb_c path that makes Boost's b2 bootstrap emit a Windows PE
          # resource that cannot link into the Linux b2, failing the ninja loop below. fdbserver is a
          # pure gcc-16 build and needs neither, so clear them.
          unset WINDRES RC
          cat <<'LOOP'
          ── codegraph-commons nix dev shell ─────────────────────────────────────
          Incremental fdbserver loop (recompiles only changed TUs; ~seconds, not ~40 min):

            1. Configure ONCE into a persistent, gitignored build/ dir (outside the nix store):
                 cmake -G Ninja -B build -S . $FDB_CMAKE_FLAGS
            2. Build (repeat after each edit):
                 ninja -C build fdbserver
               libfdb_c instead:  ninja -C build lib/libfdb_c.so

          build/ persists across shells, branches and rebases, so only touched TUs rebuild.

          This checkout is an overlay: Apple's tree is fetched by the flake, so run
          `fdb-use-upstream` before step 1 to merge it in (existing files are never overwritten).

          Dep sources: step 1 fetches boost/fmt/msgpack/toml11 (the exact pinned versions) over
          the network. For an offline/store-backed configure, run `fdb-use-local-deps` FIRST — it
          rewrites the 4 cmake URLs to the $*_TARBALL store paths (same as the hermetic postPatch;
          to undo it, delete those files and run `fdb-use-upstream` again).

          This shell is for fast iteration. The BUGGIFY determinism gate still runs the hermetic
          build:  nix build .#fdbserver   (same flags, sandboxed, reproducible).
          ──────────────────────────────────────────────────────────────────────────────
          LOOP

          fdb-use-upstream() {
            # This checkout carries only the overlay, so the directories the root
            # CMakeLists.txt adds -- flow, fdbrpc, fdbclient, fdbserver's core subsystems, tests --
            # are not in it and `cmake -S .` cannot configure. Merge the flake's combined tree
            # (Apple's pinned release with this checkout's files over it) into the checkout.
            # Existing files are never overwritten, so the overlay keeps its copies of the upstream
            # files the fork modifies. Re-run after switching branches: the merge follows the tree.
            local combined path
            combined=$(nix build --extra-experimental-features 'nix-command flakes' \
              --no-link --print-out-paths .#fdb-source) || return 1
            cp -rn "$combined/." . || return 1
            # The merged paths come from the store, so they arrive read-only and untracked. Make them
            # writable, and keep them out of git status without editing the tracked .gitignore. What
            # git reports is the whole set: a directory the overlay already carries partly (fdbserver,
            # .github) lists its untracked members individually.
            local exclude=.git/info/exclude path
            while IFS= read -r path; do
              chmod -R u+w "$path"
              grep -qxF "/$path" "$exclude" || echo "/$path" >> "$exclude"
            done < <(git status --porcelain | sed -n 's/^?? //p')
            echo "Merged Apple's tree into the checkout from $combined."
          }

          fdb-use-local-deps() {
            sed -i "s|https://archives.boost.io/release/1.89.0/source/boost_1_89_0.tar.bz2|file://$BOOST_TARBALL|" cmake/CompileBoost.cmake
            sed -i "s|https://github.com/fmtlib/fmt/archive/11.1.4.tar.gz|file://$FMT_TARBALL|" cmake/GetFmt.cmake
            sed -i "s|https://github.com/msgpack/msgpack-c/releases/download/cpp-3.3.0/msgpack-3.3.0.tar.gz|file://$MSGPACK_TARBALL|" cmake/GetMsgpack.cmake
            sed -i "s|https://github.com/ToruNiina/toml11/archive/v3.8.1.tar.gz|file://$TOML11_TARBALL|" cmake/FDBComponents.cmake
            echo "cmake dep URLs now point at the pinned store tarballs (reconfigure build/ to take effect)."
          }
        '';
      };
    in
    {
      packages.${system} = {
        default = fdb;
        foundationdb = fdb;
        libfdb_c = fdb;
        # The combined source tree the builds use: Apple's pinned tree with this repository's files
        # over it. Exposed so a checkout can lay the same tree into itself (see `fdb-use-upstream`).
        fdb-source = fdbSource;
        # Both come from the single combined build (bin/fdbserver + bin/fdbcli), so asking for the pair
        # compiles the shared tree once.
        fdb-tools = fdbToolsDrv;
        fdbserver = fdbToolsDrv;
        fdbcli = fdbToolsDrv;
        fdb-runtime = fdbRuntime;
        fdb-runtime-asan = fdbRuntimeAsan;
        fdb-runtime-probe = fdbRuntimeProbe;
        fdb-runtime-asan-probe = fdbRuntimeAsanProbe;
        fdbserver-lib = fdbServerLib;
        fdbserver-lib-probe = fdbServerLibProbe;
        # Windows cross outputs (llvm-mingw). The toolchain + its cross deps are exposed too
        # so each can be validated on its own (the hard dep is boost-windows).
        llvm-mingw = llvmMingw;
        zlib-windows = zlibWin;
        lz4-windows = lz4Win;
        boost-windows = boostWin;
        openssl-windows = opensslWin;
        libfdb_c-windows = libfdbcWindows;
        fdbserver-windows = fdbserverWindows;
      };

      devShells.${system} = {
        default = devShell;
        format = formatShell;
        lean = leanShell;
        tidy = tidyShell;
      };
    };
}
