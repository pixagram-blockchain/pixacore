
#include <hive/chain/util/reward.hpp>
#include <hive/chain/util/uint256.hpp>

#include <algorithm>
#include <limits>

namespace hive { namespace chain { namespace util {

PIXA_asset get_rshare_reward( const comment_reward_context& ctx )
{ try {
  FC_ASSERT( ctx.rshares > 0 );
  FC_ASSERT( ctx.total_reward_shares2 > 0 );

  u256 rf( ctx.total_reward_fund_pixa.get_amount() );
  u256 total_claims = to256( ctx.total_reward_shares2 );

  //idump( (ctx) );

  u256 claim = to256( evaluate_reward_curve( ctx.rshares.value, ctx.reward_curve, ctx.content_constant ) );
  claim = ( claim * ctx.reward_weight ) / HIVE_100_PERCENT;

  u256 payout_u256 = ( rf * claim ) / total_claims;
  FC_ASSERT( payout_u256 <= u256( uint64_t( std::numeric_limits<int64_t>::max() ) ) );
  PIXA_asset payout( static_cast< uint64_t >( payout_u256 ) );

  if( is_comment_payout_dust( ctx.current_pixa_price, payout ) )
    payout = PIXA_asset( 0 );

  PIXA_asset max_pixa = to_pixa( ctx.current_pixa_price, ctx.max_pxs );

  payout = std::min( payout, max_pixa );

  return payout;
} FC_CAPTURE_AND_RETHROW( (ctx) ) }

uint128_t evaluate_reward_curve( const uint128_t& rshares, const protocol::curve_id& curve, const uint128_t& var1 )
{
  uint128_t result = 0;

  switch( curve )
  {
    case protocol::quadratic:
      {
        const uint128_t& content_constant = var1;
        uint128_t rshares_plus_s = rshares + content_constant;
        result = rshares_plus_s * rshares_plus_s - content_constant * content_constant;
      }
      break;
    case protocol::bounded_curation:
      {
        const uint128_t& content_constant = var1;
        uint128_t two_alpha = content_constant * 2;
        result = fc::to_uint128( fc::uint128_low_bits(rshares), 0 ) / ( two_alpha + rshares );
      }
      break;
    case protocol::linear:
      result = rshares;
      break;
    case protocol::square_root:
      result = fc::uint128_approx_sqrt( rshares );
      break;
    case protocol::convergent_linear:
      {
        const uint128_t& s = var1;
        result = ( ( rshares + s ) * ( rshares + s ) - s * s ) / ( rshares + 4 * s );
      }
      break;
    case protocol::convergent_square_root:
      {
        const uint128_t& s = var1;
        result = rshares / fc::uint128_approx_sqrt( rshares + 2 * s );
      }
      break;
    case protocol::capped_quadratic:
      {
        // Steem's first curve, r * ( r + 2s ), with 2s = PIXA_REWARD_FLOOR of the ceiling, and never
        // more than r * ceiling; divided by the ceiling, so that the claim is in rshares like the
        // claims it replaces. A vote is worth the floor on the smallest post, more with every vote
        // the post has, and 1 from ( 100% - floor ) of the ceiling on. No ceiling yet: linear.
        const uint128_t& ceiling = var1;
        if( ceiling == 0 )
          result = rshares;
        else
        {
          const uint128_t floor = ( ceiling * PIXA_REWARD_FLOOR ) / HIVE_100_PERCENT;
          const uint128_t per_vote = std::min( rshares + floor, ceiling );
          const u256 claim = ( to256( rshares ) * to256( per_vote ) ) / to256( ceiling ); // at most rshares
          const u256 low_bits( std::numeric_limits< uint64_t >::max() );
          result = fc::to_uint128( u256( claim >> 64 ).convert_to< uint64_t >(), u256( claim & low_bits ).convert_to< uint64_t >() );
        }
      }
      break;
  }

  return result;
}

} } } // hive::chain::util
