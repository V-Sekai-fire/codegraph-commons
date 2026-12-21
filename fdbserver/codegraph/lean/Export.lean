import Kernels

/-! Writes each level's `*_gen.h` and `*_gen.c`, printed by Trust-Lean's proved printer.

    lake env lean --run Export.lean [out-dir]   (default .., the role's folder) -/

def main (args : List String) : IO Unit := do
  let dir := args.headD ".."
  for l in CodeGraph.levels do
    let (h, c) := TrustLean.emitFile l.base "V-Sekai-fire/trust-lean 39a6c26" l.funcs
    IO.FS.writeFile s!"{dir}/include/fdbserver/codegraph/{l.base}.h" h
    IO.FS.writeFile s!"{dir}/{l.base}.c" c
    IO.println s!"wrote {l.base}.h and {l.base}.c"
