# Property tests

The role's pure code is tested with [contract-witness-cpp](https://github.com/V-Sekai-fire/contract-witness-cpp). Run
them with `nix develop .#lean --command contrib/codegraph/properties/run.sh`.

- A property is tried on eight input shapes, with 3,000 inputs for each unless noted. A shape is chosen for the situation it creates.
- Models are written from the documented rule, not from the code.
- A planted build is the same test linked with a copy of the code that has one defect. It passes only if the named
  property reports a counterexample on all eight shapes, so a crash or another property failing does not count.
- The last test in each file shows that every shape reaches each outcome.
- A run in which any input was skipped fails.
- The seeds are fixed. The real code then runs once more on a new seed, which is printed.

| Test | Property | Planted builds |
|---|---|---|
| `test_writer_claim` | A claim holds exactly for the stored claim | `claim_last_word_ordered`, `claim_high_epoch_ordered` |
| | The next epoch is one more, as a 64-bit number | `epoch_carry_missed`, `epoch_carry_early` |
| `test_scale` | The count follows the written rule | `scale_grows_at_threshold`, `scale_adds_one` |
| | It stays in range | `scale_past_limit` |
| | Under a constant load it settles | `scale_shrinks_on_current` |
| `test_place` | The choice follows the written rule | `place_wrong_shift`, `place_skips_last` |
| | The worker is one of those listed | `place_unlisted` |
| | The order of the list does not matter | `place_order_matters` |
| | Losing another worker moves nothing | `place_moves_on_loss` |
| `test_pool` | Never more than the most workers, nor fewer than the least for long | `pool_lists_twice`, `pool_never_replaces` |
| | A dead worker leaves the list | `pool_keeps_dead` |
| | A listed worker is not told to stop | `pool_stops_listed` |
| | A leaving worker drains first | `pool_no_drain` |
| | A new manager waits before it recruits | `pool_no_grace` |
| | A new manager keeps the running workers | `pool_forgets` |
| | A constant load settles | `pool_flaps` |
| | A slot belongs to one worker | `pool_shares_slot` |

`test_pool` uses 300 scenarios of 60 seconds for each shape, since each one is a whole run of a pool.

Not covered: anything that uses Flow, which simulation tests, and thresholds whose product passes 2^32.
