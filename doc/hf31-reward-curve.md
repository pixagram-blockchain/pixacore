# HF31: the author reward curve

Hardfork 31 changed how the reward fund is divided between posts. It came with the NFTs and the
voting bar (`hf31-nft-and-voting-bar.md`) and has been active on mainnet since block 3107583,
Monday, 21 December 2026 12:00:00 UTC.

| | Until HF31 | From HF31 |
|---|---|---|
| `author_reward_curve` | `convergent_linear` (every vote is worth the same) | `capped_quadratic` (a vote is worth more the more votes its post has, up to a ceiling) |
| What the curve is evaluated with | `content_constant`, 2,500 | `author_reward_ceiling`, which follows the votes of the last 15 days |
| A post is paid | `claim * reward_balance / recent_claims` | unchanged |
| Curation | 40% of the payout, `convergent_square_root`, `content_constant` 2,500 | unchanged |

## The rule

With `r` the net rshares of a post and `c` the ceiling:

```
claim = r * min( r + 3c / 10, c ) / c         (claim = r while c is 0)
```

This is the curve Steem started with in 2016, `r * ( r + 2s )`, with two bounds:

- **A floor.** `2s` is 30% of the ceiling, so a vote on the smallest post is worth 30% of a vote on
  the biggest one, not nothing.
- **A ceiling.** From 70% of `c` on, every vote counts in full, and no more than that. The first
  curve had no upper bound, so the account with the most votes took the fund by voting for itself;
  that is why Steem dropped it in 2017 (HF19, `linear`).

Between the two, pay per vote grows in a straight line with the votes of the post, from 30% of a
full vote to a full vote. The claim is divided by `c`, so it
stays in rshares like the claims it replaces.

The ceiling is not a constant. Every block:

1. **Votes.** A post that cashes out with positive net rshares is added to a histogram of votes by
   the logarithm of its rshares (256 buckets, four per doubling), with its rshares as weight. The
   histogram fades in 15 days, like `recent_claims`.
2. **Level.** The level is the size of a post above which half of those votes sit. Inside a bucket
   the votes are taken as evenly spread, so the level moves smoothly.
3. **Ceiling.** `c` is 290% of the level, read from the histogram as the previous block left it,
   so every post of a block is paid by the same curve.

Weighing by votes, not by posts, is what makes posts with next to no votes harmless: a million of
them do not move the level. A single post counts for at most four levels, so one huge post does
not move it either.

The code is `evaluate_reward_curve` in `libraries/chain/util/reward.cpp` (the curve),
`libraries/chain/util/reward_ceiling.cpp` (the histogram, the level and the ceiling),
`database::process_comment_cashout` (the block) and `database::apply_hardfork` (the fork block).
All of it is whole-number arithmetic; `doc/devs/reward_ceiling_reference.py` computes the same
values in Python.

## Parameters (`config.hpp`)

| Constant | Value | Meaning |
|---|---|---|
| `PIXA_REWARD_FLOOR` | 30% | what a vote on the smallest post is worth, of a vote at the ceiling |
| `PIXA_REWARD_CEILING` | 290% | the ceiling, of the level |
| `PIXA_REWARD_ANCHOR_SHARE` | 50% | recent votes on posts above the level |
| `PIXA_REWARD_ANCHOR_POST_LIMIT` | 4 | levels a single post counts for at most |
| `PIXA_REWARD_HISTOGRAM_BUCKETS`, `_BUCKET_WIDTH`, `PIXA_REWARD_POSITION_UNIT` | 256, 256, 1024 | four buckets per doubling, 64 doublings |

Changing any of them takes a hardfork.

The floor sets how the fund is divided between the best posts and the rest. On the replay below,
5% pays the top 3% of posts 45% of the fund and the bottom 80% of posts 8.5%; 30% pays them 34% and
16%; 60% pays them 26% and 22%. 30% is the value at which the top 3% receive a third.

## What it does on real payouts

The figures replay the 7,003 posts that cashed out with votes in the 15 days before block
2,738,967 (8 December 2026, 71.5 M PXP of votes), eight times over so that the fund reaches its
steady state, with the rule of the node in whole numbers. The smallest payout was left out.

The level settles at 29,900 PXP of votes and the ceiling at 86,800 PXP. A vote counts in full from
60,800 PXP on, which 153 of the 7,003 posts reach.

| Votes of the post (PXP) | 100 | 1,000 | 5,000 | 10,000 | 30,000 | 50,000 | 60,800 and more |
|---|---|---|---|---|---|---|---|
| A vote is worth | 30.1% | 31.2% | 35.8% | 41.5% | 64.6% | 87.6% | 100% |

Share of the fund by rank of the post:

| | Top 1% | 1–3% | 3–10% | 10–20% | 20–40% | 40–100% |
|---|---|---|---|---|---|---|
| Until HF31 | 10.7 | 12.5 | 27.3 | 21.7 | 18.3 | 9.5 |
| From HF31 | 15.9 | 18.4 | 31.5 | 18.2 | 11.5 | 4.6 |

