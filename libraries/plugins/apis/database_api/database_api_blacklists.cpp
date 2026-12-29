#include <hive/plugins/database_api/database_api_impl.hpp>

#include <hive/chain/detail/state/blacklist_objects_multiindex.hpp>
#include <hive/chain/detail/state/account_object_multiindex.hpp>
#include <hive/chain/detail/state/witness_objects_multiindex.hpp>

namespace hive { namespace plugins { namespace database_api {

//////////////////////////////////////////////////////////////////////
//                                                                  //
// Blacklists of the witnesses (HF32)                               //
//                                                                  //
//////////////////////////////////////////////////////////////////////

namespace
{
  chain::blacklist_type get_blacklist_type( const std::string& name )
  {
    if( name == "transfer" )
      return chain::blacklist_type::transfer;
    FC_ASSERT( name == "vote", "blacklist has to be \"transfer\" or \"vote\", got '${name}'", ( name ) );
    return chain::blacklist_type::vote;
  }

  /// First account to list. Lists are ordered by the time of creation of the accounts.
  chain::account_id_type get_start( const chain::database& db, const account_name_type& start )
  {
    if( start == account_name_type() )
      return chain::account_id_type();
    const auto* account = db.find_account( start );
    FC_ASSERT( account != nullptr, "Given start account does not exist." );
    return account->get_id();
  }

  /// Adds what the counting witnesses say about the account, nothing when none of them names it and it is not restricted.
  void add_restriction( const chain::database& db, const chain::account_object& account, chain::blacklist_type blacklist,
    std::vector< api_account_restriction_object >& result )
  {
    const auto* restriction = db.find_account_restriction( account, blacklist );
    if( restriction == nullptr )
      return;

    api_account_restriction_object o;
    o.account = account.get_name();
    o.blacklist = chain::to_string( blacklist );
    o.restricted = restriction->is_restricted();
    o.count = restriction->get_count();
    if( restriction->is_restricted() && !restriction->has_majority() )
      o.ends = restriction->get_grace_end();

    // the names that count come first, so this does not walk through lists of all other witnesses
    const auto& entries = db.get_index< chain::blacklist_entry_index, chain::by_account_blacklist_counted >();
    for( auto itr = entries.lower_bound( boost::make_tuple( account.get_id(), blacklist ) );
      itr != entries.end() && itr->get_account() == account.get_id() && itr->get_blacklist() == blacklist && itr->counts(); ++itr )
      o.witnesses.push_back( db.get( itr->get_witness() ).owner );
    result.emplace_back( std::move( o ) );
  }
}

DEFINE_API_IMPL( database_api_impl, get_blacklist_witnesses )
{
  get_blacklist_witnesses_return result;
  result.required = PIXA_HF32_BLACKLIST_REQUIRED_WITNESSES;
  const auto* counting = _db.find_blacklist_witnesses();
  if( counting != nullptr )
    result.witnesses.assign( counting->witnesses.begin(), counting->witnesses.begin() + counting->size );
  return result;
}

DEFINE_API_IMPL( database_api_impl, list_witness_blacklist )
{
  FC_ASSERT( 0 < args.limit && args.limit <= DATABASE_API_SINGLE_QUERY_LIMIT, "limit not set or too big" );

  const auto blacklist = get_blacklist_type( args.blacklist );
  const auto* witness = _db.find_witness( args.witness );
  FC_ASSERT( witness != nullptr, "Given witness does not exist." );

  list_witness_blacklist_return result;
  const auto& entries = _db.get_index< chain::blacklist_entry_index, chain::by_witness_blacklist_account >();
  for( auto itr = entries.lower_bound( boost::make_tuple( witness->get_id(), blacklist, get_start( _db, args.start ) ) );
    itr != entries.end() && itr->get_witness() == witness->get_id() && itr->get_blacklist() == blacklist
    && result.accounts.size() < args.limit; ++itr )
    result.accounts.push_back( _db.get_account( itr->get_account() ).get_name() );
  return result;
}

DEFINE_API_IMPL( database_api_impl, find_account_restrictions )
{
  FC_ASSERT( args.accounts.size() <= DATABASE_API_RESTRICTIONS_FIND_LIMIT, "At most ${n} accounts per call",
    ( "n", DATABASE_API_RESTRICTIONS_FIND_LIMIT ) );

  find_account_restrictions_return result;
  for( const auto& name : args.accounts )
  {
    const auto* account = _db.find_account( name );
    if( account == nullptr )
      continue;
    add_restriction( _db, *account, chain::blacklist_type::transfer, result.restrictions );
    add_restriction( _db, *account, chain::blacklist_type::vote, result.restrictions );
  }
  return result;
}

DEFINE_API_IMPL( database_api_impl, list_account_restrictions )
{
  FC_ASSERT( 0 < args.limit && args.limit <= DATABASE_API_SINGLE_QUERY_LIMIT, "limit not set or too big" );

  const auto blacklist = get_blacklist_type( args.blacklist );

  list_account_restrictions_return result;
  const auto& restrictions = _db.get_index< chain::account_restriction_index, chain::by_blacklist_account >();
  for( auto itr = restrictions.lower_bound( boost::make_tuple( blacklist, get_start( _db, args.start ) ) );
    itr != restrictions.end() && itr->get_blacklist() == blacklist && result.restrictions.size() < args.limit; ++itr )
    add_restriction( _db, _db.get_account( itr->get_account() ), blacklist, result.restrictions );
  return result;
}

} } } // hive::plugins::database_api
