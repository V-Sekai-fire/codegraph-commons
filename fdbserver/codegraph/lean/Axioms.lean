import Kernels
import Lean

/-! Fails unless every theorem under `CodeGraph` rests only on Lean's three standard axioms. That rules out `sorry`,
`native_decide` and `bv_decide`.

    lake env lean --run Axioms.lean -/

open Lean

def main : IO UInt32 := do
  initSearchPath (← findSysroot)
  let env ← importModules #[{ module := `Kernels }] {}
  let ctx : Core.Context := { fileName := "<axioms>", fileMap := default }
  let mut checked := 0
  let mut bad := 0
  for (n, info) in env.constants.map₁.toList do
    unless (`CodeGraph).isPrefixOf n && info matches .thmInfo _ do continue
    let axs ← (collectAxioms n : CoreM _).toIO' ctx { env }
    let off := axs.filter fun a => !#[``propext, ``Classical.choice, ``Quot.sound].contains a
    checked := checked + 1
    unless off.isEmpty do
      bad := bad + 1
      IO.println s!"FAIL {n} rests on {off.toList}"
  IO.println s!"{checked} theorems checked, {bad} rest on other axioms"
  return if checked == 0 || bad > 0 then 1 else 0
