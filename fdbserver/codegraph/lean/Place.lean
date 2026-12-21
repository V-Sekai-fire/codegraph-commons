import Level

/-!
# Which worker holds a shard

Every process works this out alone from the same worker list, so there is no assignment table to store or to hand over.
Each worker gets a score for the shard and the highest score wins (rendezvous hashing). Losing a worker therefore moves
only the shards it held.
-/

namespace CodeGraph.Place
open TrustLean

def score (shard worker : UInt32) : UInt32 :=
  let a := shard ^^^ (worker * 0x9e3779b1)
  let b := (a ^^^ (a >>> 16)) * 0x85ebca6b
  (b ^^^ (b >>> 13)) * 0xc2b2ae35

/-- Workers in order of preference for a shard: by score, then by id, so that two never tie. -/
def key (shard worker : UInt32) : Nat := (score shard worker).toNat * 2 ^ 32 + worker.toNat

def better (shard a b : UInt32) : UInt32 := if key shard a < key shard b then b else a

/-- The worker for `shard` among `first :: rest`. -/
def pick (shard first : UInt32) (rest : List UInt32) : UInt32 := rest.foldl (better shard) first

/-! ## What it guarantees -/

theorem key_injective (shard a b : UInt32) (h : key shard a = key shard b) : a = b := by
  have := a.toNat_lt; have := b.toNat_lt
  unfold key at h
  apply UInt32.toNat_inj.mp; omega

/-- The shard goes to a worker in the list. -/
theorem pick_mem (shard first : UInt32) (rest : List UInt32) : pick shard first rest ∈ first :: rest := by
  induction rest generalizing first with
  | nil => simp [pick]
  | cons x xs ih =>
    have h := ih (better shard first x)
    have e : pick shard first (x :: xs) = pick shard (better shard first x) xs := rfl
    rw [e]
    simp only [List.mem_cons] at h ⊢
    rcases h with h | h
    · rw [h]; unfold better; split <;> simp
    · exact .inr (.inr h)

/-- No worker in the list is preferred to the chosen one. -/
theorem pick_max (shard first : UInt32) (rest : List UInt32) :
    ∀ w ∈ first :: rest, key shard w ≤ key shard (pick shard first rest) := by
  induction rest generalizing first with
  | nil => simp [pick]
  | cons x xs ih =>
    have h := ih (better shard first x)
    have e : pick shard first (x :: xs) = pick shard (better shard first x) xs := rfl
    rw [e]
    have top := h (better shard first x) (by simp)
    have both : key shard first ≤ key shard (better shard first x) ∧ key shard x ≤ key shard (better shard first x) := by
      unfold better; split <;> omega
    intro w hw
    simp only [List.mem_cons] at hw
    rcases hw with hw | hw | hw
    · subst hw; omega
    · subst hw; omega
    · exact h w (by simp [hw])

/-- Any list that still has the chosen worker, and nothing new, chooses it again: order does not matter, and losing
    other workers moves nothing. -/
theorem pick_stable (shard first : UInt32) (rest : List UInt32) (first' : UInt32) (rest' : List UInt32)
    (still : pick shard first rest ∈ first' :: rest') (subset : ∀ w ∈ first' :: rest', w ∈ first :: rest) :
    pick shard first' rest' = pick shard first rest := by
  apply key_injective shard
  have a := pick_max shard first' rest' _ still
  have b := pick_max shard first rest _ (subset _ (pick_mem shard first' rest'))
  omega

/-! ## The C -/

private def v (x : String) : MicroCExpr := .varRef x
private def k (n : UInt32) : MicroCExpr := .litU32 n
private def bin (op : MicroCBinOp) (a b : MicroCExpr) : MicroCExpr := .binOp op a b

private def seqs : List MicroCStmt → MicroCStmt
  | [] => .skip
  | [s] => s
  | s :: rest => .seq s (seqs rest)

/-- `h = h ^ (h >> n)` -/
private def fold (n : UInt32) : MicroCStmt := .assign "h" (bin .bxor (v "h") (bin .bshr (v "h") (k n)))

private def withParts (second : UInt32) (preferred : MicroCExpr) : MicroCFunc where
  name := "place_pick"
  ret := .u32
  params := [("shard", .u32), ("count", .u32), ("workers", .ptrU32)]
  locals := [("i", .u32), ("w", .u32), ("h", .u32), ("best", .u32), ("best_h", .u32)]
  body := seqs [
    .assign "i" (k 0),
    .assign "best" (k 0),
    .assign "best_h" (k 0),
    .while_ (bin .ltOp (v "i") (v "count")) (seqs [
      .load "w" (v "workers") (v "i"),
      .assign "h" (bin .bxor (v "shard") (bin .mul (v "w") (k 0x9e3779b1))),
      fold 16, .assign "h" (bin .mul (v "h") (k 0x85ebca6b)),
      fold second, .assign "h" (bin .mul (v "h") (k 0xc2b2ae35)),
      .ite preferred (.seq (.assign "best" (v "w")) (.assign "best_h" (v "h"))) .skip,
      .assign "i" (bin .add (v "i") (k 1))]),
    .return_ (some (v "best"))]

/-- Worker 0 is the "none yet" value, so ids must not be 0. The first worker still wins: any score beats 0, and with
    score 0 its id does. -/
private def prefer : MicroCExpr :=
  bin .lor (bin .ltOp (v "best_h") (v "h")) (bin .land (bin .eqOp (v "best_h") (v "h")) (bin .ltOp (v "best") (v "w")))

def placePick : MicroCFunc := withParts 13 prefer

theorem placePick_wf : WFFunc placePick := by decide
theorem placePick_roundtrip : parseMicroCFunc (microCFuncToString placePick) = some placePick :=
  master_func_roundtrip placePick placePick_wf

/-! ## The level

The loop is not proved equal to `pick`; the calls below test it. -/

private def call (shard : UInt32) (workers : List UInt32) : Call :=
  ⟨placePick, [word shard, word (UInt32.ofNat workers.length), .buf workers],
    match workers with
    | [] => 0
    | first :: rest => pick shard first rest, [workers]⟩

/-- `n` distinct ids, never 0. -/
private def ids (seed : UInt32) (n : Nat) : List UInt32 :=
  (List.range n).map fun i => (seed + UInt32.ofNat i) * 0x9e3779b1 ||| 1

private def problem (workers : List UInt32) (shards : UInt32) : List Call :=
  (List.range 40).map fun i => call (shards + UInt32.ofNat i * 0x01000193) workers

def level : Level where
  base := "place_gen"
  funcs := [placePick]
  problems := [
    ("two workers", problem (ids 11 2) 1),
    ("three workers", problem (ids 12 3) 2),
    ("the same three reversed", problem (ids 12 3).reverse 2),
    ("five workers, one lost", problem ((ids 14 6).eraseIdx 2) 3),
    ("small ids", problem [1, 2, 3, 4, 5, 6, 7] 0),
    ("large ids", problem [0xffffffff, 0xfffffffe, 0x80000000, 0x7fffffff] 0xffffffff),
    ("sixteen workers", problem (ids 17 16) 5),
    ("sixty-four workers", problem (ids 18 64) 6)]
  defects := [
    ("wrong shift", withParts 12 prefer),
    ("picks the lowest score", withParts 13 (bin .lor (bin .eqOp (v "best") (k 0)) (bin .ltOp (v "h") (v "best_h")))),
    ("always the last worker", withParts 13 (.litBool true))]

end CodeGraph.Place
