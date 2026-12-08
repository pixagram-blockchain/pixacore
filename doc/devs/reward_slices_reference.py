"""Reference model of the author reward split of hardfork 32 (doc/hf32-reward-split.md).

Whole-number arithmetic only, written to match libraries/chain/util/reward_slices.cpp step for
step. The expected values of the reward_slices case in tests/unit/tests/hf32_tests.cpp come from
this file, and the two were compared on 20,000 pseudo-random cases when the code was written.
It is also a starting point for a front end or an indexer that wants to estimate a payout.
"""

SLICES = 3
LOG_UNIT = 1024                 # positions per octave of rshares
BUCKET_UNITS = 256              # a histogram bucket is a quarter octave
BUCKETS = 256                   # covers 64 octaves
POST_UNIT = 1 << 32             # one post in the histogram
WEIGHT_UNIT = 1024              # a post's membership of the slices sums to this
NO_EDGE = BUCKETS * BUCKET_UNITS  # above every post: the edge of an empty histogram

# defaults, see config.hpp
EDGE_BPS = (500, 2000)          # ranked posts above each edge, in 1/10000
SHARES = (1, 1, 1)              # weights of the fund shares, top slice first
EDGE_WIDTH = 1024               # width of a soft edge, one octave
MAX_BOOST = 12500               # a slice pays at most this many 1/10000 of the fund-wide rate


def log_position(rshares):
    """1024 * floor(log2 r) plus the ten bits under the leading one: continuous, rising with r."""
    assert 0 < rshares < (1 << 63)
    e = rshares.bit_length() - 1
    frac = (rshares >> (e - 10)) & 1023 if e >= 10 else (rshares << (10 - e)) & 1023
    return e * LOG_UNIT + frac


def position_to_rshares(pos):
    """Smallest rshares whose position is at least pos (inverse of log_position, for display)."""
    if pos <= 0:
        return 1
    if pos >= NO_EDGE:
        return (1 << 63) - 1
    e, frac = divmod(pos, LOG_UNIT)
    return min((((1024 + frac) << e) + 1023) >> 10, (1 << 63) - 1)


def decay(value, elapsed, decay_time):
    """value fades by elapsed / decay_time of itself, like recent_claims."""
    if elapsed > decay_time:
        return 0
    return value - (value * elapsed) // decay_time


def edge_position(hist, edge_bps):
    """Position above which edge_bps / 10000 of the ranked posts lie, by the histogram."""
    total = sum(hist)
    if total == 0:
        return NO_EDGE
    target = (total * edge_bps) // 10000
    above = 0
    for b in range(BUCKETS - 1, -1, -1):
        h = hist[b]
        if h == 0:
            continue
        if above + h >= target:
            # the edge is inside this bucket: ( target - above ) / h of it lies above the edge
            return (b + 1) * BUCKET_UNITS - (BUCKET_UNITS * (target - above)) // h
        above += h
    return 0


def edges(hist, edge_bps=EDGE_BPS):
    return tuple(edge_position(hist, bps) for bps in edge_bps)


def upper_weight(pos, edge, width=EDGE_WIDTH):
    """Share of a post at pos that belongs above the edge, in 1/WEIGHT_UNIT."""
    low = edge - width // 2
    if pos <= low:
        return 0
    if pos >= low + width:
        return WEIGHT_UNIT
    return ((pos - low) * WEIGHT_UNIT) // width


def weights(rshares, edge_pos, width=EDGE_WIDTH):
    """Membership of the three slices, top first; sums to WEIGHT_UNIT."""
    pos = log_position(rshares)
    w_a = upper_weight(pos, edge_pos[0], width)
    w_b = upper_weight(pos, edge_pos[1], width)
    if w_b < w_a:   # cannot happen while edge_pos[0] >= edge_pos[1]
        w_b = w_a
    return (w_a, w_b - w_a, WEIGHT_UNIT - w_b)


def split_claim(claim, w):
    c0 = (claim * w[0]) // WEIGHT_UNIT
    c1 = (claim * w[1]) // WEIGHT_UNIT
    return [c0, c1, claim - c0 - c1]


def assign(balances, amount, shares=SHARES):
    """Add amount to the slices by their shares; the rounding remainder goes to the last slice."""
    assert amount >= 0
    tot = sum(shares)
    given = 0
    for j in range(SLICES):
        part = (amount * shares[j]) // tot
        balances[j] += part
        given += part
    balances[SLICES - 1] += amount - given


def settle(balances, fund_balance, shares=SHARES):
    """Make the slices add up to the fund: new money is assigned by the shares."""
    have = sum(balances)
    if have > fund_balance:     # not reachable in consensus; keeps the ledger total-safe
        for j in range(SLICES):
            balances[j] = (balances[j] * fund_balance) // have
        have = sum(balances)
    if fund_balance > have:
        assign(balances, fund_balance - have, shares)


def rebalance(balances, claims, boost=MAX_BOOST, shares=SHARES):
    """No slice may pay more per claim than boost times the fund-wide rate.

    The most slice j may hold is boost * B * C_j / C (B, C: all slices). What a slice holds above
    that moves to the slices with room, by their shares.
    """
    total = sum(balances)
    all_claims = sum(claims)
    if total == 0 or all_claims == 0:
        return
    cap = [min(total, (total * claims[j] * boost) // (all_claims * 10000)) for j in range(SLICES)]
    excess = 0
    for j in range(SLICES):
        if balances[j] > cap[j]:
            excess += balances[j] - cap[j]
            balances[j] = cap[j]
    for _ in range(SLICES):
        if excess == 0:
            break
        room = [j for j in range(SLICES) if balances[j] < cap[j]]
        if not room:
            break
        tot = sum(shares[j] for j in room)
        left = excess
        for j in room:
            part = min((excess * shares[j]) // tot, cap[j] - balances[j])
            balances[j] += part
            left -= part
        for j in room:              # the satoshis lost to rounding
            if left == 0:
                break
            part = min(left, cap[j] - balances[j])
            balances[j] += part
            left -= part
        excess = left
    if excess:                      # every slice is at its cap: only by rounding
        balances[SLICES - 1] += excess


def divide_claims(claims, pattern, shares=SHARES):
    """claims divided in proportion to pattern, or by the shares if pattern is empty; exact sum."""
    tot = sum(pattern)
    parts = []
    for j in range(SLICES - 1):
        parts.append((claims * shares[j]) // sum(shares) if tot == 0 else (claims * pattern[j]) // tot)
    parts.append(claims - sum(parts))
    return parts


def slice_rewards(claim_parts, balances, claims):
    """What a post takes from each slice: balance * its claim / the slice's claims."""
    return [(balances[j] * claim_parts[j]) // claims[j] if claims[j] else 0 for j in range(SLICES)]


def scale_parts(parts, new_total):
    """Bring the parts down to new_total (at most their sum), in proportion; exact sum."""
    old = sum(parts)
    assert 0 <= new_total <= old
    if new_total == old:
        return list(parts)
    out = [(p * new_total) // old for p in parts]
    left = new_total - sum(out)
    for j in range(SLICES):
        if left == 0:
            break
        add = min(left, parts[j] - out[j])
        out[j] += add
        left -= add
    return out
