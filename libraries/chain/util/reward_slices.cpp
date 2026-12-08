
#include <hive/chain/util/reward_slices.hpp>
#include <hive/chain/util/uint256.hpp>

#include <algorithm>
#include <limits>

namespace hive { namespace chain { namespace util {

static_assert( PIXA_REWARD_SLICES == 3, "The edges and the shares below are written for three slices" );
static_assert( PIXA_REWARD_POSITION_UNIT == 1024, "get_reward_position reads ten bits below the leading one" );
static_assert( PIXA_REWARD_HISTOGRAM_BUCKETS * PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH == 64 * PIXA_REWARD_POSITION_UNIT,
  "The histogram has to cover every position of a 64-bit number" );
static_assert( PIXA_REWARD_SLICE_EDGE_WIDTH > 0, "A soft edge has a width" );
static_assert( PIXA_REWARD_SLICE_EDGE_UPPER <= PIXA_REWARD_SLICE_EDGE_LOWER && PIXA_REWARD_SLICE_EDGE_LOWER <= HIVE_100_PERCENT,
  "The upper edge has fewer posts above it than the lower one" );
static_assert( PIXA_REWARD_SLICE_SHARE_TOP + PIXA_REWARD_SLICE_SHARE_MIDDLE + PIXA_REWARD_SLICE_SHARE_BOTTOM > 0,
  "The fund has to go somewhere" );
static_assert( PIXA_REWARD_SLICE_MAX_BOOST >= HIVE_100_PERCENT, "Below 100% the slices could not hold the whole fund" );

namespace {

const uint64_t slice_shares[ PIXA_REWARD_SLICES ] =
  { PIXA_REWARD_SLICE_SHARE_TOP, PIXA_REWARD_SLICE_SHARE_MIDDLE, PIXA_REWARD_SLICE_SHARE_BOTTOM };
const uint64_t all_shares = PIXA_REWARD_SLICE_SHARE_TOP + PIXA_REWARD_SLICE_SHARE_MIDDLE + PIXA_REWARD_SLICE_SHARE_BOTTOM;

uint128_t to128( const u256& value )
{
  FC_ASSERT( value <= to256( fc::uint128_max_value() ), "A claim does not fit 128 bits" );
  const u256 low_bits( std::numeric_limits< uint64_t >::max() );
  return fc::to_uint128( u256( value >> 64 ).convert_to< uint64_t >(), u256( value & low_bits ).convert_to< uint64_t >() );
}

int64_t to_amount( const u256& value )
{
  FC_ASSERT( value <= u256( uint64_t( std::numeric_limits< int64_t >::max() ) ), "An amount does not fit 63 bits" );
  return int64_t( value.convert_to< uint64_t >() );
}

/// a * b / c, with the product in 256 bits
u256 mul_div( const uint128_t& a, const uint128_t& b, const uint128_t& c )
{
  return ( to256( a ) * to256( b ) ) / to256( c );
}

/// the part of a post at position that lies above edge, in 1 / PIXA_REWARD_WEIGHT_UNIT
uint32_t part_above( uint32_t position, uint32_t edge )
{
  const int64_t low = int64_t( edge ) - PIXA_REWARD_SLICE_EDGE_WIDTH / 2;
  const int64_t offset = int64_t( position ) - low;
  if( offset <= 0 )
    return 0;
  if( offset >= PIXA_REWARD_SLICE_EDGE_WIDTH )
    return PIXA_REWARD_WEIGHT_UNIT;
  return uint32_t( ( offset * PIXA_REWARD_WEIGHT_UNIT ) / PIXA_REWARD_SLICE_EDGE_WIDTH );
}

} // namespace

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
  if( position >= reward_position_end )
    return most;
  const uint32_t exponent = position / PIXA_REWARD_POSITION_UNIT;
  const uint32_t below = position % PIXA_REWARD_POSITION_UNIT;
  // the smallest r with ( r * 1024 ) >> exponent at least 1024 + below
  const uint128_t r = ( ( uint128_t( PIXA_REWARD_POSITION_UNIT + below ) << exponent ) + ( PIXA_REWARD_POSITION_UNIT - 1 ) ) >> 10;
  return r > uint128_t( uint64_t( most ) ) ? most : int64_t( uint64_t( r ) );
}

uint128_t decay_reward_claims( const uint128_t& value, int64_t elapsed_seconds, int64_t decay_seconds )
{
  if( elapsed_seconds <= 0 )
    return value;
  if( elapsed_seconds > decay_seconds )
    return 0;
  return value - to128( mul_div( value, uint128_t( uint64_t( elapsed_seconds ) ), uint128_t( uint64_t( decay_seconds ) ) ) );
}

void decay_reward_histogram( reward_histogram& histogram, int64_t elapsed_seconds, int64_t decay_seconds )
{
  if( elapsed_seconds <= 0 )
    return;
  for( uint32_t b = 0; b < PIXA_REWARD_HISTOGRAM_BUCKETS; ++b )
  {
    if( elapsed_seconds > decay_seconds )
      histogram[ b ] = 0;
    else
      histogram[ b ] -= uint64_t( ( uint128_t( histogram[ b ] ) * uint64_t( elapsed_seconds ) ) / uint64_t( decay_seconds ) );
  }
}

uint128_t count_ranked_posts( const reward_histogram& histogram )
{
  uint128_t total = 0;
  for( uint32_t b = 0; b < PIXA_REWARD_HISTOGRAM_BUCKETS; ++b )
    total += histogram[ b ];
  return total;
}

uint32_t get_reward_edge( const reward_histogram& histogram, uint16_t above_percent )
{
  const uint128_t total = count_ranked_posts( histogram );
  if( total == 0 )
    return reward_position_end;

  // total is below 2^72 and the percent below 2^14
  const uint128_t target = ( total * above_percent ) / HIVE_100_PERCENT;
  uint128_t above = 0;
  for( uint32_t b = PIXA_REWARD_HISTOGRAM_BUCKETS; b-- > 0; )
  {
    const uint128_t posts = histogram[ b ];
    if( posts == 0 )
      continue;
    if( above + posts >= target )
    {
      // the edge is inside this bucket: ( target - above ) / posts of it lies above the edge
      const uint128_t inside = ( uint128_t( PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH ) * ( target - above ) ) / posts;
      return ( b + 1 ) * PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH - uint32_t( uint64_t( inside ) );
    }
    above += posts;
  }
  return 0; // not reached: the buckets add up to total, which is at least target
}

reward_slice_edges get_reward_slice_edges( const reward_histogram& histogram )
{
  reward_slice_edges edges;
  edges[ 0 ] = get_reward_edge( histogram, PIXA_REWARD_SLICE_EDGE_UPPER );
  edges[ 1 ] = get_reward_edge( histogram, PIXA_REWARD_SLICE_EDGE_LOWER );
  return edges;
}

reward_slice_weights get_reward_slice_weights( int64_t rshares, const reward_slice_edges& edges )
{
  const uint32_t position = get_reward_position( rshares );
  reward_slice_weights weights;
  uint32_t above_previous = 0;
  for( uint32_t edge = 0; edge + 1 < PIXA_REWARD_SLICES; ++edge )
  {
    // a lower edge has at least as much of the post above it as the edge over it
    const uint32_t above = std::max( above_previous, part_above( position, edges[ edge ] ) );
    weights[ edge ] = above - above_previous;
    above_previous = above;
  }
  weights[ PIXA_REWARD_SLICES - 1 ] = PIXA_REWARD_WEIGHT_UNIT - above_previous;
  return weights;
}

reward_slice_claims split_reward_claim( const uint128_t& claim, const reward_slice_weights& weights )
{
  reward_slice_claims parts;
  uint128_t given = 0;
  for( uint32_t j = 0; j + 1 < PIXA_REWARD_SLICES; ++j )
  {
    parts[ j ] = to128( mul_div( claim, weights[ j ], PIXA_REWARD_WEIGHT_UNIT ) );
    given += parts[ j ];
  }
  parts[ PIXA_REWARD_SLICES - 1 ] = claim - given;
  return parts;
}

int64_t sum_reward_slices( const reward_slice_amounts& amounts )
{
  int64_t total = 0;
  for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
    total += amounts[ j ];
  return total;
}

void settle_reward_slices( reward_slice_amounts& balances, int64_t fund_balance )
{
  FC_ASSERT( fund_balance >= 0, "The reward fund cannot owe" );
  int64_t held = sum_reward_slices( balances );
  if( held > fund_balance )
  {
    // The fund lost PIXA outside of a payout. Nothing in consensus does that (unit tests set the
    // balance by hand); every slice gives up in proportion so that the ledger stays whole.
    for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
      balances[ j ] = to_amount( mul_div( uint64_t( balances[ j ] ), uint64_t( fund_balance ), uint64_t( held ) ) );
    held = sum_reward_slices( balances );
  }

  const int64_t fresh = fund_balance - held;
  if( fresh > 0 )
  {
    int64_t given = 0;
    for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
    {
      const int64_t part = to_amount( mul_div( uint64_t( fresh ), slice_shares[ j ], all_shares ) );
      balances[ j ] += part;
      given += part;
    }
    balances[ PIXA_REWARD_SLICES - 1 ] += fresh - given;
  }
}

void rebalance_reward_slices( reward_slice_amounts& balances, const reward_slice_claims& claims )
{
  const int64_t total = sum_reward_slices( balances );
  u256 all_claims = 0;
  for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
    all_claims += to256( claims[ j ] );
  if( total <= 0 || all_claims == 0 )
    return;

  // the most each slice may hold
  int64_t cap[ PIXA_REWARD_SLICES ];
  for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
  {
    const u256 most = ( u256( uint64_t( total ) ) * to256( claims[ j ] ) * PIXA_REWARD_SLICE_MAX_BOOST ) / ( all_claims * HIVE_100_PERCENT );
    cap[ j ] = most >= u256( uint64_t( total ) ) ? total : to_amount( most );
  }

  int64_t excess = 0;
  for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
  {
    if( balances[ j ] > cap[ j ] )
    {
      excess += balances[ j ] - cap[ j ];
      balances[ j ] = cap[ j ];
    }
  }

  // What was taken goes to the slices with room, by their shares. A slice filled on the way hands
  // the rest on, so this takes at most one round per slice.
  for( uint32_t round = 0; round < PIXA_REWARD_SLICES && excess > 0; ++round )
  {
    uint64_t open_shares = 0;
    for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
      if( balances[ j ] < cap[ j ] )
        open_shares += slice_shares[ j ];
    if( open_shares == 0 )
      break;

    bool open[ PIXA_REWARD_SLICES ];
    for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
      open[ j ] = balances[ j ] < cap[ j ];

    int64_t left = excess;
    for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
    {
      if( !open[ j ] )
        continue;
      const int64_t part = std::min( to_amount( mul_div( uint64_t( excess ), slice_shares[ j ], open_shares ) ), cap[ j ] - balances[ j ] );
      balances[ j ] += part;
      left -= part;
    }
    // the satoshis lost to rounding
    for( uint32_t j = 0; j < PIXA_REWARD_SLICES && left > 0; ++j )
    {
      if( !open[ j ] )
        continue;
      const int64_t part = std::min( left, cap[ j ] - balances[ j ] );
      balances[ j ] += part;
      left -= part;
    }
    excess = left;
  }

  // every slice at its cap: only rounding can leave a few satoshis, which stay in the last slice
  if( excess > 0 )
    balances[ PIXA_REWARD_SLICES - 1 ] += excess;
}

reward_slice_amounts get_reward_from_slices( const reward_slice_claims& post_claims,
  const reward_slice_amounts& balances, const reward_slice_claims& claims )
{
  reward_slice_amounts reward;
  for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
  {
    if( claims[ j ] == 0 || post_claims[ j ] == 0 || balances[ j ] <= 0 )
      reward[ j ] = 0;
    else
      reward[ j ] = to_amount( mul_div( uint64_t( balances[ j ] ), post_claims[ j ], claims[ j ] ) );
  }
  return reward;
}

void scale_reward_slices( reward_slice_amounts& parts, int64_t new_total )
{
  const int64_t old_total = sum_reward_slices( parts );
  FC_ASSERT( new_total >= 0 && new_total <= old_total, "Parts can only be scaled down",
    ("new_total", new_total)("old_total", old_total) );
  if( new_total == old_total )
    return;

  reward_slice_amounts scaled;
  int64_t left = new_total;
  for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
  {
    scaled[ j ] = to_amount( mul_div( uint64_t( parts[ j ] ), uint64_t( new_total ), uint64_t( old_total ) ) );
    left -= scaled[ j ];
  }
  for( uint32_t j = 0; j < PIXA_REWARD_SLICES && left > 0; ++j )
  {
    const int64_t add = std::min( left, parts[ j ] - scaled[ j ] );
    scaled[ j ] += add;
    left -= add;
  }
  parts = scaled;
}

reward_slice_claims divide_reward_claims( const uint128_t& claims, const reward_slice_claims& pattern )
{
  u256 all_pattern = 0;
  for( uint32_t j = 0; j < PIXA_REWARD_SLICES; ++j )
    all_pattern += to256( pattern[ j ] );

  reward_slice_claims parts;
  uint128_t given = 0;
  for( uint32_t j = 0; j + 1 < PIXA_REWARD_SLICES; ++j )
  {
    if( all_pattern == 0 )
      parts[ j ] = to128( mul_div( claims, slice_shares[ j ], all_shares ) );
    else
      parts[ j ] = to128( ( to256( claims ) * to256( pattern[ j ] ) ) / all_pattern );
    given += parts[ j ];
  }
  parts[ PIXA_REWARD_SLICES - 1 ] = claims - given;
  return parts;
}

} } } // hive::chain::util
