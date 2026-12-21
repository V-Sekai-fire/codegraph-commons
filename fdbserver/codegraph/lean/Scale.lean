import Level

/-!
# How many workers to run

The manager asks this once a second for each kind of worker. `load` is the work waiting or held, in the unit `high`
and `low` are given in per worker. Above `high` per worker the count doubles; when one worker fewer would still be
under `low` each, it drops by one. MicroC has no division, so the thresholds are multiplied out.
-/

namespace CodeGraph.Scale
open TrustLean

def next (current load high low least most : UInt32) : UInt32 :=
  if current < least then least
  else if most < current then most
  else if current * high < load then
    if current = most then current
    else if most - current < current then most
    else if current = 0 then 1
    else current + current
  else if least < current then
    if load < (current - 1) * low then current - 1 else current
  else current

/-! ## What it guarantees -/

/-- The count never leaves the configured range. -/
theorem next_in_range (current load high low least most : UInt32) (h : least ≤ most) :
    least ≤ next current load high low least most ∧ next current load high low least most ≤ most := by
  unfold next
  simp only [UInt32.lt_iff_toNat_lt, UInt32.le_iff_toNat_le, ← UInt32.toNat_inj] at *
  have := current.toNat_lt; have := most.toNat_lt
  have one : (1 : UInt32).toNat = 1 := rfl
  have zero : (0 : UInt32).toNat = 0 := rfl
  repeat' split
  all_goals simp only [UInt32.toNat_add, UInt32.toNat_sub, one, zero] at *
  all_goals omega

/-- A load between the thresholds leaves the count alone. -/
theorem next_steady (current load high low least most : UInt32) (inside : least ≤ current ∧ current ≤ most)
    (notOver : ¬ current * high < load) (notUnder : ¬ load < (current - 1) * low) :
    next current load high low least most = current := by
  unfold next
  have a : ¬ current < least := by simpa [UInt32.not_lt] using inside.1
  have b : ¬ most < current := by simpa [UInt32.not_lt] using inside.2
  simp [a, b, notOver, notUnder]

/-- Too much load adds workers whenever the range allows it. -/
theorem next_grows (current load high low least most : UInt32) (inside : least ≤ current ∧ current < most)
    (over : current * high < load) : current < next current load high low least most := by
  unfold next
  simp only [over, ite_true]
  simp only [UInt32.lt_iff_toNat_lt, UInt32.le_iff_toNat_le, ← UInt32.toNat_inj] at *
  have := current.toNat_lt; have := most.toNat_lt
  have one : (1 : UInt32).toNat = 1 := rfl
  have zero : (0 : UInt32).toNat = 0 := rfl
  repeat' split
  all_goals simp only [UInt32.toNat_add, UInt32.toNat_sub, one, zero] at *
  all_goals omega

/-- Removing a worker never makes the same load too much for the rest, so the count does not swing back. -/
theorem shrink_does_not_overload (current load high low : UInt32) (order : low ≤ high)
    (fits : (current - 1).toNat * high.toNat < 2 ^ 32) (under : load < (current - 1) * low) :
    ¬ (current - 1) * high < load := by
  simp only [UInt32.lt_iff_toNat_lt, UInt32.le_iff_toNat_le, UInt32.toNat_mul] at *
  have m := Nat.mul_le_mul_left (current - 1).toNat order
  rw [Nat.mod_eq_of_lt fits]
  rw [Nat.mod_eq_of_lt (by omega)] at under
  omega

/-! ## The C -/

private def v (x : String) : MicroCExpr := .varRef x
private def k (n : UInt32) : MicroCExpr := .litU32 n
private def bin (op : MicroCBinOp) (a b : MicroCExpr) : MicroCExpr := .binOp op a b
private def ret (e : MicroCExpr) : MicroCStmt := .return_ (some e)

private def withParts (overloaded shrunk : MicroCExpr) (full : MicroCStmt → MicroCStmt) : MicroCFunc where
  name := "scale_next"
  ret := .u32
  params := [("current", .u32), ("load", .u32), ("high", .u32), ("low", .u32), ("least", .u32), ("most", .u32)]
  locals := []
  body :=
    .ite (bin .ltOp (v "current") (v "least")) (ret (v "least"))
    (.ite (bin .ltOp (v "most") (v "current")) (ret (v "most"))
    (.ite overloaded
      (full (.ite (bin .ltOp (bin .sub (v "most") (v "current")) (v "current")) (ret (v "most"))
        (.ite (bin .eqOp (v "current") (k 0)) (ret (k 1)) (ret (bin .add (v "current") (v "current"))))))
      (.ite (bin .ltOp (v "least") (v "current"))
        (.ite (bin .ltOp (v "load") (bin .mul shrunk (v "low")))
          (ret (bin .sub (v "current") (k 1))) (ret (v "current")))
        (ret (v "current")))))

