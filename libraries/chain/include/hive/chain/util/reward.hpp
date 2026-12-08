#pragma once

#include <hive/chain/util/asset.hpp>
#include <hive/chain/util/reward_slices.hpp>

#include <hive/protocol/asset.hpp>
#include <hive/protocol/config.hpp>
#include <hive/protocol/types.hpp>
#include <hive/protocol/misc_utilities.hpp>

#include <fc/reflect/reflect.hpp>

#include <fc/uint128.hpp>

namespace hive { namespace chain { namespace util {

using hive::protocol::share_type;
using hive::protocol::PXS_asset;
using hive::protocol::PIXA_asset;
using hive::protocol::PXS_price;

using fc::uint128_t;

struct comment_reward_context
{
  share_type         rshares;
  uint16_t           reward_weight = 0;
  PXS_asset          max_pxs;
  uint128_t          total_reward_shares2 = 0;
  PIXA_asset         total_reward_fund_pixa;
  PXS_price          current_pixa_price;
  protocol::curve_id reward_curve = protocol::quadratic;
  uint128_t          content_constant = HIVE_CONTENT_CONSTANT_HF0;

  // Hardfork 32: the reward comes from the slices of the fund (reward_slices.hpp). While sliced is
  // set, total_reward_shares2 and total_reward_fund_pixa are not read; the three values below are
  // the same for every post paid in a block.
  bool                 sliced = false;
  reward_slice_edges   slice_edges;     // where the slices meet, by the ranking at the start of the block
  reward_slice_claims  slice_claims;    // recent claims of each slice, the posts of this block included
  reward_slice_amounts slice_balance;   // what each slice holds before the payouts of this block
};

PIXA_asset get_rshare_reward( const comment_reward_context& ctx );

/**
 * The reward of a post by the slice it comes from, when ctx.sliced is set: its claim divided
 * between the slices by its rank, each part paid from the balance of its slice. All zero when the
 * sum is below the smallest payout; brought down in proportion when it is above max_pxs.
 * get_rshare_reward returns the sum.
 */
reward_slice_amounts get_sliced_rshare_reward( const comment_reward_context& ctx );

inline uint128_t get_content_constant_s()
{
  return HIVE_CONTENT_CONSTANT_HF0; // looking good for posters
}

uint128_t evaluate_reward_curve( const uint128_t& rshares, const protocol::curve_id& curve = protocol::quadratic, const uint128_t& var1 = HIVE_CONTENT_CONSTANT_HF0 );

inline bool is_comment_payout_dust( const PXS_price& p, const PIXA_asset& pixa_payout )
{
  return to_pxs( p, pixa_payout ) < HIVE_MIN_PAYOUT_PXS;
}

} } } // hive::chain::util

FC_REFLECT( hive::chain::util::comment_reward_context,
  (rshares)
  (reward_weight)
  (max_pxs)
  (total_reward_shares2)
  (total_reward_fund_pixa)
  (current_pixa_price)
  (reward_curve)
  (content_constant)
  (sliced)
  (slice_edges)
  (slice_claims)
  (slice_balance)
  )
