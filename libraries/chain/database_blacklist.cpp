#include <hive/chain/hive_fwd.hpp>

#include <hive/chain/database.hpp>
#include <hive/chain/database_virtual_operations.hpp>
#include <hive/chain/index.hpp>
#include <hive/chain/detail/state/blacklist_objects_multiindex.hpp>
#include <hive/chain/detail/state/account_object_multiindex.hpp>
#include <hive/chain/detail/state/global_property_object_multiindex.hpp>
#include <hive/chain/detail/state/witness_objects_multiindex.hpp>
#include <chainbase/chainbase.inl>

#include <hive/chain/util/type_registrar_definition.hpp>

#include <hive/protocol/hive_specialised_exceptions.hpp>
#include <hive/protocol/hive_virtual_operations.hpp>

#include <set>

/**
  * Blacklists of the witnesses (HF32).
  *
  * Every witness keeps two lists of names (blacklist_entry_object), changed with witness_set_properties_operation.
  * Only the lists of the counting witnesses matter (blacklist_witnesses_object, read once per round). For every
  * account that at least one of them names there is account_restriction_object with the number of such witnesses.
  * It is kept up to date with every change of a list and every change of the counting witnesses, so the check if an
  * account is restricted is one lookup.
  *
  * A restriction starts when enough of the counting witnesses name the account. It lasts as long as enough witnesses name
  * it that count now or did count within the last PIXA_HF32_BLACKLIST_GRACE_PERIOD. So it ends:
  * - at once, when a witness takes the name off its list and not enough of them are left,
  * - after that period, when the majority was lost because the counting witnesses changed.
  * This way the account can't end it early by voting for other witnesses, not even with help of a witness that puts the
  * name on its list and takes it off again: what the honest ones said still counts for the whole period.
  * The end of that period can only move closer until there is a majority again. So witnesses that name the account and
  * count one after the other can't make it longer.
  *
  * What a restricted account can and can't do is decided in blacklist_guard.cpp.
  */

