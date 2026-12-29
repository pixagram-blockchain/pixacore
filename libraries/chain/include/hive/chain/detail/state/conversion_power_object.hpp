#pragma once
#include <hive/chain/hive_fwd.hpp>
#include <hive/chain/hive_object_types.hpp>

#include <hive/protocol/asset.hpp>
#include <hive/protocol/config.hpp>

#include <algorithm>

namespace hive { namespace chain {

using hive::protocol::PIXA_asset;
class account_object;

/**
  * Weekly conversion power that an account has used (HF32, see database_conversion_power.cpp).
  *
  * The power is kept in PIXA: an account can use up to PIXA_HF32_CONVERSION_POWER_PERCENT of the value of its
  * PXP. Every day has its own bucket. What was used on one day counts for that day and the
  * PIXA_HF32_CONVERSION_POWER_DAYS - 1 days after it, so whichever seven days in a row are looked at, the
  * amounts used within them always counted against the limit together.
  *
  * An account without this object has not used any power within that time.
  */
class conversion_power_object : public object< conversion_power_object_type, conversion_power_object >
{
  CHAINBASE_OBJECT( conversion_power_object );
public:
  template< typename Allocator >
  conversion_power_object( allocator< Allocator > a, uint64_t _id, const account_id_type& _account, uint32_t _today )
  : id( _id ), account( _account ), last_day( _today )
  {
    std::fill( used.begin(), used.end(), share_type( 0 ) );
  }

  /// Number of the day given moment belongs to.
  static uint32_t day_of( const time_point_sec& time ) { return time.sec_since_epoch() / PIXA_HF32_CONVERSION_POWER_BUCKET_SECONDS; }
  /// Moment when power used on given day comes back.
  static time_point_sec return_time( uint32_t day ) { return time_point_sec( ( day + PIXA_HF32_CONVERSION_POWER_DAYS ) * PIXA_HF32_CONVERSION_POWER_BUCKET_SECONDS ); }
  /// The oldest day that still counts on given day.
  static uint32_t oldest_day( uint32_t today ) { return today + 1 >= PIXA_HF32_CONVERSION_POWER_DAYS ? today + 1 - PIXA_HF32_CONVERSION_POWER_DAYS : 0; }

  //account that used the power
  account_id_type get_account() const { return account; }
  //the newest day of the buckets
  uint32_t get_last_day() const { return last_day; }
  //tells if nothing here counts anymore
  bool is_expired( uint32_t today ) const { return last_day < oldest_day( today ); }

  //power used on given day (0 when that day does not count anymore)
  PIXA_asset get_used_on( uint32_t day, uint32_t today ) const
  {
    // buckets of days before last_day - ( PIXA_HF32_CONVERSION_POWER_DAYS - 1 ) were overwritten
    if( day > last_day || day < oldest_day( today ) || day < oldest_day( last_day ) )
      return PIXA_asset( 0 );
    return PIXA_asset( used[ day % PIXA_HF32_CONVERSION_POWER_DAYS ] );
  }
  //all power used that still counts
  PIXA_asset get_used( uint32_t today ) const
  {
    PIXA_asset sum( 0 );
    for( uint32_t day = oldest_day( today ); day <= today; ++day )
      sum += get_used_on( day, today );
    return sum;
  }

  //adds (or with negative amount takes away) power used on given day, which has to be one that still counts
  void add( uint32_t day, uint32_t today, const PIXA_asset& amount )
  {
    advance( today );
    FC_ASSERT( day <= today && day >= oldest_day( today ) && "conversion_power_day", "Day outside of the buckets" );
    share_type& bucket = used[ day % PIXA_HF32_CONVERSION_POWER_DAYS ];
    bucket += amount.amount;
    FC_ASSERT( bucket.value >= 0 && "conversion_power_bucket", "More power taken away than was used" );
  }

private:
  //empties buckets of the days that start to count
  void advance( uint32_t today )
  {
    if( today <= last_day )
      return;
    const uint32_t first = std::max( last_day + 1, oldest_day( today ) );
    for( uint32_t day = first; day <= today; ++day )
      used[ day % PIXA_HF32_CONVERSION_POWER_DAYS ] = 0;
    last_day = today;
  }

  account_id_type account;
  uint32_t        last_day = 0; //newest day of the buckets (days since 1970-01-01)
  fc::array< share_type, PIXA_HF32_CONVERSION_POWER_DAYS > used; //PIXA, indexed with day % number of buckets

  CHAINBASE_UNPACK_CONSTRUCTOR( conversion_power_object );
};

} } // hive::chain

FC_REFLECT( hive::chain::conversion_power_object, (id)(account)(last_day)(used) )
