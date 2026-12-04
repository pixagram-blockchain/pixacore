# HF32: native NFTs, the voting bar and the author reward curve

Hardfork 32 has no activation time yet: `HIVE_HARDFORK_1_32_TIME` keeps the far-future default,
like HF31, which has to be scheduled no later than HF32 (`database::init_hardforks` refuses a
schedule that puts HF32 first). Both are compiled into every build (`HIVE_NUM_HARDFORKS` is 32).

## Native NFTs

`nft_operation` (37) mints a root post as an NFT with 1 to 10,000 copies for 1.000 PXS per copy,
burned, and lists, unlists, buys and transfers its copies; edition 0 is the reserve, the copies
that never left the author, offered at one price. See [devs/operations/37_nft.md](devs/operations/37_nft.md).

## The voting bar

| | Until HF32 | From HF32 |
|---|---|---|
| Full vote | 2% of the bar (`vote_power_reserve_rate` 10) | 3% of the bar (rate 5) |
| Refill (voting and downvote bars) | 5 days, 20% a day | 576,000 s = 6 days 16 hours, 15% a day |
| Delegation return | 432,000 s (5 days) | 604,800 s (7 days) |
| Smallest vote, dust deduction, downvote pool, resource credit refill | unchanged | unchanged |

The refill time becomes the global property `voting_mana_regeneration_seconds`, read by
`util::update_manabar` (both bars) and by `hf20_vote_evaluator`; `get_dynamic_global_properties`
of `database_api` and `condenser_api` return it. `HIVE_VOTING_MANA_REGENERATION_SECONDS` stays
at 5 days for the pre-HF20 vote rule, for replay, and for `HIVE_RC_REGEN_TIME`.

At the fork block every account's bars are first brought up to date at the old rate, then the
three values are written: mana that accrued before the fork is credited at the rate it accrued
at. Delegations removed before the fork keep their return date. The resource credit price of
removing a delegation follows the return period in force (`count_resources` gets it from the
global properties), so it is unchanged before HF32 and covers 7 days after.

`condenser_api` computes the legacy `voting_power` field of accounts with the refill time in
force. Front ends that hard-code 2% or 5 days have to read `vote_power_reserve_rate` and
`voting_mana_regeneration_seconds` instead.

## The author reward curve

A post's claim on the reward fund changes from `convergent_linear` with a constant of 2,500 rshares,
which was linear in practice, to `root_cubic`:

    claim = sqrt( r ) * ( 1 + ( r / c )^3 )      r = net rshares, c = content_constant

| | Until HF32 | From HF32 |
|---|---|---|
| `author_reward_curve` | `convergent_linear` | `root_cubic` |
| `content_constant` | 2,500 rshares | 1,800,000,000 rshares (60,000 PXP of full votes at 3%) |
| `curation_reward_curve` and its constant | `convergent_square_root`, 2,500 | unchanged |
| `recent_claims` | claims of the old curve | converted at the fork block |

The target is four equal shares of the fund: the top 1% of posts, the next 9%, the next 23% and
the remaining 67%. Fitted on the 5,526 voted posts paid in the 15 days before block 2,620,771, the
curve gives 26.0 / 23.6 / 24.8 / 25.6%, against 10.5 / 37.3 / 35.7 / 16.6% for the linear curve.

- The claim is computed in whole numbers, in thousandths of the square root
  (`PIXA_ROOT_CUBIC_SCALE`), in 512 bits, and capped at the largest 128-bit value (`util/reward.cpp`).
- `recent_claims` is multiplied at the fork block by the claims of the posts waiting for their
  payout under the new curve over their claims under the old one, so no figure measured in advance
  is written into the code. With no post waiting it is left as it is.
- Curation weights passed the reward fund's `content_constant` to the curation curve. From HF32
  they pass `PIXA_CURATION_CONTENT_CONSTANT` (2,500), so the weight of a vote among the curators
  of a post is what it was.

Known limits:

- The fit was made on votes cast with the 2% bar. Posts already waiting at the fork carry rshares
  of that bar and are measured against a knee set for the 3% bar, so for the 7 days after the fork
  the largest of them claim less than the same votes cast after it would.
- How voters spread a bar that refills 15% a day changes the distribution of rshares, so the
  knee has to be reviewed once 15 days of payouts exist. Changing it takes another hardfork.
- Below the knee the curve is a square root: two posts with half the votes each claim about 41%
  more than one post with all of them. The 0.020 PXS payout floor and downvotes are what limit
  splitting. Above the knee each additional vote is worth more than the one before.
- Front ends that estimate a pending payout as rshares * reward_balance / recent_claims have to
  use the curve, or read `pending_payout` from `effective_comment_vote_operation`.

## Upgrading a node

The release changes the state layout (a field of the global properties, two NFT indexes), so a
node replays or loads a snapshot made by the new version. The blocks before the fork replay as
before.

## Tests

`tests/unit/tests/hf32_tests.cpp`: `reward_curve` (values of the curve, the cap, the fund before and
after the fork, the conversion of `recent_claims`), `voting_bar` (values before and after, the settling of a bar at
the fork, delegations returned before and after, the cost of a full and a 1% vote, the refill of a
day, a rejected vote, a downvote taking the pool then the bar) and the NFT cases, `reserve_offer`
included. `operation_tests.cpp` reads the refill time and the return period from the global
properties instead of the 5-day macro.
