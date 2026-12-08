#pragma once

#include <hive/protocol/config.hpp>

#include <fc/int_array.hpp>
#include <fc/uint128.hpp>

#include <cstdint>

/**
 * Pixagram HF32: the author reward split.
 *
 * The reward fund is kept as PIXA_REWARD_SLICES slices, each with a fixed share of what the fund
 * receives and its own recent claims. The posts that cashed out with votes in the last 15 days are
 * ranked by their net rshares: the top slice belongs to the highest ranked, the last one to the
 * rest. Inside a slice a post is paid in proportion to its claim, as the whole fund paid before.
 * So a slice hands out its share, however many votes its posts carry; rebalance_reward_slices
 * limits how far the pay per claim of a slice may then rise above that of the whole fund.
 *
 * The chain pays posts one block at a time and never sees a full ranking. It keeps a histogram of
 * the posts cashed out recently, by the logarithm of their rshares, which fades at the rate of
 * recent_claims; the edges between slices are read from it. A post close to an edge belongs to
 * both of its slices, in proportion to its distance from the edge (a soft edge), so that crossing
 * an edge is never a jump.
 *
 * Everything here is whole-number arithmetic and depends only on its arguments. The reference
 * model in doc/devs/reward_slices_reference.py computes the same values.
 */
namespace hive { namespace chain { namespace util {

using fc::uint128_t;

/// PIXA (satoshis) per slice, the top slice first
typedef fc::int_array< int64_t, PIXA_REWARD_SLICES > reward_slice_amounts;
/// claims per slice
typedef fc::int_array< uint128_t, PIXA_REWARD_SLICES > reward_slice_claims;
/// the part of a post in each slice, in 1 / PIXA_REWARD_WEIGHT_UNIT; the parts add up to the unit
typedef fc::int_array< uint32_t, PIXA_REWARD_SLICES > reward_slice_weights;
/// the positions of the edges between slices, the upper edge first
typedef fc::int_array< uint32_t, PIXA_REWARD_SLICES - 1 > reward_slice_edges;
/// posts cashed out recently, by bucket of position; one post is PIXA_REWARD_HISTOGRAM_POST
typedef fc::int_array< uint64_t, PIXA_REWARD_HISTOGRAM_BUCKETS > reward_histogram;

/// the position above every post: where the edges are while no post is ranked
constexpr uint32_t reward_position_end = PIXA_REWARD_HISTOGRAM_BUCKETS * PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH;

/**
 * The position of a post on the scale of its rshares: PIXA_REWARD_POSITION_UNIT times the whole
 * part of log2( rshares ), plus the ten bits below the leading one. It rises with rshares without
 * a step, and by PIXA_REWARD_POSITION_UNIT every time rshares double. rshares has to be positive.
 */
uint32_t get_reward_position( int64_t rshares );

/// The fewest rshares that reach a position. For APIs: the edge between two slices in rshares.
int64_t get_rshares_at_reward_position( uint32_t position );

/// The bucket of the histogram a post falls in.
inline uint32_t get_reward_bucket( int64_t rshares )
{
  return get_reward_position( rshares ) / PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH;
}

/// value less elapsed / decay_time of itself: the fading of recent_claims.
uint128_t decay_reward_claims( const uint128_t& value, int64_t elapsed_seconds, int64_t decay_seconds );

/// Fades every bucket like recent_claims.
void decay_reward_histogram( reward_histogram& histogram, int64_t elapsed_seconds, int64_t decay_seconds );

/// The number of ranked posts, in PIXA_REWARD_HISTOGRAM_POST.
uint128_t count_ranked_posts( const reward_histogram& histogram );

/**
 * The position above which above_percent (in HIVE_1_PERCENT / 100) of the ranked posts lie. Inside
 * the bucket where the count is reached the posts are taken as evenly spread, so the edge moves
 * smoothly as the histogram does. reward_position_end while no post is ranked.
 */
uint32_t get_reward_edge( const reward_histogram& histogram, uint16_t above_percent );

/// Both edges, with PIXA_REWARD_SLICE_EDGE_UPPER and PIXA_REWARD_SLICE_EDGE_LOWER.
reward_slice_edges get_reward_slice_edges( const reward_histogram& histogram );

/**
 * The part of a post in each slice. Across an edge the part above it grows from nothing to all in
 * PIXA_REWARD_SLICE_EDGE_WIDTH positions, half of them on either side of the edge.
 */
reward_slice_weights get_reward_slice_weights( int64_t rshares, const reward_slice_edges& edges );

/// A claim divided between the slices by the weights; the parts add up to the claim.
reward_slice_claims split_reward_claim( const uint128_t& claim, const reward_slice_weights& weights );

/**
 * Makes the slices add up to the balance of the fund. PIXA the fund received since they last did
 * is divided by PIXA_REWARD_SLICE_SHARE_*; what rounding leaves goes to the last slice.
 */
void settle_reward_slices( reward_slice_amounts& balances, int64_t fund_balance );

/**
 * No slice pays more per claim than PIXA_REWARD_SLICE_MAX_BOOST of what the whole fund would pay
 * for it: slice j keeps at most boost * B * C_j / C, with B and C the balance and the claims of
 * all slices. What a slice holds above that moves to the slices with room, by their shares. With
 * claims in one slice only, that slice holds everything.
 */
void rebalance_reward_slices( reward_slice_amounts& balances, const reward_slice_claims& claims );

/// What a post takes from each slice: the balance of the slice times its part of the slice's claims.
reward_slice_amounts get_reward_from_slices( const reward_slice_claims& post_claims,
  const reward_slice_amounts& balances, const reward_slice_claims& claims );

/// The sum of the slices.
int64_t sum_reward_slices( const reward_slice_amounts& amounts );

/// Brings parts down to new_total, which is at most their sum, in proportion and to the satoshi.
void scale_reward_slices( reward_slice_amounts& parts, int64_t new_total );

/// claims divided in proportion to pattern, or by the shares of the slices if pattern is empty.
reward_slice_claims divide_reward_claims( const uint128_t& claims, const reward_slice_claims& pattern );

} } } // hive::chain::util
