
#include <hive/chain/util/reward.hpp>
#include <hive/chain/util/uint256.hpp>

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
    case protocol::root_cubic:
      {
        // sqrt( r ) * ( 1 + ( r / c )^3 ), counted in 1/PIXA_ROOT_CUBIC_SCALE (see config.hpp).
        // Whole numbers only: root = floor( sqrt( r * scale^2 ) ), claim = root + root * r^3 / c^3,
        // multiplied before it is divided. With r and c below 2^128 the largest intermediate,
        // root * r^3, stays below 2^458, so 512 bits never overflow. A claim that does not fit
        // 128 bits is capped at the largest one; that takes far more rshares than all stake can cast.
        const u512 r( to256( rshares ) );
        const u512 c( to256( var1 ) );
        const u512 root = boost::multiprecision::sqrt( u512( r * PIXA_ROOT_CUBIC_SCALE * PIXA_ROOT_CUBIC_SCALE ) );
        u512 claim = root;
        if( c > 0 )
          claim += ( root * r * r * r ) / ( c * c * c );
        const u512 low_bits( std::numeric_limits< uint64_t >::max() );
        const u512 largest = ( u512( 1 ) << 128 ) - 1;
        if( claim > largest )
          claim = largest;
        result = fc::to_uint128( u512( claim >> 64 ).convert_to< uint64_t >(), u512( claim & low_bits ).convert_to< uint64_t >() );
      }
      break;
  }

  return result;
}

} } } // hive::chain::util
