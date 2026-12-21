# Property tests

The role's pure code is tested with [contract-witness-cpp](https://github.com/V-Sekai-fire/contract-witness-cpp). Run
them with `nix develop .#lean --command contrib/codegraph/properties/run.sh`.

- A property is tried on eight input shapes, with 3,000 inputs for each. A shape is chosen for the situation it creates.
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

Not covered: anything that uses Flow, which simulation tests, and thresholds whose product passes 2^32.