namespace hive { namespace chain {

using hive::protocol::account_restriction_changed_operation;
using hive::protocol::proxy_cleared_operation;

const char* to_string( blacklist_type blacklist )
{
  return blacklist == blacklist_type::transfer ? "transfer" : "vote";
}

void initialize_core_indexes_15( database& db )
{
  HIVE_ADD_CORE_INDEX( db, blacklist_entry_index );
  HIVE_ADD_CORE_INDEX( db, account_restriction_index );
  HIVE_ADD_CORE_INDEX( db, blacklist_witnesses_index );
}

const account_restriction_object* database::find_account_restriction( const account_object& account, blacklist_type blacklist )const
{
  return find< account_restriction_object, by_blacklist_account >( boost::make_tuple( blacklist, account.get_id() ) );
}

bool database::is_restricted( const account_object& account, blacklist_type blacklist )const
{
  const auto* restriction = find_account_restriction( account, blacklist );
  return restriction != nullptr && restriction->is_restricted();
}

bool database::is_restricted( const account_name_type& account, blacklist_type blacklist )const
{
  if( !has_restrictions() )
    return false;
  const auto* a = find_account( account );
  return a != nullptr && is_restricted( *a, blacklist );
}

bool database::has_restrictions()const
{
  return !get_index< account_restriction_index, by_id >().empty();
}

bool database::can_be_blacklisted( const account_name_type& account )const
{
  return !is_treasury( account ) && account != account_name_type( HIVE_NULL_ACCOUNT )
    && account != account_name_type( HIVE_TEMP_ACCOUNT ) && account != account_name_type( HIVE_MINER_ACCOUNT );
}

const blacklist_witnesses_object* database::find_blacklist_witnesses()const
{
  const auto& idx = get_index< blacklist_witnesses_index, by_id >();
  return idx.empty() ? nullptr : &( *idx.begin() );
}

time_point_sec database::get_restriction_end( const account_restriction_object& restriction )const
{
  // names that count now come first, then the ones that counted most recently
  const auto& entries = get_index< blacklist_entry_index, by_account_blacklist_counted >();
  auto itr = entries.lower_bound( boost::make_tuple( restriction.get_account(), restriction.get_blacklist() ) );
  for( int i = 1; ; ++i, ++itr )
  {
    if( itr == entries.end() || itr->get_account() != restriction.get_account() || itr->get_blacklist() != restriction.get_blacklist()
      || itr->get_counted_until() == time_point_sec() )
      return time_point_sec(); // not enough of them
    if( i == PIXA_HF32_BLACKLIST_REQUIRED_WITNESSES )
      break;
  }
  return itr->counts() ? time_point_sec::maximum() : time_point_sec( itr->get_counted_until() + PIXA_HF32_BLACKLIST_GRACE_PERIOD );
}

void database::update_restriction( const account_restriction_object& restriction )
{
  if( restriction.has_majority() )
  {
    if( !restriction.is_restricted() )
      start_restriction( restriction );
    else if( restriction.get_grace_end() != time_point_sec::maximum() )
      modify( restriction, []( account_restriction_object& r ) { r.set_grace_end( time_point_sec::maximum() ); } );
  }
  else if( restriction.is_restricted() )
  {
    const auto end = get_restriction_end( restriction );
    if( end <= head_block_time() )
      end_restriction( restriction );
    else if( end < restriction.get_grace_end() ) // never later, or a group of witnesses taking turns could prolong it for ever
      modify( restriction, [&]( account_restriction_object& r ) { r.set_grace_end( end ); } );
  }
  else if( restriction.get_count() == 0 )
  {
    remove( restriction );
  }
}

void database::start_restriction( const account_restriction_object& restriction )
{
  const auto& account = get_account( restriction.get_account() );
  modify( restriction, [&]( account_restriction_object& r )
  {
    r.start();
  } );

  if( restriction.get_blacklist() == blacklist_type::vote )
  {
    // same steps as in process_decline_voting_rights()
    nullify_proxied_witness_votes( account );
    clear_witness_votes( account );
    if( account.has_proxy() )
    {
      push_virtual_operation( *this, proxy_cleared_operation( account.get_name(), get_account( account.get_proxy() ).get_name() ) );
      modify( account, [&]( account_object& a )
      {
        a.clear_proxy();
      } );
    }
  }

  push_virtual_operation( *this, account_restriction_changed_operation( account.get_name(), to_string( restriction.get_blacklist() ), true ) );
}

void database::end_restriction( const account_restriction_object& restriction )
{
  const account_restriction_changed_operation vop( get_account( restriction.get_account() ).get_name(),
    to_string( restriction.get_blacklist() ), false );
  modify( restriction, [&]( account_restriction_object& r )
  {
    r.end();
  } );
  if( restriction.get_count() == 0 )
    remove( restriction );
  push_virtual_operation( *this, vop );
}

void database::update_witness_blacklist( const witness_object& witness, blacklist_type blacklist,
  const flat_set< account_name_type >& names_to_add, const flat_set< account_name_type >& names_to_remove )
{
  const auto* counting = find_blacklist_witnesses();
  const bool counts = counting != nullptr && counting->contains( witness.owner );
  const auto& entries = get_index< blacklist_entry_index, by_witness_blacklist_account >();
  int32_t size = blacklist == blacklist_type::transfer ? witness.transfer_blacklist_size : witness.vote_blacklist_size;

  // names are taken off first, so a full list can be changed with a single operation
  for( const auto& name : names_to_remove )
  {
    HIVE_CHAIN_STATE_ASSERT( names_to_add.find( name ) == names_to_add.end() && "blacklist_add_and_remove", name,
      "Account ${subject} can't be added and removed at the same time." );

    const auto& account = get_account( name ); // the account has to exist
    auto itr = entries.find( boost::make_tuple( witness.get_id(), blacklist, account.get_id() ) );
    if( itr == entries.end() )
      continue; // it wasn't there

    const bool counted = itr->get_counted_until() != time_point_sec(); // now or some time before
    remove( *itr );
    --size;
    if( !counted )
      continue;

    const auto* restriction = find_account_restriction( account, blacklist );
    if( counts )
    {
      FC_ASSERT( restriction != nullptr && "blacklist_restriction_exists", "Account named by a counting witness has no restriction object" );
      modify( *restriction, []( account_restriction_object& r )
      {
        r.remove_witness();
      } );
    }
    if( restriction != nullptr )
      update_restriction( *restriction );
  }

  for( const auto& name : names_to_add )
  {
    HIVE_CHAIN_PERMISSION_ASSERT( can_be_blacklisted( name ) && "blacklist_protected_account", name,
      "Account ${subject} can't be put on a blacklist." );

    const auto& account = get_account( name ); // the account has to exist
    if( entries.find( boost::make_tuple( witness.get_id(), blacklist, account.get_id() ) ) != entries.end() )
      continue; // it is already there

    create< blacklist_entry_object >( witness.get_id(), blacklist, account.get_id(), counts );
    ++size;
    if( !counts )
      continue;

    const auto* restriction = find_account_restriction( account, blacklist );
    if( restriction == nullptr )
      restriction = &create< account_restriction_object >( account.get_id(), blacklist );
    modify( *restriction, []( account_restriction_object& r )
    {
      r.add_witness();
    } );
    update_restriction( *restriction );
  }

  HIVE_CHAIN_LIMIT_ASSERT( size <= PIXA_HF32_BLACKLIST_MAX_NAMES && "blacklist_size", size,
    "A witness can have at most ${max} names on a blacklist, there would be ${subject}.", ( "max", PIXA_HF32_BLACKLIST_MAX_NAMES ) );
  FC_ASSERT( size >= 0 && "blacklist_size_negative", "Size of a blacklist can't be negative" );
  modify( witness, [&]( witness_object& w )
  {
    ( blacklist == blacklist_type::transfer ? w.transfer_blacklist_size : w.vote_blacklist_size ) = uint16_t( size );
  } );
}

void database::update_blacklist_witnesses()
{
  // most votes first, active signing key, at least 1% of all PXP in votes; no replacement when there are fewer
  const int64_t total_vests = get_dynamic_global_properties().get_total_vesting_shares().amount.value;
  const fc::uint128_t product = fc::uint128_t( total_vests ) * PIXA_HF32_BLACKLIST_MIN_VOTES_PERCENT;
  const int64_t minimum_votes = std::max< int64_t >( 1, fc::uint128_to_int64( ( product + HIVE_100_PERCENT - 1 ) / HIVE_100_PERCENT ) );

  std::vector< const witness_object* > selected;
  selected.reserve( PIXA_HF32_BLACKLIST_COUNTING_WITNESSES );
  const auto& witness_idx = get_index< witness_index, by_vote_name >();
  for( auto itr = witness_idx.begin(); itr != witness_idx.end() && itr->votes.value >= minimum_votes
    && selected.size() < PIXA_HF32_BLACKLIST_COUNTING_WITNESSES; ++itr )
  {
    if( !itr->is_disabled() )
      selected.push_back( &( *itr ) );
  }

  const auto* counting = find_blacklist_witnesses();
  if( counting == nullptr )
    counting = &create< blacklist_witnesses_object >( []( blacklist_witnesses_object& o )
    {
      std::fill( o.witnesses.begin(), o.witnesses.end(), account_name_type() );
    } );

  std::vector< const witness_object* > left;
  std::vector< const witness_object* > entered;
  for( uint8_t i = 0; i < counting->size; ++i )
  {
    const auto& witness = get_witness( counting->witnesses[i] );
    if( std::find( selected.begin(), selected.end(), &witness ) == selected.end() )
      left.push_back( &witness );
  }
  for( const auto* witness : selected )
  {
    if( !counting->contains( witness->owner ) )
      entered.push_back( witness );
  }

  bool order_changed = counting->size != selected.size();
  for( size_t i = 0; !order_changed && i < selected.size(); ++i )
    order_changed = counting->witnesses[i] != selected[i]->owner;
  if( !order_changed )
    return; // the most frequent case

  modify( *counting, [&]( blacklist_witnesses_object& o )
  {
    std::fill( o.witnesses.begin(), o.witnesses.end(), account_name_type() );
    for( size_t i = 0; i < selected.size(); ++i )
      o.witnesses[i] = selected[i]->owner;
    o.size = uint8_t( selected.size() );
  } );

  // First all numbers are corrected, and only then the restrictions are looked at: when one witness that names an
  // account is replaced by another one that names it as well, nothing happens to that account.
  std::set< account_restriction_id_type > changed;
  const auto& entries = get_index< blacklist_entry_index, by_witness_blacklist_account >();
  auto for_each_name = [&]( const witness_object& witness, auto&& callback )
  {
    // callback changes the time only, that is not a part of this index
    for( auto itr = entries.lower_bound( boost::make_tuple( witness.get_id() ) );
      itr != entries.end() && itr->get_witness() == witness.get_id(); ++itr )
      callback( *itr );
  };
  for( const auto* witness : entered )
  {
    for_each_name( *witness, [&]( const blacklist_entry_object& entry )
    {
      modify( entry, []( blacklist_entry_object& e )
      {
        e.start_counting();
      } );
      const auto* restriction = find< account_restriction_object, by_blacklist_account >(
        boost::make_tuple( entry.get_blacklist(), entry.get_account() ) );
      if( restriction == nullptr )
        restriction = &create< account_restriction_object >( entry.get_account(), entry.get_blacklist() );
      modify( *restriction, []( account_restriction_object& r )
      {
        r.add_witness();
      } );
      changed.insert( restriction->get_id() );
    } );
  }
  const auto now = head_block_time();
  for( const auto* witness : left )
  {
    for_each_name( *witness, [&]( const blacklist_entry_object& entry )
    {
      modify( entry, [&]( blacklist_entry_object& e )
      {
        e.stop_counting( now );
      } );
      const auto& restriction = get< account_restriction_object, by_blacklist_account >(
        boost::make_tuple( entry.get_blacklist(), entry.get_account() ) );
      modify( restriction, []( account_restriction_object& r )
      {
        r.remove_witness();
      } );
      changed.insert( restriction.get_id() );
    } );
  }

  for( const auto& id : changed )
    update_restriction( get( id ) );
}

void database::process_blacklists()
{
  if( !has_hardfork( HIVE_HARDFORK_1_32_BLACKLISTS ) )
    return;

  if( head_block_num() % HIVE_MAX_WITNESSES == 0 ) // same moment as in update_witness_schedule()
    update_blacklist_witnesses();

  const auto now = head_block_time();
  const auto& idx = get_index< account_restriction_index, by_grace_end >();
  auto itr = idx.begin();
  while( itr != idx.end() && itr->get_grace_end() <= now )
  {
    end_restriction( *itr );
    itr = idx.begin();
  }
}

} } // hive::chain

