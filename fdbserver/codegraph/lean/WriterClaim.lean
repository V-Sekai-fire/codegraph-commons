import Level

/-!
# The writer fence

A `CodeGraph` role may change the stored graph only while its claim is the stored one. A claim is a 64-bit epoch and
a 128-bit owner id. MicroC has 32-bit values, so the epoch is two words (high first) and the owner is four.
-/

namespace CodeGraph.WriterClaim
open TrustLean

/-! ## The specification -/

structure Claim where
  epochHigh : UInt32
  epochLow : UInt32
  owner0 : UInt32
  owner1 : UInt32
  owner2 : UInt32
  owner3 : UInt32
  deriving DecidableEq, Repr

/-- The 64-bit number two words stand for. -/
def wide (high low : UInt32) : Nat := high.toNat * 2 ^ 32 + low.toNat

def Claim.epoch (c : Claim) : Nat := wide c.epochHigh c.epochLow

def holds (a b : Claim) : Bool :=
  a.epochHigh == b.epochHigh && (a.epochLow == b.epochLow && (a.owner0 == b.owner0 &&
    (a.owner1 == b.owner1 && (a.owner2 == b.owner2 && a.owner3 == b.owner3))))

def nextLow (low : UInt32) : UInt32 := low + 1

def nextHigh (high low : UInt32) : UInt32 := if low = 0xffffffff then high + 1 else high

/-! ## What the specification guarantees -/

/-- The comparison accepts a claim exactly when it is the stored one. -/
theorem holds_iff (a b : Claim) : holds a b = true ↔ a = b := by
  cases a; cases b; simp [holds]

/-- Two words stand for one number only, so distinct epochs never share an encoding. -/
theorem wide_injective {h l h' l' : UInt32} (e : wide h l = wide h' l') : h = h' ∧ l = l' := by
  have hl := l.toNat_lt
  have hl' := l'.toNat_lt
  unfold wide at e
  constructor <;> apply UInt32.toNat_inj.mp <;> omega

/-- The next epoch is one more, carry included, for every epoch but the last one. -/
theorem next_is_succ (high low : UInt32) (h : wide high low + 1 < 2 ^ 64) :
    wide (nextHigh high low) (nextLow low) = wide high low + 1 := by
  have hh := high.toNat_lt
  have hl := low.toNat_lt
  unfold wide nextHigh nextLow at *
  split
  · next e =>
    subst e
    have e1 : (0xffffffff : UInt32).toNat = 4294967295 := rfl
    have e2 : ((0xffffffff : UInt32) + 1).toNat = 0 := rfl
    rw [e1] at h ⊢
    rw [e2, UInt32.toNat_add]
    have e3 : (1 : UInt32).toNat = 1 := rfl
    rw [e3]
    omega
  · next e =>
    have ne : low.toNat ≠ 4294967295 := fun c => e (UInt32.toNat_inj.mp c)
    rw [UInt32.toNat_add]
    have e3 : (1 : UInt32).toNat = 1 := rfl
    rw [e3]
    omega

/-- So a new claim is above the one it replaces. -/
theorem next_is_above (high low : UInt32) (h : wide high low + 1 < 2 ^ 64) :
    wide high low < wide (nextHigh high low) (nextLow low) := by
  rw [next_is_succ high low h]; omega

/-! ## The C -/

private def v (x : String) : MicroCExpr := .varRef x
private def eq (a b : String) : MicroCExpr := .binOp .eqOp (v a) (v b)
private def both (a b : MicroCExpr) : MicroCExpr := .binOp .land a b

def claimHolds : MicroCFunc where
  name := "writer_claim_holds"
  ret := .bool
  params := [("eh", .u32), ("el", .u32), ("o0", .u32), ("o1", .u32), ("o2", .u32), ("o3", .u32),
    ("sh", .u32), ("sl", .u32), ("p0", .u32), ("p1", .u32), ("p2", .u32), ("p3", .u32)]
  locals := []
  body := .return_ (some (both (eq "eh" "sh") (both (eq "el" "sl") (both (eq "o0" "p0")
    (both (eq "o1" "p1") (both (eq "o2" "p2") (eq "o3" "p3")))))))

def epochNextLow : MicroCFunc where
  name := "writer_epoch_next_low"
  ret := .u32
  params := [("low", .u32)]
  locals := []
  body := .return_ (some (.binOp .add (v "low") (.litU32 1)))

def epochNextHigh : MicroCFunc where
  name := "writer_epoch_next_high"
  ret := .u32
  params := [("high", .u32), ("low", .u32)]
  locals := []
  body := .ite (.binOp .eqOp (v "low") (.litU32 0xffffffff))
    (.return_ (some (.binOp .add (v "high") (.litU32 1))))
    (.return_ (some (v "high")))

theorem claimHolds_wf : WFFunc claimHolds := by decide
theorem epochNextLow_wf : WFFunc epochNextLow := by decide
theorem epochNextHigh_wf : WFFunc epochNextHigh := by decide

theorem claimHolds_roundtrip : parseMicroCFunc (microCFuncToString claimHolds) = some claimHolds :=
  master_func_roundtrip claimHolds claimHolds_wf
