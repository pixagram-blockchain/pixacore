#include <hive/chain/hive_fwd.hpp>

#include <hive/chain/database.hpp>
#include <hive/chain/index.hpp>
#include <hive/chain/detail/state/conversion_power_object_multiindex.hpp>
#include <hive/chain/detail/state/account_object_multiindex.hpp>
#include <hive/chain/detail/state/global_property_object_multiindex.hpp>
#include <chainbase/chainbase.inl>

#include <hive/chain/util/type_registrar_definition.hpp>

#include <hive/protocol/hive_specialised_exceptions.hpp>

#include <fc/uint128.hpp>

/**
  * Weekly conversion power (HF32).
  *
  * In any seven days in a row an account can convert at most 10% of the value of its PXP into PXS, or 5% out of
  * PXS, or a mix: PXS to PIXA uses the power twice as fast (PIXA_HF32_CONVERSION_OUT_COST). PXP that count are
  * the ones the account can use now: its own, without the ones it leased out and without next step of its power
  * down, with the ones it leased from others - the same that count for votes on posts.
  *
  * There is no bar that fills up. The state keeps what was used on each of the last days (in PIXA), and the limit is
  * calculated from current PXP every time, so new PXP count at once and PXP that left don't count anymore.
  * When PXP are leased, the same share of the used power moves to the borrower, so the same PXP can't be
  * used twice. When they are called back, they are out of use for at least seven days
  * (PIXA_HF31_DELEGATION_RETURN_PERIOD). That is as long as anything done with them counts, so used power up to their
  * whole weekly power ends there. In both cases never more than the weekly power of these PXP is taken away.
  */

namespace hive { namespace chain {

static_assert( PIXA_HF32_CONVERSION_POWER_BUCKET_SECONDS * ( PIXA_HF32_CONVERSION_POWER_DAYS - 1 ) >= 7 * 24 * 60 * 60,
  "Used power has to count for at least seven days" );
static_assert( PIXA_HF31_DELEGATION_RETURN_PERIOD >= PIXA_HF32_CONVERSION_POWER_BUCKET_SECONDS * ( PIXA_HF32_CONVERSION_POWER_DAYS - 1 ),
  "PXP called back have to be out of use for as long as power used with them has to count" );

void initialize_core_indexes_14( database& db )
{
  HIVE_ADD_CORE_INDEX( db, conversion_power_index );
}

const conversion_power_object* database::find_conversion_power( const account_object& account )const
{
  return find< conversion_power_object, by_account >( account.get_id() );
}

PIXA_asset database::get_weekly_conversion_power( const VEST_asset& vests )const
{
  if( vests.amount.value <= 0 )
    return PIXA_asset( 0 );
  const PIXA_asset value = vests * get_dynamic_global_properties().get_vesting_share_price();
  return PIXA_asset( fc::uint128_to_int64( ( fc::uint128_t( value.amount.value ) * PIXA_HF32_CONVERSION_POWER_PERCENT ) / HIVE_100_PERCENT ) );
}

PIXA_asset database::get_conversion_power_limit( const account_object& account )const
{
  return get_weekly_conversion_power( account.get_effective_vesting_shares() );
}

PIXA_asset database::get_used_conversion_power( const account_object& account )const
{
  const auto* power = find_conversion_power( account );
  return power == nullptr ? PIXA_asset( 0 ) : power->get_used( conversion_power_object::day_of( head_block_time() ) );
}

void database::use_conversion_power( const account_object& account, const PIXA_asset& amount )
{
  FC_ASSERT( amount.amount.value > 0 && "conversion_power_amount", "Conversion has to use some power" );

  const PIXA_asset limit = get_conversion_power_limit( account );
  const PIXA_asset used = get_used_conversion_power( account );
  HIVE_CHAIN_LIMIT_ASSERT( used + amount <= limit && "weekly_conversion_power", account.get_name(),
    "Account ${subject} can't convert that much in seven days: this conversion needs ${amount} of conversion power, "
    "${used} of ${limit} is already used. Conversion of PXS to PIXA needs twice its value.",
    ( amount )( used )( limit ) );

  const uint32_t today = conversion_power_object::day_of( head_block_time() );
  const auto* power = find_conversion_power( account );
  if( power == nullptr )
    power = &create< conversion_power_object >( account.get_id(), today );
  modify( *power, [&]( conversion_power_object& p )
  {
    p.add( today, today, amount );
  } );
}

void database::move_used_conversion_power( const account_object& from, const account_object* to, const VEST_asset& vests )
{
  const auto* power = find_conversion_power( from );
  if( power == nullptr || vests.amount.value <= 0 )
    return;

  const uint32_t today = conversion_power_object::day_of( head_block_time() );
  // The same PXP that the limit is calculated from. Next step of a power down is not a part of them, so no part of the
  // used power is left behind for it.
  const VEST_asset all_vests = from.get_effective_vesting_shares();
  PIXA_asset left = get_weekly_conversion_power( vests );

  for( uint32_t day = today; left.amount.value > 0 && day >= conversion_power_object::oldest_day( today ); --day )
  {
    const PIXA_asset used = power->get_used_on( day, today );
    if( used.amount.value <= 0 )
      continue;

    PIXA_asset moved = used;
    if( to != nullptr && vests < all_vests )
    {
      // the same share of used power as the share of PXP that moves, rounded up
      const fc::uint128_t all = fc::uint128_t( all_vests.amount.value );
      moved = PIXA_asset( fc::uint128_to_int64( ( fc::uint128_t( used.amount.value ) * fc::uint128_t( vests.amount.value ) + all - 1 ) / all ) );
    }
    moved = std::min( moved, left );
    left -= moved;

    modify( *power, [&]( conversion_power_object& p )
    {
      p.add( day, today, -moved );
    } );

    if( to != nullptr )
    {
      const auto* to_power = find_conversion_power( *to );
      if( to_power == nullptr )
        to_power = &create< conversion_power_object >( to->get_id(), today );
      modify( *to_power, [&]( conversion_power_object& p )
      {
        p.add( day, today, moved );
      } );
    }
  }
}

void database::clear_expired_conversion_power()
{
  const uint32_t today = conversion_power_object::day_of( head_block_time() );
  const auto& idx = get_index< conversion_power_index, by_last_day >();
  auto itr = idx.begin();
  // at most a few objects each block - they only take space, power that is too old is never counted
  for( int i = 0; i < PIXA_HF32_CONVERSION_POWER_CLEANUP_LIMIT && itr != idx.end() && itr->is_expired( today ); ++i )
  {
    remove( *itr );
    itr = idx.begin();
  }
}

} } // hive::chain

HIVE_DEFINE_TYPE_REGISTRAR_REGISTER_TYPE( hive::chain::conversion_power_index )

// Explicit template instantiations for chainbase::database methods
template const chainbase::generic_index<hive::chain::conversion_power_index>& chainbase::database::get_index<hive::chain::conversion_power_index>() const;
template chainbase::generic_index<hive::chain::conversion_power_index>& chainbase::database::get_mutable_index<hive::chain::conversion_power_index>();
