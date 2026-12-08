# HF32: the author reward split

Hardfork 32 changes how the reward fund is divided between posts. It ships with the NFTs and the
voting bar (`hf32-nft-and-voting-bar.md`) and has no activation time yet.

| | Until HF32 | From HF32 |
|---|---|---|
| A post is paid | `claim * reward_balance / recent_claims` | the same formula, from each of the three slices it belongs to |
| `author_reward_curve`, `content_constant` | `convergent_linear`, 2,500 | unchanged |
| Curation | 40% of the payout, `convergent_square_root` | unchanged |
| Reward fund | one balance, one `recent_claims` | three slices, a third of the inflow each, and a ranking of recent posts |

## The rule

1. **Ranking.** Every post that cashes out with positive net rshares is added to a histogram by
   the logarithm of its rshares: 256 buckets, four per doubling. The histogram fades like
   `recent_claims` (15 days). It is the ranking of the posts cashed out recently.
2. **Edges.** Two edges are read from the histogram as it stood at the start of the block: the
   rshares above which 5% of the ranked posts lie, and 20%. Inside a bucket the posts are taken
   as evenly spread, so an edge moves smoothly.
3. **Slices.** The top slice belongs to the posts above the upper edge, the middle slice to those
   between the edges, the bottom slice to the rest. A post within half a doubling of an edge
   belongs to both slices in proportion to its distance from the edge, so crossing an edge is
   never a jump. Its claim is divided the same way.
4. **Shares.** What the fund receives each block is divided 1 : 1 : 1 between the slices. Each
   slice has its own balance and its own recent claims, and pays
   `balance * claim / recent claims of the slice`. A slice hands out its share and no more,
   however many votes its posts carry.
5. **Safeguard.** No slice pays more per claim than 125% of what the whole fund would pay
   (`reward_balance / recent_claims`). What a slice holds above that moves to the other slices
   before the payouts of the block. See below why.

The smallest payout (0.020 PXS), `max_accepted_payout`, beneficiaries and curation apply to the
sum, as before. The code is `libraries/chain/util/reward_slices.cpp` (the arithmetic),
`database::process_comment_cashout` (the block) and `database::apply_hardfork` (the fork block).
All of it is whole-number arithmetic; `doc/devs/reward_slices_reference.py` computes the same
values in Python.

Because the edges follow the ranking, they adapt by themselves to the 3% voting bar of the same
hardfork, which makes every vote 1.5 times larger in rshares.

## Parameters (`config.hpp`)

| Constant | Value | Meaning |
|---|---|---|
| `PIXA_REWARD_SLICE_EDGE_UPPER`, `_LOWER` | 5%, 20% | ranked posts above each edge |
| `PIXA_REWARD_SLICE_SHARE_TOP`, `_MIDDLE`, `_BOTTOM` | 1, 1, 1 | how the inflow is divided |
| `PIXA_REWARD_SLICE_EDGE_WIDTH` | 1024 (one doubling) | width of a soft edge |
| `PIXA_REWARD_SLICE_MAX_BOOST` | 125% | the safeguard |
| `PIXA_REWARD_HISTOGRAM_BUCKETS`, `_BUCKET_WIDTH` | 256, 256 | four buckets per doubling, 64 doublings |

Changing any of them takes a hardfork.

## What it does on real payouts

The figures below replay the 7,003 posts that cashed out with votes in the 15 days before block
2,738,967 (8 December 2026, 71.5 M PXP of votes), eight times over so that the fund reaches its
steady state, with the rules of the node in whole numbers. The smallest payout was left out.

Share of the fund by rank of the post:

| | Top 1% | 1–5% | 5–10% | 10–20% | 20–40% | 40–100% |
|---|---|---|---|---|---|---|
| Until HF32 | 10.7 | 22.2 | 17.7 | 21.7 | 18.3 | 9.5 |
| From HF32 | 10.8 | 21.8 | 15.8 | 19.5 | 20.8 | 11.2 |

The edges settle at 45,000 and 16,200 PXP of votes. The slices pay 1.01, 0.86 and 1.18 times what
the whole fund pays per claim, so the safeguard moves nothing.

## The safeguard, and what it costs

Every post with a vote counts in the ranking, and a post costs its author next to nothing. Posts
with almost no votes therefore move the edges: with enough of them, every real post is "in the
top 5%" and the two other slices, two thirds of the fund, hold only the votes of whoever made
them. Without a limit, on the same data:

| Attack | Without the safeguard | With it (125%) |
|---|---|---|
| 2% of all votes split over 4,863 posts of 300 PXP | paid 2.20 times its votes | 1.25 times |
| The same, plus 28,000 posts of 10 PXP | 12.2 times; real posts keep 67% of the fund | 1.25 times; 97% |
| 140,000 posts of 10 PXP (1.9% of all votes) | 66.7% of the fund | 2.2% |

The limit is also the most that the posts below a whale are shielded by, because both are the
same thing: a slice whose posts carry few votes for its share. The value is a choice between the
two, made here on the side of caution:

| Limit | A whale with 25% / 50% / 71% of all votes, on one post, is paid | Splitting votes over many posts pays at most |
|---|---|---|
| none | 17.1% / 24.9% / 29.2% | no bound (12 times and more) |
| 300% | 17.1% / 25.8% / 45.6% | 2.85 times |
| 200% | 17.1% / 33.6% / 55.1% | 2 times |
| 150% | 18.3% / 39.9% / 60.9% | 1.5 times |
| **125%** | 21.3% / 44.2% / 64.5% | 1.25 times |
| until HF32 | 24.8% / 48.3% / 68.5% | 1 time |

## State and API

`reward_fund_object` gains `slice_balances`, `slice_recent_claims` and `ranked_posts` (the
histogram), 2,128 bytes in all. The state layout changes, as it already does in this release.
`reward_balance` and `recent_claims` keep their meaning: the balances of the slices are a ledger
of `reward_balance` and add up to it after every block.

`database_api.get_reward_funds` adds, per fund:

- `slice_balances`, `slice_recent_claims`: three values, the top slice first;
- `slice_edges`: the net rshares at the two edges, the upper one first;
- `ranked_posts`: the number of posts in the ranking.

A front end can estimate a pending payout as before, `rshares * reward_balance /
recent_claims`: the payout is at most 125% of that. `pending_payout` of
`effective_comment_vote_operation` is still that estimate. For a closer one, see the reference
model.

## The fork block

`apply_hardfork( HIVE_HARDFORK_1_32 )` ranks the posts waiting for their payout with the votes
they have, divides `reward_balance` 1 : 1 : 1 and divides `recent_claims` between the slices as
the claims of those posts are divided. With no post waiting, `recent_claims` is divided like the
balance. From the next block on, posts are paid from the slices.

## Known limits

- Splitting votes over many small posts pays up to 25% more. Until HF32 it pays nothing more.
- The shield against a whale is limited in the same way (table above).
- Across an edge, pay rises with votes as long as the slice below pays at most 1.5 times what the
  slice above pays per claim. With the figures above (1.01 / 0.86 / 1.18) it does everywhere; if a
  slice came to pay more than that, a post just above the edge could be paid less than one just
  below it.
- The ranking starts from the posts waiting at the fork, whose votes are not final. It holds only
  paid-out posts after 15 days.
- Not modelled in the figures: the smallest payout, downvotes, and voters changing what they do.

## Tests

`tests/unit/tests/hf32_tests.cpp`, case `reward_slices`: the arithmetic against the reference
model, then a chain with two posts through the fork block, the blocks after it, a payout and a
fund changed by hand.
