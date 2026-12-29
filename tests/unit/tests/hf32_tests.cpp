#ifdef IS_TEST_NET

// Hardfork 32: weekly conversion power, ceiling of the PIXA paid for PXS and cap on the creation of PXS
// (database_conversion_power.cpp, database_conversion.cpp, hive_evaluator_transfer.cpp), new limits of the debt
// ratio (database_hardfork.cpp, util/dhf_processor.cpp), blacklists of the witnesses (database_blacklist.cpp,
// blacklist_guard.cpp).

#include <boost/test/unit_test.hpp>

#include <hive/chain/blacklist_guard.hpp>
#include <hive/chain/database.hpp>
#include <hive/chain/detail/state/account_object_multiindex.hpp>
#include <hive/chain/detail/state/blacklist_objects_multiindex.hpp>
#include <hive/chain/detail/state/collateralized_convert_request_object_multiindex.hpp>
#include <hive/chain/detail/state/conversion_power_object_multiindex.hpp>
#include <hive/chain/detail/state/convert_request_object_multiindex.hpp>
#include <hive/chain/detail/state/dhf_objects_multiindex.hpp>
#include <hive/chain/detail/state/escrow_object_multiindex.hpp>
#include <hive/chain/detail/state/feed_history_object_multiindex.hpp>
#include <hive/chain/detail/state/global_property_object_multiindex.hpp>
#include <hive/chain/detail/state/hardfork_property_object.hpp>
#include <hive/chain/detail/state/limit_order_object_multiindex.hpp>
#include <hive/chain/detail/state/nft_object_multiindex.hpp>
#include <hive/chain/detail/state/recurrent_transfer_object_multiindex.hpp>
#include <hive/chain/detail/state/witness_objects_multiindex.hpp>
#include <hive/chain/rc/resource_count.hpp>
#include <hive/chain/rc/resource_sizes.hpp>
#include <hive/plugins/account_history_rocksdb/account_history_rocksdb_objects_multiindex.hpp>
#include <hive/protocol/forward_impacted.hpp>

#include <fc/io/json.hpp>

#include <functional>
#include <random>

#include "../db_fixture/clean_database_fixture.hpp"

using namespace hive::chain;
using namespace hive::protocol;
using fc::time_point_sec;

static_assert( HIVE_NUM_HARDFORKS == HIVE_HARDFORK_1_32, "hardfork 32 is the last one of this version" );
static_assert( operation::tag< witness_set_properties_operation >::value == 42, "an operation number moved" );
static_assert( operation::tag< fill_convert_request_operation >::value == 50, "a virtual operation number moved" );
static_assert( operation::tag< nft_royalty_operation >::value == 94, "a virtual operation number moved" );
static_assert( operation::tag< convert_request_returned_operation >::value == 95, "convert_request_returned_operation has to keep the number 95" );
static_assert( operation::tag< account_restriction_changed_operation >::value == 96, "account_restriction_changed_operation has to keep the number 96" );

