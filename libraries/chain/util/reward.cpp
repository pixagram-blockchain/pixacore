
#include <hive/chain/util/reward.hpp>
#include <hive/chain/util/uint256.hpp>

namespace hive { namespace chain { namespace util {

reward_slice_amounts get_sliced_rshare_reward( const comment_reward_context& ctx )
{ try {
  FC_ASSERT( ctx.rshares > 0 );
  FC_ASSERT( ctx.sliced );

  uint128_t claim = evaluate_reward_curve( ctx.rshares.value, ctx.reward_curve, ctx.content_constant );
  claim = ( claim * ctx.reward_weight ) / HIVE_100_PERCENT;

  const reward_slice_weights weights = get_reward_slice_weights( ctx.rshares.value, ctx.slice_edges );
  reward_slice_amounts reward = get_reward_from_slices( split_reward_claim( claim, weights ), ctx.slice_balance, ctx.slice_claims );

  PIXA_asset payout( sum_reward_slices( reward ) );
  if( is_comment_payout_dust( ctx.current_pixa_price, payout ) )
    return reward_slice_amounts();

  PIXA_asset max_pixa = to_pixa( ctx.current_pixa_price, ctx.max_pxs );
  if( payout > max_pixa )
    scale_reward_slices( reward, max_pixa.get_amount() );

  return reward;
} FC_CAPTURE_AND_RETHROW( (ctx) ) }

PIXA_asset get_rshare_reward( const comment_reward_context& ctx )
{ try {
  FC_ASSERT( ctx.rshares > 0 );
  if( ctx.sliced )
    return PIXA_asset( sum_reward_slices( get_sliced_rshare_reward( ctx ) ) );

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
  }

  return result;
}

} } } // hive::chain::util