theorem epochNextLow_roundtrip : parseMicroCFunc (microCFuncToString epochNextLow) = some epochNextLow :=
  master_func_roundtrip epochNextLow epochNextLow_wf
theorem epochNextHigh_roundtrip : parseMicroCFunc (microCFuncToString epochNextHigh) = some epochNextHigh :=
  master_func_roundtrip epochNextHigh epochNextHigh_wf

/-! ## The C computes the specification, for every input -/

def Claim.args (c : Claim) : List Arg32 :=
  [word c.epochHigh, word c.epochLow, word c.owner0, word c.owner1, word c.owner2, word c.owner3]

theorem claimHolds_spec (a b : Claim) :
    evalFuncS32 1 claimHolds (a.args ++ b.args) = some (.b (holds a b), []) := by rfl

theorem epochNextLow_spec (low : UInt32) :
    evalFuncS32 1 epochNextLow [word low] = some (.w (nextLow low), []) := by rfl

theorem epochNextHigh_spec (high low : UInt32) :
    evalFuncS32 1 epochNextHigh [word high, word low] = some (.w (nextHigh high low), []) := by
  by_cases h : low = 0xffffffff
  · subst h; rfl
  · have e : (low == 4294967295) = false := by simpa using h
    simp [evalFuncS32, epochNextHigh, bindArgs, word, declareLocals, evalS32B, evalS32BAt, evalS32BExpr, v,
      nextHigh, h, e, readBufs, Store32.update, binOpS32]

def funcs : List MicroCFunc := [claimHolds, epochNextLow, epochNextHigh]

/-! ## The level: eight stored claims, each with every way to differ from it -/

private def bit (n : Nat) : UInt32 := UInt32.ofNat (2 ^ (n % 32))

private def holdsCall (a b : Claim) : Call := ⟨claimHolds, a.args ++ b.args, if holds a b then 1 else 0, []⟩

private def nextCalls (high low : UInt32) : List Call :=
  [⟨epochNextLow, [word low], nextLow low, []⟩, ⟨epochNextHigh, [word high, word low], nextHigh high low, []⟩]

/-- The claim against itself and against six neighbours that differ in one bit of one word, then the epochs around
    the carry out of the low word. `n` picks which bit. -/
private def problem (n : Nat) (c : Claim) : List Call :=
  [holdsCall c c,
   holdsCall c { c with epochHigh := c.epochHigh ^^^ bit n },
   holdsCall c { c with epochLow := c.epochLow ^^^ bit (n + 5) },
   holdsCall c { c with owner0 := c.owner0 ^^^ bit (n + 10) },
   holdsCall c { c with owner1 := c.owner1 ^^^ bit (n + 15) },
   holdsCall c { c with owner2 := c.owner2 ^^^ bit (n + 20) },
   holdsCall c { c with owner3 := c.owner3 ^^^ bit (n + 31) }] ++
  nextCalls c.epochHigh c.epochLow ++ nextCalls c.epochHigh 0xfffffffe ++ nextCalls c.epochHigh 0xffffffff ++
  nextCalls c.epochHigh 0

def level : Level where
  base := "writer_claim_gen"
  funcs := funcs
  problems := [
    ("no writer yet", problem 0 ⟨0, 0, 0, 0, 0, 0⟩),
    ("first writer", problem 1 ⟨0, 1, 0x9e3779b9, 0x7f4a7c15, 0xf39cc060, 0x5cedc834⟩),
    ("last epoch before the carry", problem 2 ⟨0, 0xffffffff, 1, 2, 3, 4⟩),
    ("first epoch after the carry", problem 3 ⟨1, 0, 4, 3, 2, 1⟩),
    ("sign bit of the low word", problem 4 ⟨7, 0x80000000, 0x80000000, 0, 0x80000000, 0⟩),
    ("sign bit of the epoch", problem 5 ⟨0x7fffffff, 0xffffffff, 0, 0x80000000, 0, 0x80000000⟩),
    ("words repeat", problem 6 ⟨5, 5, 5, 5, 5, 5⟩),
    ("owner all ones", problem 7 ⟨12, 34, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff⟩)]
  defects := [
    ("last owner word ignored", { claimHolds with
      body := .return_ (some (both (eq "eh" "sh") (both (eq "el" "sl") (both (eq "o0" "p0")
        (both (eq "o1" "p1") (eq "o2" "p2")))))) }),
    ("high epoch word ignored", { claimHolds with
      body := .return_ (some (both (eq "el" "sl") (both (eq "o0" "p0")
        (both (eq "o1" "p1") (both (eq "o2" "p2") (eq "o3" "p3")))))) }),
    ("carry missed", { epochNextHigh with body := .return_ (some (v "high")) }),
    ("carry one early", { epochNextHigh with
      body := .ite (.binOp .eqOp (v "low") (.litU32 0xfffffffe))
        (.return_ (some (.binOp .add (v "high") (.litU32 1)))) (.return_ (some (v "high"))) })]

end CodeGraph.WriterClaim