namespace
{

typedef flat_set< account_name_type > names_t;

const uint32_t DAY = 24 * 60 * 60;

struct hf32_database_fixture : hardfork_database_fixture
{
  hf32_database_fixture()
    : hardfork_database_fixture( database_fixture::shared_file_size_big, HIVE_HARDFORK_1_31 )
  {
    generate_block();
    set_price( 2'000 ); // 1.000 PXS = 2.000 PIXA
    // all of them have votes and enough resource credits to publish lists
    std::vector< std::string > names;
    for( uint32_t i = 0; i < HIVE_MAX_WITNESSES; ++i )
      names.push_back( witness( i ) );
    set_votes( names, 200 );
    for( const auto& name : names )
      vest( name, PIXA_asset( 10'000'000 ) );
    generate_block();
  }

  void activate()
  {
    // A direct set_hardfork in a pending session is undone by generate_block.
    // Replay this activation in the debug transaction committed by that block.
    db_plugin->debug_update( []( database& chain ) { chain.set_hardfork( HIVE_HARDFORK_1_32 ); } );
    generate_block();
    BOOST_REQUIRE( db->has_hardfork( HIVE_HARDFORK_1_32 ) );
  }

  // All official prices at once: given amount of PIXA (satoshis) for 1.000 PXS. No witness publishes a feed in these
  // tests, so nothing overwrites it.
  void set_price( int64_t pixa, int64_t minimum = 0 )
  {
    db_plugin->debug_update( [=]( database& chain )
    {
      chain.modify( chain.get_feed_history(), [&]( feed_history_object& f )
      {
        const PXS_price price( 1'000, pixa );
        f.current_median_history = price;
        f.market_median_history = price;
        f.current_min_history = minimum == 0 ? price : PXS_price( 1'000, minimum );
        f.current_max_history = price;
      } );
      chain.update_virtual_supply();
    } );
    generate_block();
  }

  static std::string witness( uint32_t i )
  {
    return i == 0 ? std::string( HIVE_INIT_MINER_NAME ) : HIVE_INIT_MINER_NAME + fc::to_string( i );
  }

  // names of the first witnesses, or `count` of them from given one
  static std::vector< std::string > witnesses( uint32_t count, uint32_t first = 0 )
  {
    std::vector< std::string > names;
    for( uint32_t i = first; i < first + count; ++i )
      names.push_back( witness( i ) );
    return names;
  }

  // votes in basis points of all PXP
  void set_votes( const std::vector< std::string >& names, int64_t percent )
  {
    db_plugin->debug_update( [=]( database& chain )
    {
      const int64_t total = chain.get_dynamic_global_properties().get_total_vesting_shares().amount.value;
      for( const auto& name : names )
        chain.modify( chain.get_witness( name ), [&]( witness_object& w )
        {
          w.votes = total / HIVE_100_PERCENT * percent + ( total % HIVE_100_PERCENT ) * percent / HIVE_100_PERCENT;
        } );
    } );
  }

  void next_round()
  {
    do
      generate_block();
    while( db->head_block_num() % HIVE_MAX_WITNESSES != 0 );
  }

  witness_set_properties_operation lists( const std::string& name, const std::string& property, const names_t& names )
  {
    witness_set_properties_operation op;
    op.owner = name;
    op.props[ "key" ] = fc::raw::pack_to_vector( init_account_pub_key );
    op.props[ property ] = fc::raw::pack_to_vector( names );
    return op;
  }

  signed_transaction make_tx()
  {
    signed_transaction tx;
    tx.set_expiration( db->head_block_time() + HIVE_MAX_TIME_UNTIL_EXPIRATION );
    tx.set_reference_block( db->head_block_id() );
    return tx;
  }

  void publish( const std::vector< std::string >& publishers, const std::string& property, const names_t& names )
  {
    signed_transaction tx = make_tx();
    for( const auto& name : publishers )
      tx.operations.push_back( lists( name, property, names ) );
    push_transaction( tx, init_account_priv_key );
  }

  void restrict_transfers( const names_t& names ) { publish( witnesses( 17 ), "transfer_blacklist_add", names ); }
  void restrict_votes( const names_t& names ) { publish( witnesses( 17 ), "vote_blacklist_add", names ); }

  bool transfer_restricted( const std::string& name ) { return db->is_restricted( account_name_type( name ), blacklist_type::transfer ); }
  bool vote_restricted( const std::string& name ) { return db->is_restricted( account_name_type( name ), blacklist_type::vote ); }

  uint32_t count( const std::string& name, blacklist_type blacklist = blacklist_type::transfer )
  {
    const auto* restriction = db->find_account_restriction( db->get_account( name ), blacklist );
    return restriction == nullptr ? 0 : restriction->get_count();
  }

  int64_t power_limit( const std::string& name ) { return db->get_conversion_power_limit( db->get_account( name ) ).amount.value; }
  int64_t power_used( const std::string& name ) { return db->get_used_conversion_power( db->get_account( name ) ).amount.value; }

  // moves to the first block of the next day (UTC), when the oldest day of used conversion power stops to count
  void next_day()
  {
    const uint32_t now = db->head_block_time().sec_since_epoch();
    generate_blocks( fc::time_point_sec( ( now / DAY + 1 ) * DAY ) );
  }
  // a single block after given time, so every operation is in the head block
  void skip_time( const fc::microseconds& time )
  {
    generate_block( 0, committee, int( time.to_seconds() / HIVE_BLOCK_INTERVAL ) );
  }
  void next_days( uint32_t days )
  {
    for( uint32_t i = 0; i < days; ++i )
      next_day();
  }

  // every operation of given type in the head block, in the order they were made
  template< typename Op >
  std::vector< Op > head_block_operations()
  {
    std::vector< Op > found;
    const auto& ops = db->get_index< hive::plugins::account_history_rocksdb::volatile_operation_index, by_id >();
    for( auto it = ops.begin(); it != ops.end(); ++it )
    {
      if( it->block != db->head_block_num() )
        continue;
      operation op = fc::raw::unpack_from_buffer< operation >( it->serialized_op );
      if( op.which() == operation::tag< Op >::value )
        found.push_back( op.get< Op >() );
    }
    return found;
  }

  // Compares what the state says about restrictions with the lists of the witnesses, counted from scratch.
  void check_restriction_counts()
  {
    const auto* counting = db->find_blacklist_witnesses();
    BOOST_REQUIRE( counting != nullptr );

    std::map< std::pair< blacklist_type, account_id_type >, uint32_t > expected;
    std::map< std::pair< blacklist_type, witness_id_type >, uint32_t > sizes;
    std::map< std::pair< blacklist_type, account_id_type >, std::vector< time_point_sec > > times;
    for( const auto& entry : db->get_index< blacklist_entry_index, by_id >() )
    {
      ++sizes[ { entry.get_blacklist(), entry.get_witness() } ];
      BOOST_REQUIRE_EQUAL( entry.counts(), counting->contains( db->get( entry.get_witness() ).owner ) );
      if( entry.counts() )
        ++expected[ { entry.get_blacklist(), entry.get_account() } ];
      times[ { entry.get_blacklist(), entry.get_account() } ].push_back( entry.get_counted_until() );
    }
    for( const auto& w : db->get_index< witness_index, by_id >() )
    {
      BOOST_REQUIRE_EQUAL( w.transfer_blacklist_size, ( sizes[ { blacklist_type::transfer, w.get_id() } ] ) );
      BOOST_REQUIRE_EQUAL( w.vote_blacklist_size, ( sizes[ { blacklist_type::vote, w.get_id() } ] ) );
    }
    for( const auto& restriction : db->get_index< account_restriction_index, by_id >() )
    {
      auto itr = expected.find( { restriction.get_blacklist(), restriction.get_account() } );
      const uint32_t number = itr == expected.end() ? 0 : itr->second;
      BOOST_REQUIRE_EQUAL( restriction.get_count(), number );
      BOOST_REQUIRE( number > 0 || restriction.is_restricted() ); // no unnecessary objects
      if( number >= PIXA_HF32_BLACKLIST_REQUIRED_WITNESSES )
        BOOST_REQUIRE( restriction.is_restricted() && restriction.get_grace_end() == time_point_sec::maximum() );
      else if( restriction.is_restricted() )
      {
        // until the 17th of the names that count, or counted most recently, is seven days old
        auto& t = times[ { restriction.get_blacklist(), restriction.get_account() } ];
        BOOST_REQUIRE_GE( t.size(), 17u );
        std::sort( t.begin(), t.end() );
        BOOST_REQUIRE( restriction.get_grace_end() <= t[ t.size() - 17 ] + fc::days( 7 ) );
        BOOST_REQUIRE( restriction.get_grace_end() > db->head_block_time() );
        BOOST_REQUIRE( restriction.get_grace_end() <= db->head_block_time() + PIXA_HF32_BLACKLIST_GRACE_PERIOD );
      }
      if( itr != expected.end() )
        expected.erase( itr );
    }
    BOOST_REQUIRE( expected.empty() ); // every named account has its object
  }
};

// gives an operation that has an amount one that isn't zero
struct set_amount
{
  typedef void result_type;
  void operator()( transfer_operation& op ) const { op.amount = asset( 1, PIXA_SYMBOL ); }
  void operator()( recurrent_transfer_operation& op ) const { op.amount = asset( 1, PIXA_SYMBOL ); }
  template< typename Op > void operator()( Op& ) const {}
};

const asset pxs( int64_t satoshis ) { return asset( satoshis, PXS_SYMBOL ); }
const asset pixa( int64_t satoshis ) { return asset( satoshis, PIXA_SYMBOL ); }

const char* const NOT_ENOUGH_POWER = "used + amount <= limit && \"weekly_conversion_power\"";
const char* const NOT_ENOUGH_STAKE = "stake_value > held_value && \"collateralized_convert_stake\"";
const char* const TRANSFER_BLOCKED = "allowed_on_transfer_blacklist";
const char* const VOTE_BLOCKED = "!blocked_on_vote_blacklist";

} // anonymous

BOOST_FIXTURE_TEST_SUITE( hf32_tests, hf32_database_fixture )

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// The hardfork itself

BOOST_AUTO_TEST_CASE( nothing_changes_before_the_hardfork )
{ try {
  ACTORS( PIXA_asset( 1'000 ), (alice)(bob) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  fund( "alice", PIXA_asset( 1'000'000 ) );
  generate_block();
  BOOST_REQUIRE( !db->has_hardfork( HIVE_HARDFORK_1_32 ) );

  BOOST_TEST_MESSAGE( "--- the new properties are ignored, whatever they contain" );
  publish( witnesses( 21 ), "transfer_blacklist_add", { "alice" } );
  generate_block();
  for( const char* property : { "transfer_blacklist_add", "transfer_blacklist_remove", "vote_blacklist_add", "vote_blacklist_remove" } )
  {
    for( const std::vector< char >& garbage : { std::vector< char >(), std::vector< char >{ 1 }, std::vector< char >( 100, char( 0xFF ) ),
      fc::raw::pack_to_vector( names_t{ "nobody" } ), fc::raw::pack_to_vector( names_t{ "null" } ) } )
    {
      witness_set_properties_operation op = lists( witness( 1 ), property, {} );
      op.props[ property ] = garbage;
      push_transaction( op, init_account_priv_key );
      generate_block();
    }
  }
  BOOST_REQUIRE( ( db->get_index< blacklist_entry_index, by_id >().empty() ) );
  BOOST_REQUIRE( ( db->get_index< account_restriction_index, by_id >().empty() ) );
  BOOST_REQUIRE( db->find_blacklist_witnesses() == nullptr );
  BOOST_REQUIRE( !db->has_restrictions() );

  BOOST_TEST_MESSAGE( "--- conversions need no PXP" );
  convert_pxs_to_pixa( "alice", 0, PXS_asset( 500'000 ), alice_private_key );
  collateralized_convert_pixa_to_pxs( "alice", 0, PIXA_asset( 1'000'000 ), alice_private_key );
  generate_block();
  BOOST_REQUIRE( ( db->get_index< conversion_power_index, by_id >().empty() ) );

  BOOST_TEST_MESSAGE( "--- and are paid at the price of the day of the payment, also when PIXA lost half of its value" );
  set_price( 4'000 );
  const PIXA_asset before = get_pixa_balance( "alice" );
  generate_blocks( db->head_block_time() + HIVE_CONVERSION_DELAY );
  generate_block();
  BOOST_REQUIRE_GE( get_pixa_balance( "alice" ), before + PIXA_asset( 2'000'000 ) );
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( hardfork_applies_everything_at_once )
{ try {
  BOOST_REQUIRE( HIVE_BLOCKCHAIN_VERSION.major_v() == 1 && HIVE_BLOCKCHAIN_VERSION.minor_v() == 32 );
  BOOST_REQUIRE( HIVE_BLOCKCHAIN_HARDFORK_VERSION == HIVE_HARDFORK_1_32_VERSION );

  const auto& hardforks = db->get_hardfork_property_object();
  const auto& gpo = db->get_dynamic_global_properties();
  BOOST_REQUIRE_EQUAL( hardforks.last_hardfork, uint32_t( HIVE_HARDFORK_1_31 ) );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_start_percent(), HIVE_PXS_START_PERCENT_HF26 );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_stop_percent(), HIVE_PXS_STOP_PERCENT_HF26 );

  activate();
  BOOST_REQUIRE_EQUAL( hardforks.last_hardfork, uint32_t( HIVE_NUM_HARDFORKS ) );
  BOOST_REQUIRE( hardforks.current_hardfork_version == HIVE_HARDFORK_1_32_VERSION );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_start_percent(), 10 * HIVE_1_PERCENT );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_stop_percent(), 15 * HIVE_1_PERCENT );
  // the counting witnesses are known at once, so lists can be published in the first block after the hardfork
  BOOST_REQUIRE( db->find_blacklist_witnesses() != nullptr );
  BOOST_REQUIRE_EQUAL( int( db->find_blacklist_witnesses()->size ), 21 );
  BOOST_REQUIRE( !db->has_restrictions() );
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( waiting_conversions_on_fork_day )
{ try {
  ACTORS( PIXA_asset( 1'000 ), (alice)(bob) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  fund( "bob", PXS_asset( 500'000 ) );
  fund( "bob", PIXA_asset( 1'000'000 ) );
  generate_block();

  convert_pxs_to_pixa( "alice", 0, PXS_asset( 100'000 ), alice_private_key );
  convert_pxs_to_pixa( "alice", 7, PXS_asset( 200'001 ), alice_private_key );
  convert_pxs_to_pixa( "bob", 1, PXS_asset( 300'000 ), bob_private_key );
  collateralized_convert_pixa_to_pxs( "bob", 1, PIXA_asset( 1'000'000 ), bob_private_key );
  generate_block();
  const PXS_asset bob_pxs = get_pxs_balance( "bob" );
  const PIXA_asset bob_pixa = get_pixa_balance( "bob" );
  const auto supply = db->get_dynamic_global_properties().get_current_pxs_supply();

  // nothing comes back in the block of the hardfork: the lists of the witnesses are still empty then
  const PXS_asset alice_pxs = get_pxs_balance( "alice" );
  const auto conversion_date = db->get_index< convert_request_index, by_id >().begin()->get_conversion_date();
  activate();
  BOOST_REQUIRE( head_block_operations< convert_request_returned_operation >().empty() );
  BOOST_REQUIRE_EQUAL( ( db->get_index< convert_request_index, by_id >().size() ), 3u );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), alice_pxs );
  generate_blocks( conversion_date - fc::seconds( HIVE_BLOCK_INTERVAL ), false );
  BOOST_REQUIRE_EQUAL( ( db->get_index< convert_request_index, by_id >().size() ), 3u );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), alice_pxs );

  generate_block();
  const auto returned = head_block_operations< convert_request_returned_operation >();
  BOOST_REQUIRE_EQUAL( returned.size(), 3u );
  BOOST_REQUIRE( returned[0].owner == "alice" && returned[0].requestid == 0 && returned[0].amount == PXS_asset( 100'000 ) );
  BOOST_REQUIRE( returned[1].owner == "alice" && returned[1].requestid == 7 && returned[1].amount == PXS_asset( 200'001 ) );
  BOOST_REQUIRE( returned[2].owner == "bob" && returned[2].requestid == 1 && returned[2].amount == PXS_asset( 300'000 ) );
  BOOST_REQUIRE( head_block_operations< fill_convert_request_operation >().empty() );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), PXS_asset( 1'000'000 ) );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "bob" ), bob_pxs + PXS_asset( 300'000 ) );
  BOOST_REQUIRE( ( db->get_index< convert_request_index, by_id >().empty() ) );
  BOOST_REQUIRE_GE( db->get_dynamic_global_properties().get_current_pxs_supply(), supply ); // nothing was burned
  // the returned conversions used no power
  BOOST_REQUIRE( ( db->get_index< conversion_power_index, by_id >().empty() ) );
  validate_database();

  // the collateralized conversion finishes as it always did
  generate_blocks( db->head_block_time() + HIVE_COLLATERALIZED_CONVERSION_DELAY );
  generate_block();
  BOOST_REQUIRE( ( db->get_index< collateralized_convert_request_index, by_id >().empty() ) );
  BOOST_REQUIRE_GT( get_pixa_balance( "bob" ), bob_pixa ); // excess collateral
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( waiting_conversions_can_be_frozen )
{ try {
  // PXS that wait in a conversion can't be moved before the witnesses had the time to publish their lists
  ACTORS( PIXA_asset( 1'000 ), (alice)(bob) );
  fund( "alice", PXS_asset( 500'000 ) );
  generate_block();
  convert_pxs_to_pixa( "alice", 0, PXS_asset( 500'000 ), alice_private_key );
  generate_block();
  const auto conversion_date = db->get_index< convert_request_index, by_id >().begin()->get_conversion_date();
  activate();
  HIVE_REQUIRE_THROW( transfer( "alice", "bob", pxs( 1 ), "", alice_private_key ), fc::exception );
  publish( witnesses( 17 ), "transfer_blacklist_add", { "alice" } );
  generate_block();
  generate_blocks( conversion_date + fc::seconds( HIVE_BLOCK_INTERVAL ), false );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), PXS_asset( 500'000 ) );
  HIVE_REQUIRE_THROW( transfer( "alice", "bob", pxs( 1 ), "", alice_private_key ), fc::exception );
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( very_many_waiting_conversions_on_fork_day )
{ try {
  // someone could prepare a very large number of small conversions to make the block of the hardfork slow
  ACTORS( PIXA_asset( 100'000'000 ), (alice) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  generate_block();
  uint32_t id = 0;
  for( int i = 0; i < 10; ++i )
  {
    signed_transaction tx = make_tx();
    for( int n = 0; n < 325; ++n )
    {
      convert_operation op;
      op.owner = "alice";
      op.requestid = id++;
      op.amount = pxs( 1 );
      tx.operations.push_back( op );
    }
    push_transaction( tx, alice_private_key );
    generate_block();
  }
  const auto& requests = db->get_index< convert_request_index, by_id >();
  BOOST_REQUIRE_EQUAL( requests.size(), 3'250u );
  activate();
  BOOST_REQUIRE_EQUAL( requests.size(), 3'250u );
  convert_pxs_to_pixa( "alice", id, PXS_asset( 10 ), alice_private_key ); // a new one is not mixed up with them
  const auto last_date = requests.rbegin()->get_conversion_date();
  generate_blocks( last_date - fc::seconds( HIVE_BLOCK_INTERVAL ), false );
  BOOST_REQUIRE_EQUAL( requests.size(), 1u ); // each block returned the ones that were requested in one block
  BOOST_REQUIRE_EQUAL( requests.begin()->get_request_id(), id );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), PXS_asset( 1'000'000 - 10 ) );
  validate_database();
} FC_LOG_AND_RETHROW() }

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Conversions

BOOST_AUTO_TEST_CASE( weekly_power_of_conversions_to_pixa )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  activate();
  next_day();

  // 10% of 1,000 PIXA, counted twice as fast on the way out: 50 PIXA of value, that is 25 PXS
  const int64_t limit = power_limit( "alice" );
  BOOST_REQUIRE( limit >= 99'999 && limit <= 100'000 );
  BOOST_REQUIRE_EQUAL( power_used( "alice" ), 0 );
  HIVE_REQUIRE_ASSERT( convert_pxs_to_pixa( "alice", 0, PXS_asset( 25'001 ), alice_private_key ), NOT_ENOUGH_POWER );
  convert_pxs_to_pixa( "alice", 0, PXS_asset( limit / 4 ), alice_private_key );
  BOOST_REQUIRE_EQUAL( power_used( "alice" ), limit / 4 * 4 );
  HIVE_REQUIRE_ASSERT( convert_pxs_to_pixa( "alice", 1, PXS_asset( 1 ), alice_private_key ), NOT_ENOUGH_POWER );
  generate_block();
  BOOST_REQUIRE_EQUAL( ( db->get_index< convert_request_index, by_owner >().find( boost::make_tuple( alice_id, 0 ) )->get_max_payout() ), PIXA_asset( limit / 4 * 2 ) );

  // an account without PXP can't convert at all
  ACTORS( NO_VESTING, (poor) );
  fund( "poor", PXS_asset( 1'000 ) );
  generate_block();
  HIVE_REQUIRE_ASSERT( convert_pxs_to_pixa( "poor", 0, PXS_asset( 1 ), poor_private_key ), NOT_ENOUGH_POWER );

  // the power stays used after the payment, until the end of the seventh day that follows
  for( int day = 1; day <= 7; ++day )
  {
    next_day();
    BOOST_REQUIRE_EQUAL( power_used( "alice" ), limit / 4 * 4 );
    HIVE_REQUIRE_ASSERT( convert_pxs_to_pixa( "alice", 1, PXS_asset( 1 ), alice_private_key ), NOT_ENOUGH_POWER );
  }
  BOOST_REQUIRE( ( db->get_index< convert_request_index, by_id >().empty() ) );
  next_day();
  BOOST_REQUIRE_EQUAL( power_used( "alice" ), 0 );
  convert_pxs_to_pixa( "alice", 1, PXS_asset( limit / 4 ), alice_private_key );
  generate_block();
  validate_database();

  // the object is removed when nothing in it counts anymore
  next_days( 9 );
  BOOST_REQUIRE( db->find_conversion_power( db->get_account( "alice" ) ) == nullptr );
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( weekly_power_of_conversions_to_pxs )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice) );
  fund( "alice", PIXA_asset( 10'000'000 ) );
  fund( "alice", PXS_asset( 100'000 ) );
  activate();
  next_day();

  // new PXS worth 100 PIXA: 50 PXS, that take 210 PIXA of collateral (half of it is converted at once, with 5% fee)
  const int64_t limit = power_limit( "alice" );
  const PXS_asset before = get_pxs_balance( "alice" );
  HIVE_REQUIRE_ASSERT( collateralized_convert_pixa_to_pxs( "alice", 0, PIXA_asset( 210'010 ), alice_private_key ), NOT_ENOUGH_POWER );
  collateralized_convert_pixa_to_pxs( "alice", 0, PIXA_asset( 209'900 ), alice_private_key );
  const int64_t created = ( get_pxs_balance( "alice" ) - before ).amount.value;
  BOOST_REQUIRE( created > 49'900 && created <= 50'000 );
  BOOST_REQUIRE_EQUAL( power_used( "alice" ), created * 2 );
  BOOST_REQUIRE_LE( power_used( "alice" ), limit );

  // both directions share the power
  HIVE_REQUIRE_ASSERT( convert_pxs_to_pixa( "alice", 0, PXS_asset( 1'000 ), alice_private_key ), NOT_ENOUGH_POWER );
  generate_block();

  // new PXP count at once
  vest( "alice", PIXA_asset( 1'000'000 ) );
  BOOST_REQUIRE( power_limit( "alice" ) >= 199'999 && power_limit( "alice" ) <= 200'000 );
  convert_pxs_to_pixa( "alice", 0, PXS_asset( 25'000 ), alice_private_key );
  BOOST_REQUIRE_EQUAL( power_used( "alice" ), created * 2 + 100'000 );
  generate_block();
  validate_database();

  // new PXS are measured with the minimal price, the one they are created at
  next_days( 8 );
  BOOST_REQUIRE_EQUAL( power_used( "alice" ), 0 );
  set_price( 4'000, 1'000 );
  const PXS_asset second = get_pxs_balance( "alice" );
  collateralized_convert_pixa_to_pxs( "alice", 5, PIXA_asset( 210'000 ), alice_private_key );
  BOOST_REQUIRE_EQUAL( power_used( "alice" ), ( get_pxs_balance( "alice" ) - second ).amount.value );
  generate_block();
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( power_of_leased_pxp )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob)(carol) );
  for( const auto& name : { "alice", "bob", "carol" } )
    fund( name, PXS_asset( 1'000'000 ) );
  activate();
  next_day();

  const VEST_asset half( get_vesting( "alice" ).amount.value / 2 );
  const int64_t limit = power_limit( "alice" );

  // the power goes with the lease
  delegate_vest( "alice", "bob", half, alice_private_key );
  BOOST_REQUIRE_LE( std::abs( power_limit( "alice" ) - limit / 2 ), 1 );
  BOOST_REQUIRE_LE( std::abs( power_limit( "bob" ) - limit * 3 / 2 ), 1 );
  generate_block();

  // together with the same part of what was used, so nobody can use the same PXP twice
  convert_pxs_to_pixa( "bob", 0, PXS_asset( power_limit( "bob" ) / 4 ), bob_private_key );
  const int64_t used = power_used( "bob" );
  BOOST_REQUIRE_LE( power_limit( "bob" ) - used, 3 );
  generate_block();
  delegate_vest( "bob", "carol", VEST_asset( get_vesting( "bob" ).amount.value / 2 ), bob_private_key );
  BOOST_REQUIRE_LE( std::abs( power_used( "carol" ) - used / 3 ), 1 ); // a third of the PXP that bob could use
  BOOST_REQUIRE_LE( std::abs( power_used( "bob" ) - used * 2 / 3 ), 1 );
  BOOST_REQUIRE_GE( power_used( "bob" ) + power_used( "carol" ), used );
  generate_block();
  HIVE_REQUIRE_ASSERT( convert_pxs_to_pixa( "bob", 1, PXS_asset( 2 ), bob_private_key ), NOT_ENOUGH_POWER );
  // own PXP of carol are still free
  convert_pxs_to_pixa( "carol", 1, PXS_asset( limit / 4 - 2 ), carol_private_key );
  HIVE_REQUIRE_ASSERT( convert_pxs_to_pixa( "carol", 2, PXS_asset( 5 ), carol_private_key ), NOT_ENOUGH_POWER );
  generate_block();

  // PXP that are called back come without power until they really return
  const int64_t bob_used = power_used( "bob" );
  delegate_vest( "alice", "bob", VEST_asset( 0 ), alice_private_key );
  BOOST_REQUIRE_LE( std::abs( power_limit( "alice" ) - limit / 2 ), 1 );
  BOOST_REQUIRE_LE( power_limit( "bob" ), limit / 2 + 1 );
  BOOST_REQUIRE_LE( std::abs( power_used( "bob" ) - bob_used / 2 ), 1 );
  BOOST_REQUIRE_EQUAL( power_used( "alice" ), 0 );
  generate_block();
  next_days( 7 );
  BOOST_REQUIRE_LE( std::abs( power_limit( "alice" ) - limit / 2 ), 1 );
  next_day();
  BOOST_REQUIRE_LE( std::abs( power_limit( "alice" ) - limit ), 1 );
  BOOST_REQUIRE_EQUAL( power_used( "bob" ), 0 );
  BOOST_REQUIRE_EQUAL( power_used( "carol" ), 0 );
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( lease_that_is_called_back_at_once )
{ try {
  ACTORS( PIXA_asset( 100'000'000 ), (alice)(cash) );
  ACTORS( PIXA_asset( 1'000'000 ), (victim)(second) );
  fund( "alice", PXS_asset( 100'000'000 ) );
  activate();
  next_day();
  const int64_t limit = power_limit( "alice" );
  convert_pxs_to_pixa( "alice", 0, PXS_asset( limit / 4 ), alice_private_key );
  generate_block();

  BOOST_TEST_MESSAGE( "--- nobody can leave used power with someone else" );
  const VEST_asset vests = get_vesting( "alice" );
  delegate_vest( "alice", "victim", VEST_asset( vests.amount.value / 10 * 9 ), alice_private_key );
  BOOST_REQUIRE_GT( power_used( "victim" ), limit / 10 * 9 - 10 );
  delegate_vest( "alice", "victim", VEST_asset( 0 ), alice_private_key );
  BOOST_REQUIRE_EQUAL( power_used( "victim" ), 0 );
  generate_block();
  // and it gives alice nothing: what she has left is still used up
  BOOST_REQUIRE_LE( power_limit( "alice" ) - power_used( "alice" ), 3 );

  BOOST_TEST_MESSAGE( "--- a power down that is started and cancelled does not free any power" );
  next_days( 8 );
  BOOST_REQUIRE_EQUAL( power_limit( "alice" ), limit );
  convert_pxs_to_pixa( "alice", 1, PXS_asset( limit / 4 ), alice_private_key );
  for( int i = 0; i < 5; ++i )
  {
    withdraw_vesting( "alice", VEST_asset( get_vesting( "alice" ).amount.value / 3 ), alice_private_key );
    delegate_vest( "alice", "second", VEST_asset( vests.amount.value / 10 * ( i + 1 ) ), alice_private_key );
    withdraw_vesting( "alice", VEST_asset( 0 ), alice_private_key );
    BOOST_REQUIRE_LE( power_limit( "alice" ) - power_used( "alice" ), 10 );
    generate_block();
  }
  delegate_vest( "alice", "second", VEST_asset( 0 ), alice_private_key );
  BOOST_REQUIRE_LE( power_limit( "alice" ) - power_used( "alice" ), 10 );
  generate_block();

  BOOST_TEST_MESSAGE( "--- a small lease that comes back does not take the used power of the whole stake with it" );
  withdraw_vesting( "second", get_vesting( "second" ), second_private_key );
  fund( "second", PXS_asset( 1'000'000 ) );
  convert_pxs_to_pixa( "second", 0, PXS_asset( power_limit( "second" ) / 4 ), second_private_key );
  const int64_t used = power_used( "second" );
  delegate_vest( "cash", "second", VEST_asset( 1'800'000'000 ), cash_private_key ); // 1 PIXA
  generate_block();
  delegate_vest( "cash", "second", VEST_asset( 0 ), cash_private_key );
  BOOST_REQUIRE_GE( power_used( "second" ), used - 100 ); // 10% of 1 PIXA
  generate_block();
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( power_down_lowers_the_power )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  activate();
  const int64_t limit = power_limit( "alice" );
  withdraw_vesting( "alice", get_vesting( "alice" ), alice_private_key );
  // the next step of the power down can't be used anymore, like for votes
  BOOST_REQUIRE_LE( std::abs( power_limit( "alice" ) - limit * 12 / 13 ), 1 );
  generate_block();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( lease_during_a_power_down )
{ try {
  // Alice converts as much as she can before the last step of her power down, leases what is left to bob, and the last
  // step goes to carol. All three together have no more than 10% of the PXP that alice had at the beginning.
  ACTORS( PIXA_asset( 14'000'000 ), (alice) );
  ACTORS( PIXA_asset( 1'000 ), (bob)(carol) );
  for( const auto& name : { "alice", "bob", "carol" } )
    fund( name, PXS_asset( 10'000'000 ) );
  activate();
  withdraw_vesting( "alice", VEST_asset( get_vesting( "alice" ).amount.value / 14 * 13 ), alice_private_key );
  auto left = [&]() { return db->get_account( "alice" ).get_total_vesting_withdrawal(); };
  auto step = [&]() { return db->get_account( "alice" ).get_next_vesting_withdrawal(); };
  while( left() > step() + step() )
    generate_blocks( db->get_account( "alice" ).next_vesting_withdrawal );
  generate_blocks( db->get_account( "alice" ).next_vesting_withdrawal );
  BOOST_REQUIRE_EQUAL( left(), step() );
  set_withdraw_vesting_route( "alice", "carol", HIVE_100_PERCENT, true, alice_private_key );
  generate_block();

  const int64_t all = db->get_weekly_conversion_power( get_vesting( "alice" ) ).amount.value + power_limit( "bob" ) + power_limit( "carol" );
  int64_t used = 0;
  uint32_t id = 0;
  auto convert_all = [&]( const std::string& name, const private_key_type& key )
  {
    const int64_t amount = ( power_limit( name ) - power_used( name ) ) / 4;
    if( amount <= 0 )
      return;
    convert_pxs_to_pixa( name, id++, PXS_asset( amount ), key );
    used += amount * 4;
  };

  convert_all( "alice", alice_private_key );
  BOOST_REQUIRE_GT( used, all * 45 / 100 );
  delegate_vest( "alice", "bob", db->get_account( "alice" ).get_effective_vesting_shares(), alice_private_key );
  BOOST_REQUIRE_GE( power_limit( "bob" ), used );
  convert_all( "bob", bob_private_key );
  generate_block();
  generate_blocks( db->get_account( "alice" ).next_vesting_withdrawal );
  BOOST_REQUIRE_EQUAL( left(), VEST_asset( 0 ) );
  BOOST_REQUIRE_GT( power_limit( "carol" ), all * 45 / 100 );
  convert_all( "carol", carol_private_key );
  BOOST_REQUIRE_GT( used, all * 95 / 100 );
  BOOST_REQUIRE_LE( used, all );
  generate_block();
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( never_more_than_the_limit_in_any_seven_days )
{ try {
  // Random conversions of two accounts that lease the same PXP back and forth. Whichever seven days are looked at,
  // the PIXA measured at the requests of both together stay within what their PXP allow.
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob) );
  fund( "alice", PXS_asset( 10'000'000 ) );
  fund( "bob", PXS_asset( 10'000'000 ) );
  activate();
  next_day();

  const int64_t limit = power_limit( "alice" ) + power_limit( "bob" );
  std::mt19937 random( 32 );
  auto roll = [&]( uint32_t n ) { return uint32_t( random() % n ); };
  std::vector< std::pair< time_point_sec, int64_t > > history;
  uint32_t requests = 0;
  uint32_t refused = 0;

  for( int step = 0; step < 1'000; ++step )
  {
    const bool is_alice = roll( 2 ) == 0;
    const std::string name = is_alice ? "alice" : "bob";
    const auto& key = is_alice ? alice_private_key : bob_private_key;
    const std::string other = is_alice ? "bob" : "alice";

    switch( roll( 7 ) )
    {
      case 0: case 1: case 2:
      {
        const int64_t amount = 1 + roll( roll( 2 ) == 0 ? 3'000 : 60'000 );
        const int64_t free = power_limit( name ) - power_used( name );
        if( amount * 4 <= free )
        {
          convert_pxs_to_pixa( name, requests++, PXS_asset( amount ), key );
          history.emplace_back( db->head_block_time(), amount * 4 );
        }
        else
        {
          HIVE_REQUIRE_ASSERT( convert_pxs_to_pixa( name, requests, PXS_asset( amount ), key ), NOT_ENOUGH_POWER );
          ++refused;
        }
        break;
      }
      case 3:
      {
        const int64_t vests = roll( 4 ) == 0 ? 180'000'000 * int64_t( 1 + roll( 10 ) ) : get_vesting( name ).amount.value / 10 * roll( 9 );
        try { delegate_vest( name, other, VEST_asset( vests ), key ); } catch( const fc::exception& ) {}
        break;
      }
      case 4:
      case 5: // a power down that starts or is cancelled
        try { withdraw_vesting( name, VEST_asset( get_vesting( name ).amount.value / 4 * roll( 3 ) ), key ); } catch( const fc::exception& ) {}
        break;
      case 6:
        break;
    }
    generate_block();
    if( roll( 3 ) == 0 )
      generate_blocks( db->head_block_time() + fc::seconds( 1 + roll( 2 * DAY ) ) );
  }

  BOOST_REQUIRE_GT( requests, 50u );
  BOOST_REQUIRE_GT( refused, 20u );
  for( size_t first = 0; first < history.size(); ++first )
  {
    int64_t sum = 0;
    for( size_t i = first; i < history.size() && history[i].first <= history[first].first + fc::days( 7 ); ++i )
      sum += history[i].second;
    BOOST_REQUIRE_LE( sum, limit );
  }
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( payment_never_exceeds_the_measured_value )
{ try {
  ACTORS( PIXA_asset( 10'000'000 ), (alice) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  activate();

  auto finish = [&]()
  {
    generate_blocks( db->get_index< convert_request_index, by_conversion_date >().begin()->get_conversion_date() );
    BOOST_REQUIRE( ( db->get_index< convert_request_index, by_id >().empty() ) );
  };

  BOOST_TEST_MESSAGE( "--- PIXA lost half of its value: half of PXS is enough" );
  PXS_asset pxs_before = get_pxs_balance( "alice" );
  PIXA_asset pixa_before = get_pixa_balance( "alice" );
  convert_pxs_to_pixa( "alice", 0, PXS_asset( 100'000 ), alice_private_key );
  set_price( 4'000 );
  PXS_asset supply_before = db->get_dynamic_global_properties().get_current_pxs_supply();
  finish();
  auto filled = head_block_operations< fill_convert_request_operation >();
  auto returned = head_block_operations< convert_request_returned_operation >();
  BOOST_REQUIRE_EQUAL( filled.size(), 1u );
  BOOST_REQUIRE_EQUAL( returned.size(), 1u );
  BOOST_REQUIRE( filled[0].amount_in == PXS_asset( 50'000 ) && filled[0].amount_out == PIXA_asset( 200'000 ) );
  BOOST_REQUIRE( returned[0].owner == "alice" && returned[0].requestid == 0 && returned[0].amount == PXS_asset( 50'000 ) );
  BOOST_REQUIRE_EQUAL( get_pixa_balance( "alice" ), pixa_before + PIXA_asset( 200'000 ) );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), pxs_before - PXS_asset( 50'000 ) );
  validate_database();

  BOOST_TEST_MESSAGE( "--- the PXS used are rounded up" );
  convert_pxs_to_pixa( "alice", 1, PXS_asset( 1'001 ), alice_private_key ); // measured at 4.004 PIXA
  set_price( 7'000 );
  finish();
  filled = head_block_operations< fill_convert_request_operation >();
  returned = head_block_operations< convert_request_returned_operation >();
  BOOST_REQUIRE( filled[0].amount_out == PIXA_asset( 4'004 ) );
  BOOST_REQUIRE( filled[0].amount_in == PXS_asset( 572 ) ); // 4.004 / 7 = 0.572 exactly
  BOOST_REQUIRE( returned[0].amount == PXS_asset( 429 ) );
  convert_pxs_to_pixa( "alice", 2, PXS_asset( 1'001 ), alice_private_key ); // measured at 7.007 PIXA
  set_price( 9'000 );
  finish();
  filled = head_block_operations< fill_convert_request_operation >();
  returned = head_block_operations< convert_request_returned_operation >();
  BOOST_REQUIRE( filled[0].amount_out == PIXA_asset( 7'007 ) );
  BOOST_REQUIRE( filled[0].amount_in == PXS_asset( 779 ) ); // 7.007 / 9 = 0.77855...
  BOOST_REQUIRE( returned[0].amount == PXS_asset( 222 ) );
  validate_database();

  BOOST_TEST_MESSAGE( "--- PIXA gained value: all PXS are used, at the price of the day" );
  convert_pxs_to_pixa( "alice", 3, PXS_asset( 1'000 ), alice_private_key );
  set_price( 3'000 );
  finish();
  filled = head_block_operations< fill_convert_request_operation >();
  BOOST_REQUIRE( filled[0].amount_in == PXS_asset( 1'000 ) && filled[0].amount_out == PIXA_asset( 3'000 ) );
  BOOST_REQUIRE( head_block_operations< convert_request_returned_operation >().empty() );

  BOOST_TEST_MESSAGE( "--- the price did not change: nothing comes back" );
  convert_pxs_to_pixa( "alice", 4, PXS_asset( 1'000 ), alice_private_key );
  finish();
  filled = head_block_operations< fill_convert_request_operation >();
  BOOST_REQUIRE( filled[0].amount_in == PXS_asset( 1'000 ) && filled[0].amount_out == PIXA_asset( 3'000 ) );
  BOOST_REQUIRE( head_block_operations< convert_request_returned_operation >().empty() );
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( payment_property )
{ try {
  // random prices and amounts: never more PIXA than measured, never more PIXA than the PXS used are worth, and all PXS
  // are either used or returned
  ACTORS( PIXA_asset( 100'000'000 ), (alice) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  activate();
  std::mt19937 random( 5 );
  for( uint32_t i = 0; i < 60; ++i )
  {
    const int64_t price_before = 100 + random() % 9'000;
    const int64_t price_after = 100 + random() % 9'000;
    const int64_t amount = 1 + random() % ( i % 2 == 0 ? 50 : 20'000 );
    set_price( price_before );
    const int64_t measured = ( PXS_asset( amount ) * db->get_pxs_price() ).amount.value;
    if( measured == 0 )
      continue;
    convert_pxs_to_pixa( "alice", i, PXS_asset( amount ), alice_private_key );
    set_price( price_after );
    generate_blocks( db->get_index< convert_request_index, by_conversion_date >().begin()->get_conversion_date() );
    const auto filled = head_block_operations< fill_convert_request_operation >();
    const auto returned = head_block_operations< convert_request_returned_operation >();
    BOOST_REQUIRE_EQUAL( filled.size(), 1u );
    const int64_t used = filled[0].amount_in.amount.value;
    const int64_t paid = filled[0].amount_out.amount.value;
    BOOST_REQUIRE_EQUAL( used + ( returned.empty() ? 0 : returned[0].amount.amount.value ), amount );
    BOOST_REQUIRE_LE( paid, measured );
    BOOST_REQUIRE_LE( paid, ( PXS_asset( used ) * db->get_pxs_price() ).amount.value );
    if( price_after <= price_before )
      BOOST_REQUIRE( returned.empty() );
    else
      BOOST_REQUIRE_EQUAL( paid, measured );
    next_days( i % 4 == 0 ? 8 : 0 );
  }
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( stake_has_to_exceed_held_pxs )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob) );
  fund( "alice", PIXA_asset( 10'000'000 ) );
  fund( "bob", PIXA_asset( 10'000'000 ) );
  // PXP are worth 1,000 PIXA, that is 500 PXS. 490 PXS are held already, in all the places that count.
  fund( "alice", PXS_asset( 490'000 ) );
  transfer_to_savings( "alice", "alice", pxs( 200'000 ), "", alice_private_key );
  activate();
  db_plugin->debug_update( [&]( database& chain )
  {
    chain.modify( chain.get_account( "alice" ), [&]( account_object& a )
    {
      a.access_pxs_rewards().transfer_from( a.access_pxs_balance(), PXS_asset( 100'000 ) );
    } );
  } );
  generate_block();
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), PXS_asset( 190'000 ) );

  // 10 PXS more are too much, a bit less is fine
  HIVE_REQUIRE_ASSERT( collateralized_convert_pixa_to_pxs( "alice", 0, PIXA_asset( 43'000 ), alice_private_key ), NOT_ENOUGH_STAKE );
  collateralized_convert_pixa_to_pxs( "alice", 0, PIXA_asset( 41'000 ), alice_private_key );
  generate_block();
  HIVE_REQUIRE_ASSERT( collateralized_convert_pixa_to_pxs( "alice", 1, PIXA_asset( 2'000 ), alice_private_key ), NOT_ENOUGH_STAKE );

  // leased PXP give power, but they are not own ones
  vest( "bob", PIXA_asset( 1'000'000 ) );
  delegate_vest( "bob", "alice", VEST_asset( get_vesting( "bob" ).amount.value / 2 ), bob_private_key );
  generate_block();
  HIVE_REQUIRE_ASSERT( collateralized_convert_pixa_to_pxs( "alice", 1, PIXA_asset( 2'000 ), alice_private_key ), NOT_ENOUGH_STAKE );
  // PXP that are leased out are own ones: bob leased out half of its stake and can still hold PXS worth almost all of it
  fund( "bob", PXS_asset( 980'000 ) );
  generate_block();
  collateralized_convert_pixa_to_pxs( "bob", 1, PIXA_asset( 42'000 ), bob_private_key );
  generate_block();
  HIVE_REQUIRE_ASSERT( collateralized_convert_pixa_to_pxs( "bob", 2, PIXA_asset( 42'000 ), bob_private_key ), NOT_ENOUGH_STAKE );

  // PXS that are sent away don't count; receiving PXS is never blocked
  transfer( "alice", "bob", pxs( 100'000 ), "", alice_private_key );
  collateralized_convert_pixa_to_pxs( "alice", 1, PIXA_asset( 42'000 ), alice_private_key );
  generate_block();
  // staked PIXA raise the cap
  vest( "bob", PIXA_asset( 1'000'000 ) );
  collateralized_convert_pixa_to_pxs( "bob", 2, PIXA_asset( 42'000 ), bob_private_key );
  generate_block();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( creation_of_pxs_stops_at_the_debt_ratio )
{ try {
  ACTORS( PIXA_asset( 100'000'000 ), (alice) );
  fund( "alice", PIXA_asset( 100'000'000 ) );
  activate();

  // looks for a price that gives wanted ratio
  auto set_ratio = [&]( uint16_t percent )
  {
    int64_t low = 100, high = 1'000'000;
    while( low < high )
    {
      const int64_t middle = ( low + high ) / 2;
      set_price( middle );
      if( db->calculate_PXS_percent() < percent )
        low = middle + 1;
      else
        high = middle;
    }
    set_price( low );
    BOOST_REQUIRE_EQUAL( db->calculate_PXS_percent(), percent );
  };

  const auto& gpo = db->get_dynamic_global_properties();
  set_ratio( 999 );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_print_rate(), HIVE_100_PERCENT );
  set_ratio( 1'000 );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_print_rate(), HIVE_100_PERCENT );
  set_ratio( 1'250 );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_print_rate(), HIVE_100_PERCENT / 2 );
  collateralized_convert_pixa_to_pxs( "alice", 0, PIXA_asset( 10'000 ), alice_private_key );
  set_ratio( 1'499 );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_print_rate(), 20 );
  collateralized_convert_pixa_to_pxs( "alice", 1, PIXA_asset( 10'000 ), alice_private_key );
  // the last step to 15% is refused even when there is still room before the conversion
  issue_funds( "alice", PIXA_asset( 1'000 ) );
  generate_block();
  set_ratio( 1'500 );
  BOOST_REQUIRE_EQUAL( gpo.get_pxs_print_rate(), 0 );
  HIVE_REQUIRE_ASSERT( collateralized_convert_pixa_to_pxs( "alice", 2, PIXA_asset( 10'000 ), alice_private_key ), "dgpo.get_pxs_print_rate() > 0" );
  // the other direction lowers the debt and stays open
  convert_pxs_to_pixa( "alice", 2, PXS_asset( 10 ), alice_private_key );
  generate_block();
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( proposals_are_cut_by_the_debt_ratio )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob)(carol) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  issue_funds( db->get_treasury_name(), PXS_asset( 500'000'000 ) );
  vest( "carol", PIXA_asset( 100'000'000 ) );
  generate_block();
  activate();

  const auto start = db->head_block_time();
  const int64_t proposal = create_proposal( "alice", "bob", start, start + fc::days( 100 ), PXS_asset( 48'000 ), alice_private_key, alice_post_key );
  vote_proposal( "carol", { proposal }, true, carol_private_key );
  generate_blocks( db->head_block_time() + fc::seconds( HIVE_DELAYED_VOTING_TOTAL_INTERVAL_SECONDS ) );

  // pays one hour, 2 PXS
  auto payment = [&]() -> PXS_asset
  {
    generate_blocks( get_nr_blocks_until_proposal_maintenance_block() );
    const auto paid = head_block_operations< proposal_pay_operation >();
    BOOST_REQUIRE_LE( paid.size(), 1u );
    return paid.empty() ? PXS_asset( 0 ) : paid[0].payment;
  };
  auto set_rate = [&]( uint16_t rate )
  {
    for( int64_t price = 1'000; ; price += 25 )
    {
      set_price( price );
      if( db->get_dynamic_global_properties().get_pxs_print_rate() <= rate )
        break;
    }
  };

  payment();
  const PXS_asset before = get_pxs_balance( "bob" );
  BOOST_REQUIRE_EQUAL( payment(), PXS_asset( 2'000 ) );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "bob" ), before + PXS_asset( 2'000 ) );

  set_rate( 5'000 );
  payment();
  const int64_t rate = db->get_dynamic_global_properties().get_pxs_print_rate();
  BOOST_REQUIRE( rate > 4'500 && rate <= 5'000 );
  const PXS_asset cut = payment();
  BOOST_REQUIRE_LE( std::abs( cut.amount.value - 2'000 * rate / HIVE_100_PERCENT ), 2 ); // the rate moves a bit with every block

  set_rate( 0 );
  payment();
  const PXS_asset stopped = get_pxs_balance( "bob" );
  BOOST_REQUIRE_EQUAL( payment(), PXS_asset( 0 ) );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "bob" ), stopped );

  // what was not paid is not paid later
  set_price( 1'000 );
  payment();
  BOOST_REQUIRE_EQUAL( payment(), PXS_asset( 2'000 ) );
  validate_database();
} FC_LOG_AND_RETHROW() }

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Lists of the witnesses

BOOST_AUTO_TEST_CASE( seventeen_witnesses_are_needed )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob) );
  fund( "alice", PIXA_asset( 1'000'000 ) );
  activate();

  publish( witnesses( 16 ), "transfer_blacklist_add", { "alice" } );
  generate_block();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 16u );
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  transfer( "alice", "bob", pixa( 1'000 ), "", alice_private_key );
  publish( witnesses( 21 ), "vote_blacklist_add", { "bob" } ); // the other list has nothing to do with it
  generate_block();
  BOOST_REQUIRE( vote_restricted( "bob" ) && !transfer_restricted( "bob" ) && !vote_restricted( "alice" ) );

  // publishing twice counts once
  publish( witnesses( 1 ), "transfer_blacklist_add", { "alice" } );
  generate_block();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 16u );
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );

  // the restriction starts with the operation of the 17th, in the middle of a block
  transfer( "alice", "bob", pixa( 1'001 ), "", alice_private_key );
  publish( { witness( 16 ) }, "transfer_blacklist_add", { "alice" } );
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  HIVE_REQUIRE_ASSERT( transfer( "alice", "bob", pixa( 1'002 ), "", alice_private_key ), TRANSFER_BLOCKED );
  generate_block();
  auto changes = head_block_operations< account_restriction_changed_operation >();
  BOOST_REQUIRE_EQUAL( changes.size(), 1u );
  BOOST_REQUIRE( changes[0].account == "alice" && changes[0].blacklist == "transfer" && changes[0].restricted );
  // PXS and PIXA can still be received
  transfer( "bob", "alice", pixa( 1 ), "", bob_private_key );
  generate_block();
  check_restriction_counts();

  // and ends with the first one that takes the name off
  publish( { witness( 3 ) }, "transfer_blacklist_remove", { "alice", "bob" } ); // bob is not on its list, no problem
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  transfer( "alice", "bob", pixa( 1'000 ), "", alice_private_key );
  generate_block();
  changes = head_block_operations< account_restriction_changed_operation >();
  BOOST_REQUIRE_EQUAL( changes.size(), 1u );
  BOOST_REQUIRE( changes[0].account == "alice" && changes[0].blacklist == "transfer" && !changes[0].restricted );
  check_restriction_counts();

  publish( witnesses( 21 ), "transfer_blacklist_remove", { "alice" } );
  publish( witnesses( 21 ), "vote_blacklist_remove", { "bob" } );
  generate_block();
  BOOST_REQUIRE( !db->has_restrictions() );
  check_restriction_counts();
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( list_rules )
{ try {
  ACTORS( PIXA_asset( 1'000 ), (alice)(bob) );
  activate();
  const std::string w = witness( 1 );
  auto push = [&]( const witness_set_properties_operation& op ) { push_transaction( op, init_account_priv_key ); };

  // unknown accounts, also names that are too long to be an account
  BOOST_REQUIRE_THROW( push( lists( w, "transfer_blacklist_add", { "nobody" } ) ), fc::exception );
  BOOST_REQUIRE_THROW( push( lists( w, "transfer_blacklist_remove", { "nobody" } ) ), fc::exception );
  {
    auto op = lists( w, "transfer_blacklist_add", {} );
    op.props[ "transfer_blacklist_add" ] = fc::raw::pack_to_vector( std::vector< std::string >{ "alicealicealicealice" } );
    BOOST_REQUIRE_THROW( push( op ), fc::exception );
    op.props[ "transfer_blacklist_add" ] = std::vector< char >{ 1, 5, 'a' }; // shorter than it says
    BOOST_REQUIRE_THROW( push( op ), fc::exception );
    op.props[ "transfer_blacklist_add" ] = std::vector< char >(); // nothing at all is the same as no names
    push( op );
    generate_block();
  }

  // accounts that can't be named
  for( const auto& name : { std::string( db->get_treasury_name() ), std::string( HIVE_NULL_ACCOUNT ), std::string( HIVE_TEMP_ACCOUNT ), std::string( HIVE_MINER_ACCOUNT ) } )
  {
    HIVE_REQUIRE_ASSERT( push( lists( w, "transfer_blacklist_add", { name } ) ), "can_be_blacklisted( name ) && \"blacklist_protected_account\"" );
    HIVE_REQUIRE_ASSERT( push( lists( w, "vote_blacklist_add", { name } ) ), "can_be_blacklisted( name ) && \"blacklist_protected_account\"" );
  }

  // the same name added and removed in one operation
  auto both = lists( w, "transfer_blacklist_add", { "alice", "bob" } );
  both.props[ "transfer_blacklist_remove" ] = fc::raw::pack_to_vector( names_t{ "bob" } );
  HIVE_REQUIRE_ASSERT( push( both ), "names_to_add.find( name ) == names_to_add.end() && \"blacklist_add_and_remove\"" );
  // on different lists it is fine
  both.props.erase( "transfer_blacklist_remove" );
  both.props[ "vote_blacklist_remove" ] = fc::raw::pack_to_vector( names_t{ "bob" } );
  both.props[ "vote_blacklist_add" ] = fc::raw::pack_to_vector( names_t{ "alice", w } ); // a witness can name itself
  push( both );
  generate_block();
  BOOST_REQUIRE_EQUAL( db->get_witness( w ).transfer_blacklist_size, 2 );
  BOOST_REQUIRE_EQUAL( db->get_witness( w ).vote_blacklist_size, 2 );

  // only with the key of the witness
  auto wrong_key = lists( w, "transfer_blacklist_add", { "alice" } );
  wrong_key.props[ "key" ] = fc::raw::pack_to_vector( alice_public_key );
  BOOST_REQUIRE_THROW( push_transaction( wrong_key, alice_private_key ), fc::exception );
  wrong_key.owner = "alice"; // not a witness
  BOOST_REQUIRE_THROW( push_transaction( wrong_key, alice_private_key ), fc::exception );
  check_restriction_counts();
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( list_sizes )
{ try {
  names_t all;
  for( const auto& data : performance::generate_accounts( this, PIXA_HF32_BLACKLIST_MAX_NAMES_PER_OP + 1, NO_VESTING ) )
    all.insert( data.account );
  generate_block();
  activate();
  const char* const TOO_MANY = "count <= PIXA_HF32_BLACKLIST_MAX_NAMES_PER_OP && \"blacklist_names_per_operation\"";
  const std::string w = witness( 1 );

  names_t most( all );
  most.erase( most.begin() );
  BOOST_REQUIRE_EQUAL( most.size(), 400u );
  HIVE_REQUIRE_ASSERT( push_transaction( lists( w, "transfer_blacklist_add", all ), init_account_priv_key ), TOO_MANY );
  push_transaction( lists( w, "transfer_blacklist_add", most ), init_account_priv_key );
  generate_block();
  BOOST_REQUIRE_EQUAL( db->get_witness( w ).transfer_blacklist_size, 400 );

  // added and removed names are counted together, those of the other list are not
  auto op = lists( w, "transfer_blacklist_remove", most );
  op.props[ "transfer_blacklist_add" ] = fc::raw::pack_to_vector( names_t{ *all.begin() } );
  HIVE_REQUIRE_ASSERT( push_transaction( op, init_account_priv_key ), TOO_MANY );
  op.props.erase( "transfer_blacklist_add" );
  op.props[ "vote_blacklist_add" ] = fc::raw::pack_to_vector( most );
  push_transaction( op, init_account_priv_key );
  generate_block();
  BOOST_REQUIRE_EQUAL( db->get_witness( w ).transfer_blacklist_size, 0 );
  BOOST_REQUIRE_EQUAL( db->get_witness( w ).vote_blacklist_size, 400 );
  check_restriction_counts();

  // a number of names that is a lie is refused before anything is read
  op = lists( w, "transfer_blacklist_add", {} );
  op.props[ "transfer_blacklist_add" ] = std::vector< char >{ char( 0xFF ), char( 0xFF ), char( 0xFF ), char( 0xFF ), char( 0x0F ) };
  HIVE_REQUIRE_ASSERT( push_transaction( op, init_account_priv_key ), TOO_MANY );

  // the whole transaction of 17 witnesses with 400 names on both lists fits in a block, the first of them pays for it
  vest( witness( 2 ), PIXA_asset( 200'000'000 ) );
  generate_block();
  signed_transaction tx = make_tx();
  for( const auto& name : witnesses( 17, 2 ) )
  {
    auto both = lists( name, "transfer_blacklist_add", most );
    both.props[ "vote_blacklist_add" ] = fc::raw::pack_to_vector( most );
    tx.operations.push_back( both );
  }
  push_transaction( tx, init_account_priv_key );
  generate_block();
  BOOST_REQUIRE( transfer_restricted( *most.begin() ) && vote_restricted( *most.rbegin() ) );
  BOOST_REQUIRE( !transfer_restricted( *all.begin() ) );
  check_restriction_counts();

  // at most 5,000 names on a list
  db_plugin->debug_update( [=]( database& chain )
  {
    chain.modify( chain.get_witness( w ), []( witness_object& obj ) { obj.transfer_blacklist_size = PIXA_HF32_BLACKLIST_MAX_NAMES - 1; } );
  } );
  HIVE_REQUIRE_ASSERT( push_transaction( lists( w, "transfer_blacklist_add", { *all.begin(), *most.begin() } ), init_account_priv_key ),
    "size <= PIXA_HF32_BLACKLIST_MAX_NAMES && \"blacklist_size\"" );
  push_transaction( lists( w, "transfer_blacklist_add", { *all.begin() } ), init_account_priv_key );
  BOOST_REQUIRE_EQUAL( db->get_witness( w ).transfer_blacklist_size, 5'000 );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( only_counting_witnesses_count )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(extra1)(extra2) );
  witness_create( "extra1", extra1_private_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
  witness_create( "extra2", extra2_private_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
  generate_block();
  activate();

  // 16 of the 21 and two witnesses without votes
  publish( witnesses( 16 ), "transfer_blacklist_add", { "alice" } );
  publish( { "extra1", "extra2" }, "transfer_blacklist_add", { "alice" } );
  next_round();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 16u );
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  check_restriction_counts();

  // more votes than one of the others: the names on its list count from the next round, without publishing them again
  set_votes( { "extra1" }, 300 );
  generate_block();
  if( db->head_block_num() % HIVE_MAX_WITNESSES != 0 )
    BOOST_REQUIRE( !db->find_blacklist_witnesses()->contains( "extra1" ) );
  next_round();
  BOOST_REQUIRE( db->find_blacklist_witnesses()->contains( "extra1" ) );
  BOOST_REQUIRE( db->find_blacklist_witnesses()->witnesses[0] == "extra1" ); // ordered by votes
  // votes are equal, so the last by name left: "initminer9", one of those that name alice
  BOOST_REQUIRE( !db->find_blacklist_witnesses()->contains( "initminer9" ) );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 16u );
  check_restriction_counts();
  publish( { witness( 16 ) }, "transfer_blacklist_add", { "alice" } );
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  generate_block();

  // less than 1% of all PXP is not enough, even when nobody else is left
  set_votes( witnesses( 21 ), 99 );
  next_round();
  BOOST_REQUIRE_EQUAL( int( db->find_blacklist_witnesses()->size ), 1 );
  check_restriction_counts();
  set_votes( witnesses( 21 ), 101 );
  next_round();
  BOOST_REQUIRE_EQUAL( int( db->find_blacklist_witnesses()->size ), 21 );
  check_restriction_counts();
  next_round(); // all of them are in the schedule again

  // a witness that turned its key off does not count from the next round on
  {
    witness_update_operation op;
    op.owner = "extra1";
    op.url = "url";
    op.block_signing_key = public_key_type();
    op.fee = pixa( 0 );
    push_transaction( op, extra1_private_key );
  }
  // it is still in the schedule, so it misses its blocks
  auto next_block = [&]()
  {
    int missed = 0;
    while( missed < HIVE_MAX_WITNESSES && db->get_witness( db->get_scheduled_witness( missed + 1 ) ).signing_key == public_key_type() )
      ++missed;
    generate_block( 0, committee, missed );
  };
  while( ( db->head_block_num() + 1 ) % HIVE_MAX_WITNESSES != 0 )
  {
    next_block();
    BOOST_REQUIRE( db->find_blacklist_witnesses()->contains( "extra1" ) );
  }
  next_block();
  BOOST_REQUIRE( !db->find_blacklist_witnesses()->contains( "extra1" ) );
  check_restriction_counts();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( seven_more_days_after_a_change_of_witnesses )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob)(extra) );
  fund( "alice", PIXA_asset( 1'000'000 ) );
  witness_create( "extra", extra_private_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
  generate_block();
  activate();
  restrict_transfers( { "alice" } );
  generate_block();

  auto replace = [&]( const std::string& in, const std::string& out )
  {
    set_votes( { in }, 300 );
    set_votes( { out }, 1 );
    next_round();
    BOOST_REQUIRE( db->find_blacklist_witnesses()->contains( in ) && !db->find_blacklist_witnesses()->contains( out ) );
  };

  BOOST_TEST_MESSAGE( "--- alice voted one of the 17 out: the restriction lasts for seven days" );
  replace( "extra", witness( 0 ) );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 16u );
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  const auto end = db->head_block_time() + fc::days( 7 );
  BOOST_REQUIRE( db->find_account_restriction( db->get_account( "alice" ), blacklist_type::transfer )->get_grace_end() == end );
  check_restriction_counts();

  BOOST_TEST_MESSAGE( "--- a witness that is on her side can't end it by adding and removing her name" );
  publish( { "extra" }, "transfer_blacklist_add", { "alice" } );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 17u );
  generate_block();
  publish( { "extra" }, "transfer_blacklist_remove", { "alice" } );
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  HIVE_REQUIRE_ASSERT( transfer( "alice", "bob", pixa( 1 ), "", alice_private_key ), TRANSFER_BLOCKED );
  generate_block();
  BOOST_REQUIRE( db->find_account_restriction( db->get_account( "alice" ), blacklist_type::transfer )->get_grace_end() == end );
  check_restriction_counts();

  BOOST_TEST_MESSAGE( "--- the next change does not make it longer" );
  generate_blocks( db->head_block_time() + fc::days( 3 ) );
  set_votes( { witness( 1 ) }, 1 ); // another of the 17 out
  next_round();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 15u );
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  BOOST_REQUIRE( db->find_account_restriction( db->get_account( "alice" ), blacklist_type::transfer )->get_grace_end() == end );
  generate_blocks( end - fc::seconds( HIVE_BLOCK_INTERVAL ) );
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  check_restriction_counts();
  generate_block();
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  auto changes = head_block_operations< account_restriction_changed_operation >();
  BOOST_REQUIRE( changes.size() == 1 && changes[0].account == "alice" && !changes[0].restricted );
  transfer( "alice", "bob", pixa( 1 ), "", alice_private_key );
  generate_block();
  check_restriction_counts();

  BOOST_TEST_MESSAGE( "--- the majority comes back within the seven days: the restriction stays without a break" );
  set_votes( { "extra" }, 1 );
  set_votes( { witness( 0 ), witness( 1 ) }, 200 );
  next_round();
  BOOST_REQUIRE( transfer_restricted( "alice" ) ); // from the lists that were still there
  set_votes( { witness( 1 ) }, 1 );
  next_round();
  BOOST_REQUIRE( transfer_restricted( "alice" ) && count( "alice" ) == 16u );
  generate_blocks( db->head_block_time() + fc::days( 6 ) );
  set_votes( { witness( 1 ) }, 200 );
  next_round();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 17u );
  check_restriction_counts();
  // the witness that was away counts again, so one that takes the name off ends the restriction at once
  publish( { witness( 5 ) }, "transfer_blacklist_remove", { "alice" } );
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  generate_block();
  publish( { witness( 5 ) }, "transfer_blacklist_add", { "alice" } );
  generate_blocks( db->head_block_time() + fc::days( 8 ) );
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  check_restriction_counts();

  BOOST_TEST_MESSAGE( "--- during the seven days a witness that takes the name off ends the restriction at once" );
  set_votes( { witness( 1 ) }, 1 );
  next_round();
  BOOST_REQUIRE( transfer_restricted( "alice" ) && count( "alice" ) == 16u );
  publish( { witness( 5 ) }, "transfer_blacklist_remove", { "alice" } );
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  transfer( "alice", "bob", pixa( 1 ), "", alice_private_key );
  generate_block();
  publish( { witness( 5 ) }, "transfer_blacklist_add", { "alice" } ); // 16 are not enough to start it again
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  generate_block();
  check_restriction_counts();
  // the one that was voted out can end it as well
  set_votes( { witness( 1 ) }, 200 );
  next_round();
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  set_votes( { witness( 1 ) }, 1 );
  next_round();
  BOOST_REQUIRE( transfer_restricted( "alice" ) && count( "alice" ) == 16u );
  publish( { witness( 1 ) }, "transfer_blacklist_remove", { "alice" } );
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  generate_block();
  check_restriction_counts();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( friendly_witness_cannot_end_the_seven_days )
{ try {
  // Alice has a witness on her side ("friend"). She votes one of the 17 out, and the friend, that names her too, takes
  // the name off. Whenever the friend started to name her, what the 17 said lasts for seven days.
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob)(friend1)(neutral) );
  fund( "alice", PIXA_asset( 1'000'000 ) );
  witness_create( "friend1", friend1_private_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
  witness_create( "neutral", neutral_private_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
  generate_block();
  activate();

  auto start_again = [&]()
  {
    set_votes( witnesses( 21 ), 200 );
    set_votes( { "friend1", "neutral" }, 1 );
    publish( { "friend1" }, "transfer_blacklist_remove", { "alice" } );
    next_round();
    generate_blocks( db->head_block_time() + fc::days( 8 ) );
    next_round();
    restrict_transfers( { "alice" } );
    generate_block();
    BOOST_REQUIRE( transfer_restricted( "alice" ) && count( "alice" ) == 17u );
    check_restriction_counts();
  };
  auto friend_takes_it_off = [&]( const fc::microseconds& remaining )
  {
    signed_transaction tx = make_tx();
    tx.operations.push_back( lists( "friend1", "transfer_blacklist_remove", { "alice" } ) );
    transfer_operation send;
    send.from = "alice";
    send.to = "bob";
    send.amount = pixa( 1'000 );
    tx.operations.push_back( send );
    HIVE_REQUIRE_ASSERT( push_transaction( tx, { init_account_priv_key, alice_private_key } ), TRANSFER_BLOCKED );
    tx.operations.pop_back();
    push_transaction( tx, init_account_priv_key );
    BOOST_REQUIRE( transfer_restricted( "alice" ) );
    generate_block();
    BOOST_REQUIRE_EQUAL( count( "alice" ), 16u );
    check_restriction_counts();
    generate_blocks( db->head_block_time() + remaining - fc::minutes( 10 ) );
    BOOST_REQUIRE( transfer_restricted( "alice" ) );
    generate_blocks( db->head_block_time() + fc::minutes( 10 ) );
    BOOST_REQUIRE( !transfer_restricted( "alice" ) );
    check_restriction_counts();
  };

  BOOST_TEST_MESSAGE( "--- the friend already counts" );
  start_again();
  set_votes( { "friend1" }, 200 );
  set_votes( { witness( 20 ) }, 1 ); // one that doesn't name her
  next_round();
  publish( { "friend1" }, "transfer_blacklist_add", { "alice" } );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 18u );
  set_votes( { "neutral" }, 200 );
  set_votes( { witness( 0 ) }, 1 );
  next_round();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 17u );
  friend_takes_it_off( fc::days( 7 ) );

  BOOST_TEST_MESSAGE( "--- the friend enters in the same round as one of the 17 leaves" );
  start_again();
  publish( { "friend1" }, "transfer_blacklist_add", { "alice" } );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 17u );
  set_votes( { "friend1" }, 200 );
  set_votes( { witness( 0 ) }, 1 );
  next_round();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 17u );
  friend_takes_it_off( fc::days( 7 ) );

  BOOST_TEST_MESSAGE( "--- the friend enters during the seven days, when a second of the 17 leaves" );
  start_again();
  set_votes( { "neutral" }, 200 );
  set_votes( { witness( 0 ) }, 1 );
  next_round();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 16u );
  generate_blocks( db->head_block_time() + fc::days( 2 ) );
  publish( { "friend1" }, "transfer_blacklist_add", { "alice" } );
  set_votes( { "friend1" }, 200 );
  set_votes( { witness( 1 ) }, 1 );
  next_round();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 16u );
  {
    // 15 of the 17 are left, and the two that were voted out within seven days: it ends when the first of them is too old
    signed_transaction tx = make_tx();
    tx.operations.push_back( lists( "friend1", "transfer_blacklist_remove", { "alice" } ) );
    push_transaction( tx, init_account_priv_key );
    BOOST_REQUIRE( transfer_restricted( "alice" ) );
    generate_block();
    check_restriction_counts();
    generate_blocks( db->head_block_time() + fc::days( 5 ) - fc::minutes( 10 ) );
    BOOST_REQUIRE( transfer_restricted( "alice" ) );
    generate_blocks( db->head_block_time() + fc::minutes( 10 ) );
    BOOST_REQUIRE( !transfer_restricted( "alice" ) );
    check_restriction_counts();
  }
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( witnesses_taking_turns_cannot_prolong )
{ try {
  // Someone with enough votes for a single place among the 21 brings 17 witnesses in, one after the other. All of them
  // name alice and did count within the last seven days, but never at the same time.
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob) );
  fund( "alice", PIXA_asset( 1'000'000 ) );
  std::vector< std::string > turns;
  for( char c = 'a'; c <= 'q'; ++c )
  {
    turns.push_back( std::string( "turn" ) + c );
    account_create( turns.back(), init_account_pub_key );
    vest( turns.back(), PIXA_asset( 1'000'000 ) );
    witness_create( turns.back(), init_account_priv_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
  }
  generate_block();
  activate();
  BOOST_REQUIRE_EQUAL( turns.size(), 17u );
  for( const auto& name : turns )
    publish( { name }, "transfer_blacklist_add", { "alice" } );
  set_votes( { witness( 20 ) }, 1 ); // the place they take
  generate_block();

  auto rotate = [&]()
  {
    for( const auto& name : turns )
    {
      set_votes( turns, 1 );
      set_votes( { name }, 300 );
      next_round();
    }
  };

  BOOST_TEST_MESSAGE( "--- they can't start a restriction" );
  rotate();
  BOOST_REQUIRE_EQUAL( count( "alice" ), 1u );
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  check_restriction_counts();

  BOOST_TEST_MESSAGE( "--- and they can't keep one for longer than seven days after the others took the name off" );
  restrict_transfers( { "alice" } );
  generate_block();
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  rotate();
  publish( witnesses( 17 ), "transfer_blacklist_remove", { "alice" } );
  generate_block();
  const auto end = db->head_block_time() + fc::days( 7 );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 1u );
  check_restriction_counts();
  while( transfer_restricted( "alice" ) && db->head_block_time() < end )
  {
    rotate();
    check_restriction_counts();
    generate_blocks( db->head_block_time() + fc::days( 2 ) );
  }
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  transfer( "alice", "bob", pixa( 1 ), "", alice_private_key );
  generate_block();
  rotate();
  BOOST_REQUIRE( !transfer_restricted( "alice" ) );
  check_restriction_counts();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( all_witnesses_with_full_lists_change_at_once )
{ try {
  // The most work a block can have with the lists: all 21 counting witnesses are replaced, and all 42 have 5,000 names on
  // both lists.
  std::vector< std::string > others;
  for( char c = 'a'; c <= 'u'; ++c )
  {
    others.push_back( std::string( "other" ) + c );
    account_create( others.back(), init_account_pub_key );
    vest( others.back(), PIXA_asset( 1'000'000 ) );
    witness_create( others.back(), init_account_priv_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
    generate_block();
  }
  BOOST_REQUIRE_EQUAL( others.size(), 21u );
  names_t names;
  for( const auto& data : performance::generate_accounts( this, PIXA_HF32_BLACKLIST_MAX_NAMES, NO_VESTING ) )
    names.insert( data.account );
  BOOST_REQUIRE_EQUAL( names.size(), 5'000u );
  generate_block();
  activate();
  set_votes( others, 1 );

  auto time_of = [&]( const char* what, const std::function< void() >& work )
  {
    const auto start = fc::time_point::now();
    work();
    BOOST_TEST_MESSAGE( what << ": " << ( fc::time_point::now() - start ).count() / 1000 << " ms" );
  };
  auto before_round = [&]()
  {
    while( ( db->head_block_num() + 1 ) % HIVE_MAX_WITNESSES != 0 )
      generate_block();
  };

  auto current = witnesses( 21 );
  for( const auto& group : { current, others } )
    for( const auto& name : group )
      db_plugin->debug_update( [=]( database& chain )
      {
        const auto& w = chain.get_witness( name );
        chain.update_witness_blacklist( w, blacklist_type::transfer, names, {} );
        chain.update_witness_blacklist( w, blacklist_type::vote, names, {} );
      } );
  generate_block();
  BOOST_REQUIRE( transfer_restricted( *names.begin() ) && vote_restricted( *names.rbegin() ) );
  time_of( "an ordinary block", [&]() { generate_block(); } );

  before_round();
  set_votes( current, 1 );
  set_votes( others, 200 );
  time_of( "block that changes all 21 witnesses with full lists", [&]() { generate_block(); } );
  BOOST_REQUIRE( db->find_blacklist_witnesses()->contains( others[0] ) && !db->find_blacklist_witnesses()->contains( current[0] ) );
  BOOST_REQUIRE_EQUAL( count( *names.begin() ), 21u );
  check_restriction_counts();

  before_round();
  set_votes( others, 1 );
  time_of( "block after which nobody counts", [&]() { generate_block(); } );
  BOOST_REQUIRE_EQUAL( count( *names.begin() ), 0u );
  BOOST_REQUIRE( transfer_restricted( *names.begin() ) );
  check_restriction_counts();
  time_of( "blocks of seven days, 10,000 restrictions end", [&]() { generate_blocks( db->head_block_time() + fc::days( 7 ) ); } );
  BOOST_REQUIRE( !transfer_restricted( *names.begin() ) && !vote_restricted( *names.rbegin() ) );
  BOOST_REQUIRE( ( db->get_index< account_restriction_index, by_id >().empty() ) );
  check_restriction_counts();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( votes_and_transfer_in_one_transaction )
{ try {
  // an account with most of the PXP votes a witness of the 17 out and sends its funds in the same transaction
  ACTORS( PIXA_asset( 10'000'000'000 ), (alice)(bob)(extra) );
  fund( "alice", PIXA_asset( 1'000'000 ) );
  witness_create( "extra", extra_private_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
  generate_blocks( db->head_block_time() + fc::seconds( HIVE_DELAYED_VOTING_TOTAL_INTERVAL_SECONDS ) );
  activate();
  restrict_transfers( { "alice" } );
  generate_block();

  signed_transaction tx = make_tx();
  account_witness_vote_operation vote;
  vote.account = "alice";
  vote.witness = "extra";
  tx.operations.push_back( vote );
  transfer_operation send;
  send.from = "alice";
  send.to = "bob";
  send.amount = pixa( 1'000'000 );
  tx.operations.push_back( send );
  HIVE_REQUIRE_ASSERT( push_transaction( tx, alice_private_key ), TRANSFER_BLOCKED );

  tx.operations.pop_back();
  push_transaction( tx, alice_private_key );
  generate_block();
  HIVE_REQUIRE_ASSERT( push_transaction( send, alice_private_key ), TRANSFER_BLOCKED );
  next_round();
  BOOST_REQUIRE( db->find_blacklist_witnesses()->contains( "extra" ) );
  HIVE_REQUIRE_ASSERT( push_transaction( send, alice_private_key ), TRANSFER_BLOCKED );
  check_restriction_counts();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( random_lists_and_votes )
{ try {
  // whatever happens to lists and witnesses, the numbers in the state are right and the restrictions follow the rules
  std::vector< std::string > accounts;
  for( const auto& data : performance::generate_accounts( this, 8, NO_VESTING ) )
    accounts.push_back( data.account );
  ACTORS( PIXA_asset( 1'000'000 ), (extra1)(extra2)(extra3)(extra4) );
  std::vector< std::string > all = witnesses( 21 );
  for( const auto& item : { std::make_pair( "extra1", extra1_private_key ), std::make_pair( "extra2", extra2_private_key ),
    std::make_pair( "extra3", extra3_private_key ), std::make_pair( "extra4", extra4_private_key ) } )
  {
    witness_create( item.first, item.second, "url", init_account_pub_key, PIXA_asset( 0 ) );
    all.push_back( item.first );
  }
  generate_block();
  set_votes( all, 200 );
  activate();

  std::mt19937 random( 1 );
  auto roll = [&]( uint32_t n ) { return uint32_t( random() % n ); };
  uint32_t started = 0;
  uint32_t ended = 0;
  std::map< std::pair< blacklist_type, std::string >, bool > seen;

  auto check = [&]()
  {
    check_restriction_counts();
    for( const auto& change : head_block_operations< account_restriction_changed_operation >() )
    {
      const auto blacklist = change.blacklist == "transfer" ? blacklist_type::transfer : blacklist_type::vote;
      bool& state = seen[ { blacklist, change.account } ];
      BOOST_REQUIRE_NE( state, change.restricted ); // they always alternate
      state = change.restricted;
      ++( change.restricted ? started : ended );
    }
    for( const auto& name : accounts )
    {
      BOOST_REQUIRE_EQUAL( ( seen[ { blacklist_type::transfer, name } ] ), transfer_restricted( name ) );
      BOOST_REQUIRE_EQUAL( ( seen[ { blacklist_type::vote, name } ] ), vote_restricted( name ) );
    }
  };

  for( int step = 0; step < 4'000; ++step )
  {
    const uint32_t action = roll( 10 );
    if( action < 8 )
    {
      // mostly additions, so many accounts are close to 17
      const std::string property = std::string( roll( 2 ) == 0 ? "transfer" : "vote" ) + ( roll( 6 ) == 0 ? "_blacklist_remove" : "_blacklist_add" );
      names_t names;
      for( uint32_t i = 0; i <= roll( 6 ); ++i )
        names.insert( accounts[ roll( accounts.size() ) ] );
      publish( { all[ roll( all.size() ) ] }, property, names );
    }
    else if( action == 8 )
    {
      set_votes( { all[ roll( all.size() ) ] }, roll( 4 ) == 0 ? 50 : 150 + roll( 100 ) );
    }
    generate_block();
    check();
    if( roll( 40 ) == 0 )
    {
      skip_time( fc::days( 1 + roll( 6 ) ) );
      check();
    }
  }
  BOOST_TEST_MESSAGE( "restrictions started: " << started << ", ended: " << ended );
  BOOST_REQUIRE_GT( started, 10u );
  BOOST_REQUIRE_GT( ended, 5u );
} FC_LOG_AND_RETHROW() }

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// What a restricted account can and can't do

BOOST_AUTO_TEST_CASE( every_operation_on_both_lists )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob)(carol) );
  delegate_vest( "alice", "bob", VEST_asset( 1'800'000'000 ), alice_private_key );
  activate();
  restrict_transfers( { "alice" } );
  restrict_votes( { "carol" } );
  generate_block();

  auto allowed = [&]( const operation& op, const char* name ) -> bool
  {
    try { check_restrictions( *db, op, { account_name_type( name ) } ); return true; }
    catch( const fc::exception& ) { return false; }
  };

  BOOST_TEST_MESSAGE( "--- operations without a condition: the table of the rules" );
  // every real operation is here; a new one fails the test until someone decides what it does to restricted accounts
  const std::map< std::string, std::pair< bool, bool > > table = { //possible on list 1 (transfer), on list 2 (vote)
    { "vote_operation", { true, false } },
    { "comment_operation", { true, true } },
    { "transfer_operation", { false, true } },
    { "transfer_to_vesting_operation", { true, true } }, // to itself
    { "withdraw_vesting_operation", { true, true } },
    { "limit_order_create_operation", { false, true } },
    { "limit_order_cancel_operation", { true, true } },
    { "feed_publish_operation", { true, true } },
    { "convert_operation", { false, true } },
    { "account_create_operation", { false, true } },
    { "account_update_operation", { true, true } },
    { "witness_update_operation", { true, true } },
    { "account_witness_vote_operation", { true, false } },
    { "account_witness_proxy_operation", { true, false } },
    { "pow_operation", { false, true } },
    { "custom_operation", { true, true } },
    { "witness_block_approve_operation", { true, true } },
    { "delete_comment_operation", { true, true } },
    { "custom_json_operation", { true, true } },
    { "comment_options_operation", { true, true } }, // without beneficiaries
    { "set_withdraw_vesting_route_operation", { true, true } }, // to itself
    { "limit_order_create2_operation", { false, true } },
    { "claim_account_operation", { false, true } },
    { "create_claimed_account_operation", { false, true } },
    { "request_account_recovery_operation", { true, true } },
    { "recover_account_operation", { true, true } },
    { "change_recovery_account_operation", { true, true } },
    { "escrow_transfer_operation", { false, true } },
    { "escrow_dispute_operation", { true, true } }, // escrow of someone else
    { "escrow_release_operation", { true, true } }, // escrow of someone else
    { "pow2_operation", { false, true } },
    { "escrow_approve_operation", { true, true } }, // escrow of someone else
    { "transfer_to_savings_operation", { true, true } }, // to itself
    { "transfer_from_savings_operation", { true, true } }, // to itself
    { "cancel_transfer_from_savings_operation", { true, true } },
    { "custom_binary_operation", { true, true } },
    { "decline_voting_rights_operation", { false, true } },
    { "nft_operation", { false, true } }, // mint
    { "set_reset_account_operation", { false, true } },
    { "claim_reward_balance_operation", { true, true } },
    { "delegate_vesting_shares_operation", { false, false } }, // new lease
    { "account_create_with_delegation_operation", { false, true } },
    { "witness_set_properties_operation", { true, true } },
    { "account_update2_operation", { true, true } },
    { "create_proposal_operation", { false, true } },
    { "update_proposal_votes_operation", { true, false } },
    { "remove_proposal_operation", { true, true } },
    { "update_proposal_operation", { false, true } },
    { "collateralized_convert_operation", { false, true } },
    { "recurrent_transfer_operation", { false, true } }
  };
  uint32_t checked = 0;
  for( int64_t tag = 0; tag < operation::count(); ++tag )
  {
    operation op( tag );
    if( is_virtual_operation( op ) )
      continue;
    std::string name;
    op.visit( fc::get_static_variant_name( name ) );
    const auto colon = name.rfind( ':' );
    if( colon != std::string::npos )
      name = name.substr( colon + 1 );
    if( name == "transfer_operation" || name == "recurrent_transfer_operation" )
      op.visit( set_amount() );
    auto itr = table.find( name );
    BOOST_REQUIRE_MESSAGE( itr != table.end(), "Decide what " << name << " does to restricted accounts" );
    BOOST_CHECK_MESSAGE( allowed( op, "alice" ) == itr->second.first, name << " on the transfer blacklist" );
    BOOST_CHECK_MESSAGE( allowed( op, "carol" ) == itr->second.second, name << " on the vote blacklist" );
    BOOST_CHECK_MESSAGE( allowed( op, "bob" ), name << " for an account that is on no list" );
    ++checked;
  }
  BOOST_REQUIRE_EQUAL( checked, table.size() );

  BOOST_TEST_MESSAGE( "--- operations with a condition" );
  {
    transfer_to_vesting_operation op;
    op.from = "alice"; op.amount = pixa( 1 );
    op.to = ""; BOOST_REQUIRE( allowed( op, "alice" ) );
    op.to = "alice"; BOOST_REQUIRE( allowed( op, "alice" ) );
    op.to = "bob"; BOOST_REQUIRE( !allowed( op, "alice" ) );
  }
  {
    set_withdraw_vesting_route_operation op;
    op.from_account = "alice";
    op.to_account = "alice"; BOOST_REQUIRE( allowed( op, "alice" ) );
    op.to_account = "bob"; BOOST_REQUIRE( !allowed( op, "alice" ) );
  }
  {
    transfer_to_savings_operation op;
    op.from = "alice";
    op.to = "alice"; BOOST_REQUIRE( allowed( op, "alice" ) );
    op.to = "bob"; BOOST_REQUIRE( !allowed( op, "alice" ) );
  }
  {
    transfer_from_savings_operation op;
    op.from = "alice";
    op.to = "alice"; BOOST_REQUIRE( allowed( op, "alice" ) );
    op.to = "bob"; BOOST_REQUIRE( !allowed( op, "alice" ) );
  }
  {
    recurrent_transfer_operation op;
    op.from = "alice"; op.to = "bob";
    op.amount = pixa( 0 ); BOOST_REQUIRE( allowed( op, "alice" ) ); // cancels it
    op.amount = pixa( 1 ); BOOST_REQUIRE( !allowed( op, "alice" ) );
  }
  {
    delegate_vesting_shares_operation op;
    op.delegator = "alice"; op.delegatee = "bob";
    op.vesting_shares = asset( 0, VESTS_SYMBOL ); BOOST_REQUIRE( allowed( op, "alice" ) );
    op.vesting_shares = asset( 1'800'000'000, VESTS_SYMBOL ); BOOST_REQUIRE( allowed( op, "alice" ) );
    op.vesting_shares = asset( 1'800'000'001, VESTS_SYMBOL ); BOOST_REQUIRE( !allowed( op, "alice" ) );
    op.delegatee = "carol";
    op.vesting_shares = asset( 1, VESTS_SYMBOL ); BOOST_REQUIRE( !allowed( op, "alice" ) );
  }
  {
    escrow_release_operation op;
    op.from = "alice"; op.to = "bob"; op.agent = "carol"; op.who = "alice";
    op.receiver = "alice"; BOOST_REQUIRE( allowed( op, "alice" ) );
    op.receiver = "bob"; BOOST_REQUIRE( !allowed( op, "alice" ) );
    escrow_dispute_operation dispute;
    dispute.from = "alice"; BOOST_REQUIRE( !allowed( dispute, "alice" ) );
    escrow_approve_operation approve;
    approve.from = "alice"; BOOST_REQUIRE( !allowed( approve, "alice" ) );
  }
  {
    comment_options_operation op;
    op.author = "alice";
    comment_payout_beneficiaries beneficiaries;
    op.extensions.insert( beneficiaries );
    BOOST_REQUIRE( allowed( op, "alice" ) );
    op.extensions.clear();
    beneficiaries.beneficiaries.emplace_back( "bob", 1 );
    op.extensions.insert( beneficiaries );
    BOOST_REQUIRE( !allowed( op, "alice" ) );
  }
  {
    nft_operation op;
    op.account = "alice";
    for( const auto& action : std::vector< std::pair< nft_action, bool > >{
      { nft_mint(), false }, { nft_list(), false }, { nft_unlist(), true }, { nft_buy(), false }, { nft_transfer(), false } } )
    {
      op.action = action.first;
      BOOST_REQUIRE_EQUAL( allowed( op, "alice" ), action.second );
      BOOST_REQUIRE( allowed( op, "carol" ) );
    }
  }
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( what_was_under_way_stops )
{ try {
  // everything that alice started before she was restricted
  ACTORS( PIXA_asset( 10'000'000 ), (alice)(bob)(agent) );
  fund( "alice", PIXA_asset( 1'000'000 ) );
  fund( "alice", PXS_asset( 1'000'000 ) );
  fund( "bob", PIXA_asset( 1'000'000 ) );
  fund( "bob", PXS_asset( 1'000'000 ) );
  fund( "agent", PXS_asset( 1'000'000 ) );
  activate();

  convert_pxs_to_pixa( "alice", 0, PXS_asset( 10'000 ), alice_private_key );
  collateralized_convert_pixa_to_pxs( "alice", 0, PIXA_asset( 10'000 ), alice_private_key );
  transfer_to_savings( "alice", "alice", pixa( 50'000 ), "", alice_private_key );
  generate_block();
  transfer_from_savings( "alice", "bob", pixa( 50'000 ), "", 1, alice_private_key );
  set_withdraw_vesting_route( "alice", "bob", HIVE_100_PERCENT, false, alice_private_key );
  withdraw_vesting( "alice", get_vesting( "alice" ), alice_private_key );
  recurrent_transfer( "alice", "bob", pixa( 1'000 ), "", 24, 5, alice_private_key );
  // alice sells 10 PXS for 10 PIXA, agent the same with a worse price
  limit_order_create( "alice", pxs( 10'000 ), pixa( 10'000 ), false, fc::days( 10 ), 1, alice_private_key );
  limit_order_create( "agent", pxs( 10'000 ), pixa( 11'000 ), false, fc::days( 10 ), 1, agent_private_key );
  escrow_transfer( "alice", "bob", "agent", PIXA_asset( 5'000 ), PXS_asset( 0 ), pixa( 10 ), "", fc::days( 1 ), fc::days( 2 ), 30, alice_private_key );
  escrow_transfer( "alice", "bob", "agent", PIXA_asset( 7'000 ), PXS_asset( 0 ), pixa( 10 ), "", fc::days( 1 ), fc::days( 2 ), 31, alice_private_key );
  escrow_approve( "alice", "bob", "agent", "bob", true, 31, bob_private_key );
  escrow_approve( "alice", "bob", "agent", "agent", true, 31, agent_private_key );
  post_comment( "alice", "art", "title", "body", "pixelart", alice_post_key );
  generate_block();
  {
    nft_mint mint;
    mint.permlink = "art";
    mint.editions = 3;
    mint.fee = db->get_nft_mint_fee( 3 ).to_asset();
    nft_operation op;
    op.account = "alice";
    op.action = mint;
    push_transaction( op, alice_private_key );
    for( uint16_t edition : { 0, 1 } ) // the reserve and one copy
    {
      nft_list list;
      list.author = "alice";
      list.permlink = "art";
      list.edition = edition;
      list.price = pxs( 1'000 );
      list.expiration = fc::time_point_sec::maximum();
      op.action = list;
      push_transaction( op, alice_private_key );
    }
  }
  generate_block();

  restrict_transfers( { "alice" } );
  generate_block();

  BOOST_TEST_MESSAGE( "--- NFTs can't be bought from her" );
  for( uint16_t edition : { 0, 1 } )
  {
    nft_buy buy;
    buy.author = "alice";
    buy.permlink = "art";
    buy.edition = edition;
    buy.price = pxs( 1'000 );
    nft_operation op;
    op.account = "bob";
    op.action = buy;
    HIVE_REQUIRE_ASSERT( push_transaction( op, bob_private_key ), edition == 0 ?
      "!_db.is_restricted( creator, blacklist_type::transfer ) && \"nft_buy_reserve_restricted_seller\"" :
      "!_db.is_restricted( seller, blacklist_type::transfer ) && \"nft_buy_restricted_seller\"" );
  }

  BOOST_TEST_MESSAGE( "--- her order is cancelled when it would be filled, the next one is taken" );
  PXS_asset alice_pxs = get_pxs_balance( "alice" );
  PXS_asset bob_pxs = get_pxs_balance( "bob" );
  limit_order_create( "bob", pixa( 11'000 ), pxs( 10'000 ), true, fc::days( 1 ), 1, bob_private_key );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), alice_pxs + PXS_asset( 10'000 ) );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "bob" ), bob_pxs + PXS_asset( 10'000 ) );
  generate_block();
  BOOST_REQUIRE( ( db->get_index< limit_order_index, by_id >().empty() ) );

  BOOST_TEST_MESSAGE( "--- escrows only come back to her" );
  HIVE_REQUIRE_ASSERT( escrow_approve( "alice", "bob", "agent", "bob", true, 30, bob_private_key ),
    "( reject_escrow || !_db.is_restricted( o.from, blacklist_type::transfer ) ) && \"escrow_approve_restricted\"" );
  HIVE_REQUIRE_ASSERT( escrow_release( "alice", "bob", "agent", "alice", "bob", PIXA_asset( 7'000 ), PXS_asset( 0 ), 31, alice_private_key ), TRANSFER_BLOCKED );
  escrow_dispute( "alice", "bob", "agent", "bob", 31, bob_private_key );
  HIVE_REQUIRE_ASSERT( escrow_release( "alice", "bob", "agent", "agent", "bob", PIXA_asset( 7'000 ), PXS_asset( 0 ), 31, agent_private_key ),
    "( o.receiver == e.get_from() || !_db.is_restricted( from_account, blacklist_type::transfer ) ) && \"escrow_release_restricted\"" );
  PIXA_asset alice_pixa = get_pixa_balance( "alice" );
  escrow_release( "alice", "bob", "agent", "agent", "alice", PIXA_asset( 7'000 ), PXS_asset( 0 ), 31, agent_private_key );
  escrow_approve( "alice", "bob", "agent", "bob", false, 30, bob_private_key );
  BOOST_REQUIRE_EQUAL( get_pixa_balance( "alice" ), alice_pixa + PIXA_asset( 7'000 + 5'000 + 10 ) );
  generate_block();
  validate_database();

  BOOST_TEST_MESSAGE( "--- PXS of the conversion come back, the collateralized one finishes" );
  alice_pxs = get_pxs_balance( "alice" );
  bool found_returned = false, found_collateralized = false;
  const auto conversion = db->get_index< convert_request_index, by_conversion_date >().begin()->get_conversion_date();
  while( db->head_block_time() < conversion + fc::seconds( 60 ) )
  {
    generate_blocks( std::max( conversion, time_point_sec( db->head_block_time() + fc::seconds( HIVE_BLOCK_INTERVAL ) ) ) );
    BOOST_REQUIRE( head_block_operations< fill_convert_request_operation >().empty() );
    for( const auto& op : head_block_operations< convert_request_returned_operation >() )
    {
      BOOST_REQUIRE( op.owner == "alice" && op.requestid == 0 && op.amount == PXS_asset( 10'000 ) );
      found_returned = true;
    }
    found_collateralized |= !head_block_operations< fill_collateralized_convert_request_operation >().empty();
  }
  BOOST_REQUIRE( found_returned && found_collateralized );
  BOOST_REQUIRE_EQUAL( get_pxs_balance( "alice" ), alice_pxs + PXS_asset( 10'000 ) );

  BOOST_TEST_MESSAGE( "--- nothing reaches bob: savings, power down, recurrent transfers" );
  const PIXA_asset bob_pixa = get_pixa_balance( "bob" );
  alice_pixa = get_pixa_balance( "alice" );
  const VEST_asset alice_vests = get_vesting( "alice" );
  generate_blocks( db->head_block_time() + fc::days( 8 ) );
  generate_block();
  BOOST_REQUIRE_EQUAL( get_pixa_balance( "bob" ), bob_pixa );
  BOOST_REQUIRE_EQUAL( get_pixa_savings( "alice" ), PIXA_asset( 0 ) );
  BOOST_REQUIRE_LT( get_vesting( "alice" ), alice_vests );
  BOOST_REQUIRE_GE( get_pixa_balance( "alice" ), alice_pixa + PIXA_asset( 50'000 + 10'000'000 / 13 - 1 ) );
  validate_database();

  BOOST_TEST_MESSAGE( "--- afterwards the routes and transfers that are left work again" );
  publish( witnesses( 17 ), "transfer_blacklist_remove", { "alice" } );
  generate_block();
  generate_blocks( db->head_block_time() + fc::days( 8 ) );
  BOOST_REQUIRE_GT( get_pixa_balance( "bob" ), bob_pixa );
  validate_database();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( restricted_votes )
{ try {
  ACTORS( PIXA_asset( 100'000'000 ), (alice)(bob)(carol) );
  fund( "bob", PXS_asset( 1'000'000 ) );
  fund( "alice", PIXA_asset( 1'000 ) );
  generate_block();
  activate();
  const auto start = db->head_block_time();
  const int64_t proposal = create_proposal( "bob", "bob", start, start + fc::days( 100 ), PXS_asset( 1 ), bob_private_key, bob_post_key );
  proxy( "carol", "alice", carol_private_key );
  witness_vote( "alice", witness( 4 ), alice_private_key );
  vote_proposal( "alice", { proposal }, true, alice_private_key );
  generate_blocks( db->head_block_time() + fc::seconds( HIVE_DELAYED_VOTING_TOTAL_INTERVAL_SECONDS ) );
  generate_blocks( 2 );

  auto proposal_votes = [&]() -> uint64_t
  {
    generate_blocks( get_nr_blocks_until_proposal_maintenance_block() );
    return find_proposal( proposal )->total_votes;
  };
  const share_type witness_votes = get_votes( witness( 4 ) );
  const uint64_t both = get_vesting( "alice" ).amount.value + get_vesting( "carol" ).amount.value;
  BOOST_REQUIRE_EQUAL( proposal_votes(), both );
  BOOST_REQUIRE_EQUAL( db->get_account( "alice" ).witnesses_voted_for, 1 );

  BOOST_TEST_MESSAGE( "--- votes for witnesses are gone, votes for proposals sleep, own and proxied ones" );
  restrict_votes( { "alice" } );
  BOOST_REQUIRE_EQUAL( get_votes( witness( 4 ) ).value, witness_votes.value - int64_t( both ) );
  BOOST_REQUIRE_EQUAL( db->get_account( "alice" ).witnesses_voted_for, 0 );
  generate_block();
  BOOST_REQUIRE_EQUAL( proposal_votes(), 0u );
  HIVE_REQUIRE_ASSERT( witness_vote( "alice", witness( 4 ), alice_private_key ), VOTE_BLOCKED );
  HIVE_REQUIRE_ASSERT( vote_proposal( "alice", { proposal }, false, alice_private_key ), VOTE_BLOCKED );
  HIVE_REQUIRE_ASSERT( proxy( "alice", "bob", alice_private_key ), VOTE_BLOCKED );
  HIVE_REQUIRE_ASSERT( delegate_vest( "alice", "bob", VEST_asset( 1'000'000'000 ), alice_private_key ), VOTE_BLOCKED );
  post_comment( "bob", "art", "title", "body", "pixelart", bob_post_key );
  HIVE_REQUIRE_ASSERT( vote( "bob", "art", "alice", HIVE_100_PERCENT, alice_post_key ), VOTE_BLOCKED );
  transfer( "alice", "bob", pixa( 1 ), "", alice_private_key ); // her funds are hers
  generate_block();
  validate_database();

  // carol can vote herself
  proxy( "carol", "", carol_private_key );
  vote_proposal( "carol", { proposal }, true, carol_private_key );
  generate_block();
  BOOST_REQUIRE_GT( proposal_votes(), 0u );

  BOOST_TEST_MESSAGE( "--- the end of the restriction: votes for proposals count again, the ones for witnesses have to be cast again" );
  publish( { witness( 0 ) }, "vote_blacklist_remove", { "alice" } );
  generate_block();
  BOOST_REQUIRE_EQUAL( proposal_votes(), both );
  BOOST_REQUIRE_EQUAL( db->get_account( "alice" ).witnesses_voted_for, 0 );
  witness_vote( "alice", witness( 4 ), alice_private_key );
  generate_block();

  BOOST_TEST_MESSAGE( "--- the proxy of a restricted account is cleared, with its own operation" );
  restrict_votes( { "carol" } );
  publish( { witness( 0 ) }, "vote_blacklist_remove", { "carol" } );
  generate_block();
  proxy( "carol", "alice", carol_private_key );
  generate_block();
  restrict_votes( { "carol" } );
  generate_block();
  const auto cleared = head_block_operations< proxy_cleared_operation >();
  BOOST_REQUIRE( cleared.size() == 1 && cleared[0].account == "carol" && cleared[0].proxy == "alice" );
  BOOST_REQUIRE( !db->get_account( "carol" ).has_proxy() );
  validate_database();
} FC_LOG_AND_RETHROW() }

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// How the lists are signed and sent

BOOST_AUTO_TEST_CASE( lists_with_a_temporary_key )
{ try {
  // An app holds the active key of a witness and not its signing key. One transaction gives the witness a new key,
  // publishes the names with it, and puts the old key back.
  ACTORS( PIXA_asset( 1'000'000 ), (alice)(bob)(wit) );
  witness_create( "wit", wit_private_key, "url", init_account_pub_key, PIXA_asset( 0 ) );
  generate_block();
  set_votes( { "wit" }, 300 );
  activate();
  next_round();

  const auto temporary = generate_private_key( "temporary" );
  witness_update_operation update;
  update.owner = "wit";
  update.url = "url";
  update.fee = pixa( 0 );
  signed_transaction tx = make_tx();
  update.block_signing_key = temporary.get_public_key();
  tx.operations.push_back( update );
  auto names = lists( "wit", "transfer_blacklist_add", { "alice", "bob" } );
  names.props[ "key" ] = fc::raw::pack_to_vector( public_key_type( temporary.get_public_key() ) );
  tx.operations.push_back( names );
  update.block_signing_key = init_account_pub_key;
  tx.operations.push_back( update );

  // the last operation fails: nothing of it stays
  signed_transaction broken = tx;
  transfer_operation too_much;
  too_much.from = "wit";
  too_much.to = "bob";
  too_much.amount = pixa( 1'000'000'000 );
  broken.operations.push_back( too_much );
  BOOST_REQUIRE_THROW( push_transaction( broken, { wit_private_key, temporary } ), fc::exception );
  BOOST_REQUIRE_EQUAL( db->get_witness( "wit" ).transfer_blacklist_size, 0 );
  BOOST_REQUIRE( db->get_witness( "wit" ).signing_key == init_account_pub_key );
  BOOST_REQUIRE( !db->has_restrictions() );
  // without the temporary key it is not accepted
  BOOST_REQUIRE_THROW( push_transaction( tx, wit_private_key ), fc::exception );

  push_transaction( tx, { wit_private_key, temporary } );
  generate_block();
  BOOST_REQUIRE_EQUAL( db->get_witness( "wit" ).transfer_blacklist_size, 2 );
  BOOST_REQUIRE( db->get_witness( "wit" ).signing_key == init_account_pub_key );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 1u );
  next_round();
  BOOST_REQUIRE( db->find_blacklist_witnesses()->contains( "wit" ) );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 1u );
  check_restriction_counts();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( one_transaction_signed_by_seventeen_witnesses )
{ try {
  ACTORS( PIXA_asset( 1'000'000 ), (alice) );
  activate();

  // each of the 17 gets its own key, then all of them sign one transaction, everything in the same block
  std::vector< fc::ecc::private_key > keys;
  signed_transaction change = make_tx();
  signed_transaction tx = make_tx();
  signed_transaction back = make_tx();
  for( uint32_t i = 0; i < 17; ++i )
  {
    keys.push_back( generate_private_key( "signing key " + std::to_string( i ) ) );
    witness_update_operation update;
    update.owner = witness( i );
    update.url = "url";
    update.fee = pixa( 0 );
    update.block_signing_key = keys.back().get_public_key();
    change.operations.push_back( update );
    update.block_signing_key = init_account_pub_key;
    back.operations.push_back( update );
    auto op = lists( witness( i ), "transfer_blacklist_add", { "alice" } );
    op.props[ "key" ] = fc::raw::pack_to_vector( public_key_type( keys.back().get_public_key() ) );
    tx.operations.push_back( op );
  }
  push_transaction( change, init_account_priv_key );
  auto missing = keys;
  missing.pop_back();
  BOOST_REQUIRE_THROW( push_transaction( tx, missing ), fc::exception );
  BOOST_REQUIRE_EQUAL( count( "alice" ), 0u );
  push_transaction( tx, keys );
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  push_transaction( back, init_account_priv_key ); // the test produces blocks with this key
  generate_block();
  BOOST_REQUIRE( transfer_restricted( "alice" ) );
  check_restriction_counts();
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( resource_credits_of_lists )
{ try {
  const state_object_size_info sizes;
  const operation_exec_info times;
  // the sizes that the price of a name was calculated from
  BOOST_CHECK_EQUAL( sizeof( blacklist_entry_index::MULTIINDEX_NODE_TYPE ) + sizeof( account_restriction_index::MULTIINDEX_NODE_TYPE ),
    size_t( sizes.witness_blacklist_name_size / sizes.PERSISTENT_STATE_BYTE ) );

  names_t names;
  for( char c = 'a'; c <= 'j'; ++c )
    names.insert( std::string( "name-" ) + c );
  auto cost = [&]( const witness_set_properties_operation& op, bool after_hf32 )
  {
    signed_transaction tx = make_tx();
    tx.operations.push_back( op );
    count_resources_result result;
    count_resources( tx, fc::raw::pack_size( tx ), result, db->head_block_time(), true, PIXA_HF31_DELEGATION_RETURN_PERIOD, after_hf32 );
    return result;
  };
  const auto nothing = cost( lists( "w", "vote_blacklist_add", {} ), true );
  const auto add = cost( lists( "w", "vote_blacklist_add", names ), true );
  const auto remove = cost( lists( "w", "transfer_blacklist_remove", names ), true );
  BOOST_REQUIRE_EQUAL( add[ resource_state_bytes ] - nothing[ resource_state_bytes ], 10 * sizes.witness_blacklist_name_size );
  BOOST_REQUIRE_EQUAL( add[ resource_execution_time ] - nothing[ resource_execution_time ], 10 * times.witness_blacklist_name_time );
  BOOST_REQUIRE_EQUAL( remove[ resource_state_bytes ], nothing[ resource_state_bytes ] );
  BOOST_REQUIRE_EQUAL( remove[ resource_execution_time ], add[ resource_execution_time ] );
  // resource credits are part of consensus since hardfork 31, so nothing changes before 32
  BOOST_REQUIRE_EQUAL( cost( lists( "w", "vote_blacklist_add", names ), false )[ resource_state_bytes ], nothing[ resource_state_bytes ] );
  BOOST_REQUIRE_EQUAL( cost( lists( "w", "vote_blacklist_add", names ), false )[ resource_execution_time ], nothing[ resource_execution_time ] );
  // garbage costs nothing extra and does not throw
  auto garbage = lists( "w", "vote_blacklist_add", {} );
  garbage.props[ "vote_blacklist_add" ] = std::vector< char >();
  BOOST_REQUIRE_EQUAL( cost( garbage, true )[ resource_state_bytes ], nothing[ resource_state_bytes ] );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( data_formats )
{ try {
  // reference for other implementations
  witness_set_properties_operation op;
  op.owner = "w1";
  op.props[ "transfer_blacklist_add" ] = fc::raw::pack_to_vector( names_t{ "bob", "alice" } );
  const auto& value = op.props[ "transfer_blacklist_add" ];
  BOOST_REQUIRE_EQUAL( fc::to_hex( value.data(), value.size() ), "0205616c69636503626f62" );

  const operation returned = convert_request_returned_operation( "alice", 7, PXS_asset( 1'000 ) );
  auto packed = fc::raw::pack_to_vector( returned );
  BOOST_REQUIRE_EQUAL( fc::to_hex( packed.data(), 1 + 6 + 4 ), "5f05616c69636507000000" );
  const operation restricted = account_restriction_changed_operation( "alice", "transfer", true );
  packed = fc::raw::pack_to_vector( restricted );
  BOOST_REQUIRE_EQUAL( fc::to_hex( packed.data(), packed.size() ), "6005616c696365087472616e7366657201" );
  BOOST_REQUIRE_EQUAL( fc::json::to_string( restricted ),
    "{\"type\":\"account_restriction_changed_operation\",\"value\":{\"account\":\"alice\",\"blacklist\":\"transfer\",\"restricted\":true}}" );
  BOOST_REQUIRE_EQUAL( fc::json::to_string( returned ),
    "{\"type\":\"convert_request_returned_operation\",\"value\":{\"owner\":\"alice\",\"requestid\":7,\"amount\":{\"amount\":\"1000\",\"precision\":3,\"nai\":\"@@000000013\"}}}" );

  flat_set< account_name_type > impacted;
  hive::app::operation_get_impacted_accounts( returned, impacted );
  BOOST_REQUIRE( impacted == names_t{ "alice" } );
  impacted.clear();
  hive::app::operation_get_impacted_accounts( restricted, impacted );
  BOOST_REQUIRE( impacted == names_t{ "alice" } );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_SUITE_END()

#endif
