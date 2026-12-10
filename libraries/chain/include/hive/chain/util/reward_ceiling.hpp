#pragma once

#include <hive/protocol/config.hpp>

#include <fc/int_array.hpp>
#include <fc/uint128.hpp>

#include <cstdint>

/**
 * Pixagram HF31: the ceiling of the author reward curve (curve_id::capped_quadratic).
 *
 * The curve is the first one Steem had, claim = r * ( r + 2s ): a vote is worth more the more
 * votes its post has. Here it is bounded on both sides. A vote is never worth more than the
 * ceiling, so a single account cannot take the fund by piling its votes on one post, and never
 * less than PIXA_REWARD_FLOOR of the ceiling. See evaluate_reward_curve for the formula.
 *
 * The ceiling is not a constant, which would have to be set again whenever the chain grows. It
 * follows the level: the size of a post, in net rshares, above which PIXA_REWARD_ANCHOR_SHARE of
 * the votes of the last 15 days sit. The level is read from a histogram of those votes by the
 * logarithm of the size of their post, which fades like recent_claims. Posts with next to no
 * votes carry next to no weight in it, and a single post counts for at most
 * PIXA_REWARD_ANCHOR_POST_LIMIT levels, so neither many empty posts nor one huge post move it.
 *
 * Everything here is whole-number arithmetic and depends only on its arguments. The reference
 * model in doc/devs/reward_ceiling_reference.py computes the same values.
 */
namespace hive { namespace chain { namespace util {

using fc::uint128_t;

/// votes (net rshares) of the posts cashed out recently, by bucket of the position of the post
typedef fc::int_array< uint128_t, PIXA_REWARD_HISTOGRAM_BUCKETS > vote_histogram;

/**
 * The position of a post on the scale of its rshares: PIXA_REWARD_POSITION_UNIT times the whole
 * part of log2( rshares ), plus the ten bits below the leading one. It rises with rshares without
 * a step, and by PIXA_REWARD_POSITION_UNIT every time rshares double. rshares has to be positive.
 */
uint32_t get_reward_position( int64_t rshares );

/// The fewest rshares that reach a position.
int64_t get_rshares_at_reward_position( uint32_t position );

/// Fades every bucket by elapsed / decay_time of itself, like recent_claims, but rounded up: a
/// bucket nobody adds to is empty after decay_time, however little it holds.
void decay_vote_histogram( vote_histogram& votes, int64_t elapsed_seconds, int64_t decay_seconds );

/// All votes in the histogram.
uint128_t count_recent_votes( const vote_histogram& votes );

/**
 * The level: the rshares of a post above which PIXA_REWARD_ANCHOR_SHARE of the votes in the
 * histogram sit. Inside the bucket where that share is reached the votes are taken as evenly
 * spread, so the level moves smoothly. Zero while the histogram is empty.
 */
int64_t get_vote_level( const vote_histogram& votes );

/// The ceiling of the author curve for a level: PIXA_REWARD_CEILING of it. Zero for no level.
uint128_t get_reward_ceiling( int64_t level );

/**
 * A post that cashes out joins the histogram with its votes, counted for at most
 * PIXA_REWARD_ANCHOR_POST_LIMIT times the level (all of them while there is no level).
 */
void add_recent_votes( vote_histogram& votes, int64_t rshares, int64_t level );

} } } // hive::chain::util
