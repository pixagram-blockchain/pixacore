
#include <hive/chain/util/reward_ceiling.hpp>
#include <hive/chain/util/uint256.hpp>

#include <algorithm>
#include <limits>

namespace hive { namespace chain { namespace util {

static_assert( PIXA_REWARD_POSITION_UNIT == 1024, "get_reward_position reads ten bits below the leading one" );
static_assert( PIXA_REWARD_HISTOGRAM_BUCKETS * PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH == 64 * PIXA_REWARD_POSITION_UNIT,
  "The histogram has to cover every position of a 64-bit number" );
static_assert( PIXA_REWARD_ANCHOR_SHARE > 0 && PIXA_REWARD_ANCHOR_SHARE < HIVE_100_PERCENT, "The level has votes on both sides" );
static_assert( PIXA_REWARD_ANCHOR_POST_LIMIT >= 1, "A post at the level counts in full" );
static_assert( PIXA_REWARD_FLOOR > 0 && PIXA_REWARD_FLOOR < HIVE_100_PERCENT, "The floor is a part of the ceiling" );
static_assert( PIXA_REWARD_CEILING > 0, "The ceiling is a multiple of the level" );

uint32_t get_reward_position( int64_t rshares )
{
  FC_ASSERT( rshares > 0, "Only a post with positive rshares has a position" );
  const uint64_t r = uint64_t( rshares );
  const uint32_t exponent = fc::uint128_find_msb( r );
  const uint64_t below = exponent >= 10 ? ( r >> ( exponent - 10 ) ) & 1023 : ( r << ( 10 - exponent ) ) & 1023;
  return exponent * PIXA_REWARD_POSITION_UNIT + uint32_t( below );
}

int64_t get_rshares_at_reward_position( uint32_t position )
{
  const int64_t most = std::numeric_limits< int64_t >::max();
  if( position >= PIXA_REWARD_HISTOGRAM_BUCKETS * PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH )
    return most;
  const uint32_t exponent = position / PIXA_REWARD_POSITION_UNIT;
  const uint32_t below = position % PIXA_REWARD_POSITION_UNIT;
  // the smallest r with ( r * 1024 ) >> exponent at least 1024 + below
  const uint128_t r = ( ( uint128_t( PIXA_REWARD_POSITION_UNIT + below ) << exponent ) + ( PIXA_REWARD_POSITION_UNIT - 1 ) ) >> 10;
  return r > uint128_t( uint64_t( most ) ) ? most : int64_t( uint64_t( r ) );
}

namespace {

/// a * b / c with the product in 256 bits, rounded down or up; the result has to fit 128 bits
uint128_t mul_div( const uint128_t& a, const uint128_t& b, const uint128_t& c, bool round_up = false )
{
  const u256 product = to256( a ) * to256( b );
  const u256 result = ( round_up ? product + to256( c ) - 1 : product ) / to256( c );
  FC_ASSERT( result <= to256( fc::uint128_max_value() ), "A sum of votes does not fit 128 bits" );
  const u256 low_bits( std::numeric_limits< uint64_t >::max() );
  return fc::to_uint128( u256( result >> 64 ).convert_to< uint64_t >(), u256( result & low_bits ).convert_to< uint64_t >() );
}

} // namespace

void decay_vote_histogram( vote_histogram& votes, int64_t elapsed_seconds, int64_t decay_seconds )
{
  if( elapsed_seconds <= 0 )
    return;
  for( uint32_t b = 0; b < PIXA_REWARD_HISTOGRAM_BUCKETS; ++b )
  {
    if( elapsed_seconds > decay_seconds )
      votes[ b ] = 0;
    else if( votes[ b ] > 0 )
    {
      // rounded up, so that a bucket nobody adds to is empty after decay_seconds, however little it holds
      votes[ b ] -= mul_div( votes[ b ], uint64_t( elapsed_seconds ), uint64_t( decay_seconds ), true );
    }
  }
}

uint128_t count_recent_votes( const vote_histogram& votes )
{
  uint128_t total = 0;
  for( uint32_t b = 0; b < PIXA_REWARD_HISTOGRAM_BUCKETS; ++b )
    total += votes[ b ];
  return total;
}

int64_t get_vote_level( const vote_histogram& votes )
{
  const uint128_t total = count_recent_votes( votes );
  if( total == 0 )
    return 0;

  const uint128_t target = mul_div( total, PIXA_REWARD_ANCHOR_SHARE, HIVE_100_PERCENT );
  uint128_t above = 0;
  for( uint32_t b = PIXA_REWARD_HISTOGRAM_BUCKETS; b-- > 0; )
  {
    const uint128_t here = votes[ b ];
    if( here == 0 )
      continue;
    if( above + here >= target )
    {
      // the level is inside this bucket: ( target - above ) / here of it lies above the level
      const uint128_t inside = mul_div( PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH, target - above, here );
      return get_rshares_at_reward_position( ( b + 1 ) * PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH - uint32_t( fc::uint128_to_uint64( inside ) ) );
    }
    above += here;
  }
  return 0; // not reached: the buckets add up to total, which is at least target
}

uint128_t get_reward_ceiling( int64_t level )
{
  if( level <= 0 )
    return 0;
  return ( uint128_t( uint64_t( level ) ) * PIXA_REWARD_CEILING ) / HIVE_100_PERCENT;
}

void add_recent_votes( vote_histogram& votes, int64_t rshares, int64_t level )
{
  // Written the other way round than in get_reward_position: the build gives every assertion of the
  // chain library an id made from the text of its condition, and refuses two that read the same.
  FC_ASSERT( 0 < rshares, "Only a post with positive rshares is counted" );
  uint128_t counted = uint64_t( rshares );
  if( level > 0 )
    counted = std::min( counted, uint128_t( uint64_t( level ) ) * PIXA_REWARD_ANCHOR_POST_LIMIT );
  votes[ get_reward_position( rshares ) / PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH ] += counted;
}

} } } // hive::chain::util
