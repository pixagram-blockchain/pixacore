#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

namespace hive { namespace plugins { namespace p2p { namespace detail {

struct downvote_input
{
  int64_t net_rshares = 0;
  int64_t previous_rshares = 0;
  int64_t cashout_time = 0;
  int64_t now = 0;
  int64_t effective_vests = 0;
  int64_t voting_mana = 0;
  int64_t downvote_mana = 0;
  uint32_t voting_last_update = 0;
  uint32_t downvote_last_update = 0;
  uint16_t downvote_pool_percent = 0;
  uint32_t vote_power_reserve_rate = 0;
  uint32_t voting_mana_regeneration_seconds = 576000;
  int64_t dust_rshares = 50000;
  uint32_t min_downvote_mana_basis_points = 100;
};

struct downvote_result
{
  bool allowed = false;
  std::string reason;
  int16_t weight = 0;
  int64_t target_rshares = 0;
  int64_t used_mana = 0;
  int64_t rshares = 0;
  int64_t new_net_rshares = 0;
  int64_t voting_mana = 0;
  int64_t downvote_mana = 0;
  int64_t max_downvote_mana = 0;
  int64_t remaining_downvote_mana = 0;
  int64_t downvote_mana_reserve = 0;
  int64_t cashout_time = 0;
};

inline int64_t regenerate_voter_mana( int64_t current, int64_t maximum, uint32_t last_update, int64_t now,
  uint32_t regeneration_seconds = 576000 )
{
  const int64_t elapsed = std::max<int64_t>( 0, now - last_update );
  const __int128 regenerated = static_cast<__int128>( current ) +
    static_cast<__int128>( elapsed ) * maximum / regeneration_seconds;
  return static_cast<int64_t>( std::min<__int128>( maximum, regenerated ) );
}

inline int64_t used_downvote_mana( int64_t weight, int64_t effective_vests, uint32_t reserve_rate,
  uint32_t regeneration_seconds = 576000 )
{
  const int64_t absolute_weight = std::abs( weight );
  const __int128 numerator = static_cast<__int128>( effective_vests ) * absolute_weight * 86400;
  const __int128 denominator = static_cast<__int128>( 10000 ) * reserve_rate * regeneration_seconds;
  return static_cast<int64_t>( ( numerator + denominator - 1 ) / denominator );
}

inline downvote_result calculate_zeroing_downvote( const downvote_input& input )
{
  downvote_result result;
  result.target_rshares = input.net_rshares - input.previous_rshares;
  result.cashout_time = input.cashout_time;
  if( input.net_rshares <= 0 )
  {
    result.reason = "rewards_already_zero";
    return result;
  }
  if( input.cashout_time <= input.now )
  {
    result.reason = "post_already_paid";
    return result;
  }
  if( input.effective_vests <= 0 )
  {
    result.reason = "no_voting_mana";
    return result;
  }
  if( input.vote_power_reserve_rate == 0 )
  {
    result.reason = "invalid_vote_power_reserve_rate";
    return result;
  }

  result.voting_mana = regenerate_voter_mana( input.voting_mana, input.effective_vests,
    input.voting_last_update, input.now, input.voting_mana_regeneration_seconds );
  result.max_downvote_mana = static_cast<int64_t>( static_cast<__int128>( input.effective_vests ) *
    input.downvote_pool_percent / 10000 );
  result.downvote_mana = input.downvote_pool_percent == 0 ? 0 : regenerate_voter_mana(
    input.downvote_mana, result.max_downvote_mana, input.downvote_last_update, input.now,
    input.voting_mana_regeneration_seconds );
  const int64_t cashout_delta = input.cashout_time - input.now;

  int low = 1;
  int high = 10000;
  while( low <= high )
  {
    const int weight = ( low + high ) / 2;
    const int64_t used = used_downvote_mana( weight, input.effective_vests, input.vote_power_reserve_rate,
      input.voting_mana_regeneration_seconds );
    const int64_t unscaled = used > input.dust_rshares ? used - input.dust_rshares : 0;
    const int64_t rshares = cashout_delta < 43200 ?
      static_cast<int64_t>( static_cast<__int128>( unscaled ) * cashout_delta / 43200 ) : unscaled;
    if( rshares >= result.target_rshares )
    {
      result.allowed = true;
      result.weight = static_cast<int16_t>( -weight );
      result.used_mana = used;
      result.rshares = rshares;
      result.new_net_rshares = result.target_rshares - rshares;
      high = weight - 1;
    }
    else
      low = weight + 1;
  }
  if( result.weight == 0 )
  {
    result.reason = "weight_cap";
    return result;
  }

  result.downvote_mana_reserve = static_cast<int64_t>( static_cast<__int128>( result.max_downvote_mana ) *
    input.min_downvote_mana_basis_points / 10000 );
  result.remaining_downvote_mana = std::max<int64_t>( 0, result.downvote_mana - result.used_mana );
  if( result.voting_mana + result.downvote_mana <= result.used_mana ||
    result.remaining_downvote_mana < result.downvote_mana_reserve )
  {
    result.allowed = false;
    result.reason = "insufficient_downvote_mana";
    return result;
  }
  result.reason = "allowed";
  return result;
}

} } } }
