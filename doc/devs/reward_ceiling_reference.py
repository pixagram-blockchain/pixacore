"""Reference model of the author reward curve of hardfork 31 (doc/hf31-reward-curve.md).

Whole-number arithmetic only, written to match libraries/chain/util/reward_ceiling.cpp and the
capped_quadratic case of evaluate_reward_curve step for step. The expected values of the
reward_ceiling case in tests/unit/tests/hf31_pixa_tests.cpp come from this file. A front end can use
claim() with the fund's author_reward_ceiling to estimate a payout:
payout = claim * reward_balance / recent_claims.
"""

from __future__ import annotations

POSITION_UNIT = 1024  # positions per doubling of rshares
BUCKET_WIDTH = 256  # a histogram bucket is a quarter of a doubling
BUCKETS = 256  # 64 doublings

# config.hpp
ANCHOR_SHARE = 5000  # the level has this much of the recent votes above it, in 1/10000
ANCHOR_POST_LIMIT = 4  # a post counts in the histogram for at most this many times the level
CEILING = 29000  # the ceiling, in 1/10000 of the level
FLOOR = 3000  # what a vote on the smallest post is worth, in 1/10000 of the ceiling


def position(rshares):
    """1024 * floor(log2 r) plus the ten bits under the leading one: rises with r without a step."""
    assert 0 < rshares < (1 << 63)
    e = rshares.bit_length() - 1
    below = (rshares >> (e - 10)) & 1023 if e >= 10 else (rshares << (10 - e)) & 1023
    return e * POSITION_UNIT + below


def rshares_at(pos):
    """The fewest rshares that reach a position."""
    if pos >= BUCKETS * BUCKET_WIDTH:
        return (1 << 63) - 1
    e, below = divmod(pos, POSITION_UNIT)
    return min((((POSITION_UNIT + below) << e) + POSITION_UNIT - 1) >> 10, (1 << 63) - 1)


def decay(value, elapsed, decay_time):
    """value less elapsed / decay_time of itself (rounded up), like recent_claims."""
    if elapsed <= 0:
        return value
    if elapsed > decay_time:
        return 0
    return value - -(-(value * elapsed) // decay_time)  # rounded up: an idle bucket empties in decay_time


def level(votes):
    """The post size (rshares) above which ANCHOR_SHARE of the recent votes sit; 0 while empty."""
    total = sum(votes)
    if total == 0:
        return 0
    target = (total * ANCHOR_SHARE) // 10000
    above = 0
    for b in range(BUCKETS - 1, -1, -1):
        h = votes[b]
        if h == 0:
            continue
        if above + h >= target:
            return rshares_at((b + 1) * BUCKET_WIDTH - (BUCKET_WIDTH * (target - above)) // h)
        above += h
    return 0


def ceiling(lvl):
    return (lvl * CEILING) // 10000


def add_votes(votes, rshares, lvl):
    """A post that cashes out joins the histogram with its votes, at most ANCHOR_POST_LIMIT levels."""
    votes[position(rshares) // BUCKET_WIDTH] += min(rshares, ANCHOR_POST_LIMIT * lvl) if lvl else rshares


def claim(rshares, cap):
    """capped_quadratic: Steem's first curve, r * ( r + 2s ), with 2s = FLOOR of the ceiling, never
    more than r * ceiling; in units of rshares. A vote is worth FLOOR on the smallest post, grows with
    the votes of the post and is worth 1 from ( 1 - FLOOR ) * ceiling on."""
    if cap == 0:
        return rshares
    return (rshares * min(rshares + (cap * FLOOR) // 10000, cap)) // cap