HIVE_DEFINE_TYPE_REGISTRAR_REGISTER_TYPE( hive::chain::blacklist_entry_index )
HIVE_DEFINE_TYPE_REGISTRAR_REGISTER_TYPE( hive::chain::account_restriction_index )
HIVE_DEFINE_TYPE_REGISTRAR_REGISTER_TYPE( hive::chain::blacklist_witnesses_index )

// Explicit template instantiations for chainbase::database methods
template const chainbase::generic_index<hive::chain::blacklist_entry_index>& chainbase::database::get_index<hive::chain::blacklist_entry_index>() const;
template chainbase::generic_index<hive::chain::blacklist_entry_index>& chainbase::database::get_mutable_index<hive::chain::blacklist_entry_index>();

template const chainbase::generic_index<hive::chain::account_restriction_index>& chainbase::database::get_index<hive::chain::account_restriction_index>() const;
template chainbase::generic_index<hive::chain::account_restriction_index>& chainbase::database::get_mutable_index<hive::chain::account_restriction_index>();

template const chainbase::generic_index<hive::chain::blacklist_witnesses_index>& chainbase::database::get_index<hive::chain::blacklist_witnesses_index>() const;
template chainbase::generic_index<hive::chain::blacklist_witnesses_index>& chainbase::database::get_mutable_index<hive::chain::blacklist_witnesses_index>();
