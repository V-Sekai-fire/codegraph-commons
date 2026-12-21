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

## 2026-12-21: worker count kernel

- **Level:** `scale_gen`. Each problem is a pool shape (count, thresholds, range) tried on both sides of both
  thresholds, at the ends of the range, and with no load.
- **Defects found:** off by one at the upper threshold 8/8, shrinks on the current count 8/8, grows past the limit 8/8.
- **Result:** new, 8/8. Kept. Proved for every input: the C equals its specification, the count stays in range, a load
  between the thresholds changes nothing, too much load adds a worker whenever one is allowed, and removing a worker
  never overloads the rest.

## 2026-12-21: shard placement kernel

- **Level:** `place_gen`. Each problem is a worker list (2 to 64 workers, reversed, one lost, small ids, large ids) and
  40 shards.
- **First run:** the C passed 8/8, but the level was not calibrated: a wrong shift in the last mixing step was found
  0/8. That step changes only the low bits of a score, so it almost never changes which score is highest.
- **Change:** removed the step, and planted the wrong shift in the step before it.
- **Defects found:** wrong shift 8/8, picks the lowest score 8/8, always the last worker 8/8.
- **Result:** 8/8, calibrated. Kept. Proved on the specification: the choice is always a listed worker, and it does not
  depend on the list's order or on losing any other worker.
- **Not proved:** that the C loop equals the specification. The level tests it.
- **Spread:** with 2,000 shards per worker on average, the least and most loaded of 64 workers got 1,901 and 2,095
  (chi-squared 70.2 on 63 degrees of freedom), as random placement would give.

## Property tests for the three kernels

**Tried:** the kernels, compiled as C, against C++ models written from their rules. Success was set beforehand: no property
falsified on any shape, and every planted defect caught on 8 of 8 shapes.

**Result:** the kernels passed. On the first run that finished, three planted defects were caught on fewer than 8 shapes,
and one generator was wrong. All were faults in the tests:

- `claim_last_word_ordered`: only the stored claim was ever changed, so with an owner of zeros the defect could not show.
  Either claim is now changed.
- `scale_adds_one`: with at most two workers, doubling and adding one agree. That shape now allows four.
- `place_moves_on_loss`: with two workers, losing one leaves no choice. That shape now has four.
- `a floor of four` could draw a range whose maximum was below its minimum.

After that, every planted defect was caught 8 of 8. **Kept.** No threshold changed.

**Not measured:** thresholds whose product with the worker count passes 2^32.

## Property tests for the worker pool

**Tried:** the manager's decisions as a class without Flow, against simulated fleets. Success as above.

**Result:** the pool passed at once. Two planted defects were not caught everywhere: `pool_never_replaces` still recruited
into an empty pool, and `pool_flaps` needs a load between the thresholds, which the `overloaded` shape hardly ever drew.
The first was planted differently and the shape's peak load lowered. Both were then caught 8 of 8.

A third, `pool_forgets`, showed a gap in a property: it skipped workers that a new manager had told to stop, which is the
failure it is there to find. It now counts them. **Kept.**

## Scaling levels, not yet run

Written before the first run. A problem is solved when the pools reach the wanted size within 90 seconds, every request is
answered correctly within 30, no worker is started needlessly, and two runs end in the same state. Each level has a control
that turns off one protection by knob, which must be caught 8 of 8. Run with `contrib/codegraph/frontier/scaling.py`.

## Order of work: Gall's law

Scaling and failover were written before any server from this repository had run. They stay in the tree, switched off: the
manager runs one server and one indexer by default. The scaling levels wait until a single server and a single indexer
answer a real question end to end.

## The stripped FoundationDB runs

**Success, set beforehand:** `CycleTest` on eight seeds, each run twice with buggify and ending in the same state, and a
real one-process database that takes a write and returns it.

**Result:** 8 of 8, and the database answered. Built with `nix build`. **Kept** as the base for the manager.

## One server and one indexer, not yet run

**Success, set beforehand:** the `steady` level. One server and one indexer start, every request for 30 seconds is
answered correctly, and no worker comes or goes. Its control disables the role. On a real cluster, the traces show the
manager and both workers.

## The manager runs

**Success, set beforehand:** `CodeGraphGate` on eight seeds, each run twice with buggify and ending in the same state, and
its control, with the role disabled, failing on all eight.

**Result:** 8 of 8 on the first run, and the control was caught 8 of 8, each time because no writer appeared. **Kept.**

## One server and one indexer run

**First run:** stopped early. Seeds 4 and 8 never started: the simulator drew a database in two regions, and the level gives
it one datacenter. **Change:** `generateFearless = false`.

**Second run:** 7 of 8. On seed 5 the tester's own random failures killed the machine of the only server. The manager had a
new one running seven seconds later, which is right, but this level requires that nobody comes or goes. **Change:**
`runFailureWorkloads = false`, since the levels that need a failure make their own.

**Third run:** 8 of 8, and the control was caught 8 of 8. On a real cluster of four processes the traces show the manager, one server and one indexer.
**Kept.** Both faults were in the test's setup, so no code of the role changed.

**Not measured:** the levels that grow, shrink and lose workers.