The top 3% of posts receive 34.2% of the fund (23.2% until HF31), the next 17% receive 49.7%
(49.0%) and the other 80% receive 16.1% (27.8%). 603 posts are paid more than by the old rule.
The post at the 1% rank is paid 1.5 times what the old rule paid it, the one at 3% 1.4 times, at
10% the same, at 20% 0.7 times, and the median post 0.49 times.

## Large holders and cheap posts

| On the same data | Share of all votes | Share of the fund | |
|---|---|---|---|
| One account, all its votes on one post | 2% | 3.1% | 1.57 times its votes |
| | 10% | 14.7% | 1.47 times |
| | 25% | 33.0% | 1.32 times |
| | 50% | 58.1% | 1.16 times |
| One account, its votes on 20 posts | 10% | 14.4% | 1.44 times |
| Votes split over 4,863 posts of 300 PXP | 2% | 0.9% | 0.45 times |
| 140,000 posts of 10 PXP | 1.9% | 0.8% | 0.44 times |

A large holder who votes for its own post is paid about one and a half times its votes, where it
was paid once until HF31; under the first Steem curve, on the same data, 2% of the votes took 43.6% of
the fund and 10% took 95%. The ceiling is what bounds it: above the ceiling a vote is worth one
vote. Splitting votes over many small posts loses more than half, and empty posts do not move the
level. What is left to the chain is the downvote, whose pool is unchanged.

## State and API

`reward_fund_object` gains `author_reward_ceiling` and `recent_votes` (the histogram), 4,112 bytes.
The state layout changes, as it already does in this release. `content_constant` stays 2,500 and
stays the constant of the curation curve; `reward_fund_object::get_author_curve_constant()` returns
what the author curve is evaluated with.

`database_api.get_reward_funds` and `condenser_api.get_reward_fund` add `author_reward_ceiling`
(a string, like `recent_claims`; `"0"` before the hardfork), and `author_reward_curve` reads
`capped_quadratic`.

**A front end or an indexer that estimates a pending payout has to apply the curve.** The estimate
`rshares * reward_balance / recent_claims` is right only for a post at the ceiling and up to 3.3
times too high for a small one. With `c = author_reward_ceiling`:

```
claim  = c == 0 ? rshares : rshares * min( rshares + 3c / 10, c ) / c     (whole numbers, rounded down)
payout = claim * reward_balance / recent_claims                           (in PIXA, then at the feed price)
```

The node already does: `pending_payout` of `effective_comment_vote_operation` uses the curve.
Pixamind has no reward arithmetic of its own: it stores that figure as the post's pending payout,
so it follows without a change. The figure is refreshed when the post gets a vote, as before.

## The fork block

`apply_hardfork( HIVE_HARDFORK_1_31 )`:

1. reads the first ceiling from the posts waiting for their payout, with the votes they have at
   that block: once as they are, to find a level, then with the limit of four levels per post;
2. sets `author_reward_curve` to `capped_quadratic`;
3. converts `recent_claims` in the ratio of what those posts claim under the new curve and under
   the old one, so that the fund goes on paying out what it receives. With no post waiting, it is
   left as it is, and the ceiling is 0 until a post is paid.

Posts are paid by the new curve from the next block on, whenever they were written or voted.

## Known limits

- **It rewards piling on.** A vote on a post near the ceiling moves up to 3.3 times the reward of a
  vote on a post nobody has seen yet, for the author and, through the 40%, for the curators. That
  is the point of the curve, and it is also what makes a vote for one's own big post pay one and a
  half times. Downvotes are the only counterweight.
- **Most posts are paid less.** The median post is paid 0.49 times what it was paid until HF31.
  With the smallest payout of 0.020 PXS, at the price of the replay, 33% of the posts with votes
  are paid at all, down from 40%.
- **Whoever holds about half of all votes moves the level**, and with it the ceiling. Below that,
  the limit of four levels per post holds it.
- **The first two weeks.** The first ceiling is read from posts whose votes are not final, and the
  3% voting bar of the same hardfork makes every vote 1.5 times larger in rshares from the same
  block on. Until the histogram holds only posts paid after the fork (15 days), posts reach the
  ceiling more easily than later, so the curve is flatter than its steady state, not steeper.
- **Estimates made the old way are wrong** (see above). Pixamind needs no change, because it
  stores the node's estimate; a front end that computes its own has to apply the curve.
- Not modelled in the figures: the smallest payout, downvotes, and voters changing what they do.
  The replay pays votes from before the fork by the new rule; voters may vote differently under it.

## Tests

`tests/unit/tests/hf31_pixa_tests.cpp`, case `reward_ceiling`: the curve, the level and the histogram
against the reference model, then a chain with twelve posts through the fork block (first
ceiling, converted claims), their payout (every post paid in proportion to its claim, the
histogram after it) and a chain left without payouts for more than 15 days.