private def over : MicroCExpr := bin .ltOp (bin .mul (v "current") (v "high")) (v "load")
private def fewer : MicroCExpr := bin .sub (v "current") (k 1)
private def stopAtMost (rest : MicroCStmt) : MicroCStmt :=
  .ite (bin .eqOp (v "current") (v "most")) (ret (v "current")) rest

def scaleNext : MicroCFunc := withParts over fewer stopAtMost

theorem scaleNext_wf : WFFunc scaleNext := by decide
theorem scaleNext_roundtrip : parseMicroCFunc (microCFuncToString scaleNext) = some scaleNext :=
  master_func_roundtrip scaleNext scaleNext_wf

/-- Runs the C and the specification down the path the given conditions choose. -/
local macro "run " cs:ident,+ : tactic =>
  `(tactic| simp [evalFuncS32, scaleNext, withParts, over, fewer, stopAtMost, ret, bindArgs, word, declareLocals,
    evalS32B, evalS32BAt, evalS32BExpr, v, k, bin, Store32.update, binOpS32, readBufs, next, $[$cs:ident],*])

/-- The C computes `next` for every input. -/
theorem scaleNext_spec (current load high low least most : UInt32) :
    evalFuncS32 1 scaleNext [word current, word load, word high, word low, word least, word most] =
      some (.w (next current load high low least most), []) := by
  -- One case for each path through the function.
  by_cases a : current < least
  · run a
  by_cases b : most < current
  · run a, b
  by_cases c : current * high < load
  · by_cases d : current = most
    · subst d; run a, b, c
    have d' : (current == most) = false := by simpa using d
    by_cases e : most - current < current
    · run a, b, c, d, d', e
    by_cases f : current = 0
    · -- As facts about the test, so that `simp` does not rewrite `current` everywhere.
      have f' : (current == 0) = true := by simpa using f
      have f := eq_true f
      run a, b, c, d, d', e, f, f'
    have f' : (current == 0) = false := by simpa using f
    run a, b, c, d, d', e, f, f'
  by_cases g : least < current
  · by_cases h : load < (current - 1) * low
    · run a, b, c, g, h
    run a, b, c, g, h
  run a, b, c, g

/-! ## The level -/

private def call (current load high low least most : UInt32) : Call :=
  ⟨scaleNext, [word current, word load, word high, word low, word least, word most],
    next current load high low least most, []⟩

/-- Around both thresholds of `current` workers, at the ends of the range, and at no load. -/
private def problem (current high low least most : UInt32) : List Call :=
  [call current (current * high) high low least most,
   call current (current * high + 1) high low least most,
   call current ((current - 1) * low) high low least most,
   call current ((current - 1) * low - 1) high low least most,
   call most (most * high + 1) high low least most,
   call (most - 1) ((most - 1) * high + 1) high low least most,
   call least 0 high low least most,
   call (most + 3) 1 high low least most,
   call 0 1 high low 0 most]

def level : Level where
  base := "scale_gen"
  funcs := [scaleNext]
  problems := [
    ("a pair", problem 2 100 50 1 8),
    ("doubling stops at the limit", problem 5 100 50 1 8),
    ("doubling reaches the limit exactly", problem 4 100 50 1 8),
    ("odd limit", problem 3 7 3 1 7),
    ("equal thresholds", problem 6 10 10 2 20),
    ("one below the limit", problem 15 1000 200 4 16),
    ("large thresholds", problem 9 100000000 90000000 3 30),
    ("many workers", problem 700 1000 999 10 1000)]
  defects := [
    ("off by one at the upper threshold", withParts (.unaryOp .lnot (bin .ltOp (v "load") (bin .mul (v "current") (v "high"))))
      fewer stopAtMost),
    ("shrinks on the current count", withParts over (v "current") stopAtMost),
    ("grows past the limit", withParts over fewer fun rest =>
      .ite (bin .eqOp (v "current") (v "most")) (ret (bin .add (v "current") (k 1))) rest)]

end CodeGraph.Scale
