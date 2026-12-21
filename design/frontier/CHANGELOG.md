# Frontier changelog

Each entry says what was tried, how many of a level's eight problems passed before and after, and whether the change
was kept. A level is *calibrated* when every planted defect fails all eight problems, and *solved* when it is
calibrated and the real code passes all eight. Regret is `1[s >= 1] - s/8`, where `s` is the number that pass.

## 2026-12-21: writer fence kernel

- **Level:** `writer_claim_gen`. The problems are eight stored claims: no writer yet, the first writer, both sides of
  the carry out of the low epoch word, both sign bits, repeated words, and an owner of all ones. Each is compared with
  itself and with a one-bit change in every word, and its epoch is increased across the carry.
- **Success:** Trust-Lean's evaluator agrees with the specification, and the C compiled with ASan and UBSan returns
  what the specification says on every call.
- **Defects found:** last owner word ignored 8/8, high epoch word ignored 8/8, carry missed 8/8, carry one early 8/8.
- **Result:** new, 8/8. Kept. Each function is also proved equal to its specification for every input.
- **Check on the check:** a hand edit to the committed C fails `check-kernels.sh`.
- **Not measured:** the role that calls the kernel has been compiled but not run.
