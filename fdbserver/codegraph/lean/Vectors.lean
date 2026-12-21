import Kernels

/-! Writes what the frontier runner compiles, for each level, under `<out-dir>/<base>/`:

- `check.c`, a program that runs problem `argv[1]` and exits 1 on the first wrong result;
- `defect_<n>.c`, the generated file with planted defect `n`, and `level.txt`, the names.

It first requires Trust-Lean's evaluator of each function to agree with the specification on every call.

    lake env lean --run Vectors.lean <out-dir> -/

open TrustLean CodeGraph

def result : V32 → UInt32
  | .w n => n
  | .b c => if c then 1 else 0

def cells (l : List UInt32) : String := ", ".intercalate (l.map fun n => s!"{n}u")

/-- One call as a C block. A buffer gets one cell more than it has, so that an empty one is still an array. -/
def callToC (c : Call) : String := Id.run do
  let mut decls := ""
  let mut args : List String := []
  let mut checks := ""
  let mut i := 0
  for a in c.args do
    match a with
    | .val x => args := args ++ [s!"{result x}u"]
    | .buf l =>
      let want := c.buffers.getD i []
      decls := decls ++ s!"    uint32_t b{i}[] = \{{cells (l ++ [0xdeadbeef])}};\n"
      checks := checks ++ s!"    static const uint32_t w{i}[] = \{{cells (want ++ [0xdeadbeef])}};\n" ++
        s!"    if (memcmp(b{i}, w{i}, sizeof w{i})) return 1;\n"
      args := args ++ [s!"b{i}"]
      i := i + 1
  let call := s!"{c.func.name}({", ".intercalate args})"
  "  {\n" ++ decls ++ s!"    if ((uint32_t){call} != {c.want}u) return 1;\n" ++ checks ++ "  }\n"

def checkFile (l : Level) : String := Id.run do
  let mut s := s!"#include \"{l.base}.h\"\n#include <stdlib.h>\n#include <string.h>\n\n"
  for ((_, calls), i) in l.problems.zipIdx do
    s := s ++ s!"static int problem{i}(void) \{\n" ++ String.join (calls.map callToC) ++ "  return 0;\n}\n"
  s := s ++ "\nint main(int argc, char** argv) {\n  if (argc != 2) return 2;\n  switch (atoi(argv[1])) {\n"
  for i in [0:l.problems.length] do
    s := s ++ s!"  case {i}:\n    return problem{i}();\n"
  s ++ "  }\n  return 2;\n}\n"

def main (args : List String) : IO UInt32 := do
  let some out := args.head? | IO.eprintln "usage: Vectors.lean <out-dir>"; return 2
  let mut bad := 0
  for l in levels do
    let dir := s!"{out}/{l.base}"
    IO.FS.createDirAll dir
    for (name, calls) in l.problems do
      for c in calls do
        let got := evalFuncS32 1000000 c.func c.args
        let want := some (c.want, c.buffers)
        if got.map (fun r => (result r.1, r.2.map (·.map result))) != want then
          bad := bad + 1
          IO.println s!"FAIL {l.base}, {name}: {c.func.name} disagrees with its specification"
    IO.FS.writeFile s!"{dir}/check.c" (checkFile l)
    let mut names := s!"{l.problems.length}\n"
    for ((name, wrong), i) in l.defects.zipIdx do
      let (_, c) := emitFile l.base "a planted defect" (l.withDefect wrong)
      IO.FS.writeFile s!"{dir}/defect_{i}.c" c
      names := names ++ name ++ "\n"
    IO.FS.writeFile s!"{dir}/level.txt" names
  return if bad == 0 then 0 else 1
