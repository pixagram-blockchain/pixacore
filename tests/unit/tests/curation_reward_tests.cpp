#include <boost/test/unit_test.hpp>

#include "../db_fixture/clean_database_fixture.hpp"

#include <hive/chain/detail/state/comment_object.hpp>
#include <hive/chain/detail/state/witness_objects.hpp>
#include <hive/chain/detail/state/hardfork_property_object.hpp>
#include <hive/chain/detail/state/global_property_object.hpp>
#include <hive/chain/detail/state/convert_request_object.hpp>
#include <hive/chain/detail/state/collateralized_convert_request_object.hpp>
#include <hive/chain/detail/state/escrow_object.hpp>
#include <hive/chain/detail/state/savings_withdraw_object.hpp>
#include <hive/chain/detail/state/liquidity_reward_balance_object.hpp>
#include <hive/chain/detail/state/feed_history_object.hpp>
#include <hive/chain/detail/state/limit_order_object.hpp>
#include <hive/chain/detail/state/withdraw_vesting_route_object.hpp>
#include <hive/chain/detail/state/decline_voting_rights_request_object.hpp>
#include <hive/chain/detail/state/reward_fund_object.hpp>
#include <hive/chain/detail/state/recurrent_transfer_object.hpp>

// Multiindex headers for index type definitions
#include <hive/chain/detail/state/comment_object_multiindex.hpp>
#include <hive/chain/detail/state/transaction_object_multiindex.hpp>
#include <hive/chain/detail/state/dhf_objects_multiindex.hpp>
#include <hive/chain/detail/state/block_summary_object_multiindex.hpp>
#include <hive/chain/detail/state/hardfork_property_object_multiindex.hpp>
#include <hive/chain/detail/state/witness_objects_multiindex.hpp>
#include <hive/chain/detail/state/global_property_object_multiindex.hpp>
#include <hive/chain/detail/state/feed_history_object_multiindex.hpp>
#include <hive/chain/detail/state/limit_order_object_multiindex.hpp>
#include <hive/chain/detail/state/decline_voting_rights_request_object_multiindex.hpp>
#include <hive/chain/detail/state/reward_fund_object_multiindex.hpp>
#include <hive/chain/detail/state/recurrent_transfer_object_multiindex.hpp>
#include <hive/chain/detail/state/convert_request_object_multiindex.hpp>
#include <hive/chain/detail/state/collateralized_convert_request_object_multiindex.hpp>
#include <hive/chain/detail/state/escrow_object_multiindex.hpp>
#include <hive/chain/detail/state/savings_withdraw_object_multiindex.hpp>
#include <hive/chain/detail/state/liquidity_reward_balance_object_multiindex.hpp>
#include <hive/chain/detail/state/withdraw_vesting_route_object_multiindex.hpp>
#include <hive/chain/notifications.hpp>
#include <hive/chain/util/reward.hpp>

#include <hive/utilities/signal.hpp>

using namespace hive;
using namespace hive::chain;
using namespace hive::protocol;
using fc::string;

struct window_input_data
{
  uint32_t   nr_voters  = 0;
  uint32_t   interval   = 0;
  PIXA_asset amount;
};

struct comment_reward_info
{
  PIXA_asset total_reward;
  PIXA_asset author_tokens;
  PIXA_asset curation_tokens;
};

struct reward_stat
{
  using rewards_stats = std::vector<reward_stat>;

  PIXA_asset value;

  public:

    static void display_comment_rewards( const comment_reward_info& obj )
    {
      BOOST_TEST_MESSAGE( "calculated total reward : author-tokens : curation-tokens" );
      display_reward( obj.total_reward );
      display_reward( obj.author_tokens );
      display_reward( obj.curation_tokens );
    }

    static void display_reward( const PIXA_asset& reward )
    {
      std::string str = std::to_string( reward.get_amount() );

      BOOST_TEST_MESSAGE( str.c_str() );
    }

    static void display_stats( const rewards_stats& stats )
    {
      std::string str = " stats: {";

      for( size_t i = 0; i < stats.size(); ++i )
      {
        str += std::to_string( stats[i].value.get_amount() );
        if( i < stats.size() - 1 )
          str += ",";
      }

      str += "}";

      BOOST_TEST_MESSAGE( str.c_str() );
    }

    static void check_phase( const rewards_stats& stats, std::function<bool( const reward_stat& item )> cmp )
    {
      display_stats( stats );

      for( auto& item : stats )
      {
        BOOST_REQUIRE( cmp( item ) );
      }
    }

    static void check_phases( const rewards_stats& stats_a, const rewards_stats& stats_b, std::function<bool( const reward_stat& item_a, const reward_stat& item_b )> cmp )
    {
      display_stats( stats_a );
      display_stats( stats_b );

      auto iter_a = stats_a.begin();
      auto iter_b = stats_b.begin();

      while( iter_a != stats_a.end() && iter_b != stats_b.end() )
      {
        BOOST_REQUIRE( cmp( *iter_a, *iter_b ) );

        ++iter_a;
        ++iter_b;
      }
    }
};

struct curve_printer
{
  struct curve_item
  {
    time_point_sec time;

    uint64_t weight = 0;
    uint32_t reward = 0;

    std::string account;

    // the comment the vote is on, and what the vote adds to the total its curation is divided by
    uint32_t author_number = 0;
    uint64_t max_weight = 0;
  };

  using curve_items_type = std::vector<curve_item>;

  time_point_sec start_time;

  curve_items_type curve_items;

  void clear()
  {
    start_time = time_point_sec();
    curve_items.clear();
  }
};

void print_all(std::ostream& stream, const curve_printer& cp)
{
  stream << "start_time: "<<cp.start_time.to_iso_string()<<std::endl;

  for( auto& item : cp.curve_items )
  {
    stream << "account: "<<item.account<<" time: "<<item.time.to_iso_string()<<" weight: "<<item.weight<<" reward: "<<item.reward<<std::endl;
  }
}

void print(std::ostream& stream, const curve_printer& cp)
{
  uint32_t _start_sec = cp.start_time.sec_since_epoch();

  for( auto& item : cp.curve_items )
  {
    uint32_t _start_sec2 = item.time.sec_since_epoch();
    stream<<_start_sec2 - _start_sec<<":"<<item.reward<<std::endl;
  }
}

#define active_key(account) account ## _private_key
#define post_key(account) account ## _post_key

using namespace hive::protocol::testnet_blockchain_configuration;

struct curation_rewards_handler
{
  const uint32_t cashout_time               = 60 * 60 * 24 * 7; // 7 days - HF25 mainnet value

  /*
    early window(24 hours)                  <0;86400)
    mid window(24 hours from 24 hours)      <86400;259200)
    late window(until 7 days from 48 hours) <259200;604800)
      note that late window also contains 12h upvote lockout that we want to avoid since it would make it hard
      to compare vote power and rewards for votes cast within that extra-late window
      therefore votes must be limited not to 604800 cashout but 604800-12*3600=561600
  */
  const int32_t early_window                = 86400;
  const int32_t mid_window                  = 259200;
  const int32_t late_window                 = 561600;

  static const uint32_t default_amount      = 1'000'000;

  std::vector<curve_printer>                curve_printers;

  std::map<uint32_t, std::string>           authors;
  std::map<uint32_t, std::pair<fc::ecc::private_key, fc::ecc::private_key>>  author_keys;

  std::deque<std::string>                   voters;
  std::deque<fc::ecc::private_key>          active_voter_keys;
  std::deque<fc::ecc::private_key>          post_voter_keys;

  clean_database_fixture&                   test_object;
  chain::database&                          db;

  std::vector<comment_reward_info>          comment_rewards;

  hive::chain::database::signal_connection_ptr _comment_reward_con;

  curation_rewards_handler( clean_database_fixture& _test_object, chain::database& _db )
  : test_object( _test_object ), db( _db )
  {
    create_printer();

    _comment_reward_con = db.add_comment_reward_handler(
      [&]( const comment_reward_notification& note )
      {
        comment_rewards.emplace_back( comment_reward_info{ note.total_reward, note.author_tokens, note.curation_tokens } );
      },
      _test_object.theApp.get_plugin< hive::plugins::debug_node::debug_node_plugin >()
    );
  }

  ~curation_rewards_handler()
  {
    hive::utilities::disconnect_signal( _comment_reward_con );
  }

  void prepare_author( std::set<uint32_t> _authors )
  {
    BOOST_REQUIRE( !_authors.empty() );

    for( auto author : _authors )
    {
      if( author == 3 )
      {
        ACTORS_EXT( test_object, DEFAULT_VESTING, (author3) );
        authors.insert( std::make_pair( 3, "author3" ) );
        author_keys.insert( std::make_pair( 3, std::make_pair( active_key(author3), post_key(author3) ) ) );
      }
      if( author == 2 )
      {
        ACTORS_EXT( test_object, DEFAULT_VESTING, (author2) );
        authors.insert( std::make_pair( 2, "author2" ) );
        author_keys.insert( std::make_pair( 2, std::make_pair( active_key(author2), post_key(author2) ) ) );
      }
      if( author == 1 )
      {
        ACTORS_EXT( test_object, DEFAULT_VESTING, (author1) );
        authors.insert( std::make_pair( 1, "author1" ) );
        author_keys.insert( std::make_pair( 1, std::make_pair( active_key(author1), post_key(author1) ) ) );
      }
      if( author == 0 )
      {
        ACTORS_EXT( test_object, DEFAULT_VESTING, (author0) );
        authors.insert( std::make_pair( 0, "author0" ) );
        author_keys.insert( std::make_pair( 0, std::make_pair( active_key(author0), post_key(author0) ) ) );
      }
    }
  }

  void prepare_voters_0_80()
  {
    ACTORS_EXT( test_object, DEFAULT_VESTING,
            (aoa00)(aoa01)(aoa02)(aoa03)(aoa04)(aoa05)(aoa06)(aoa07)(aoa08)(aoa09)
            (aoa10)(aoa11)(aoa12)(aoa13)(aoa14)(aoa15)(aoa16)(aoa17)(aoa18)(aoa19)
            (aoa20)(aoa21)(aoa22)(aoa23)(aoa24)(aoa25)(aoa26)(aoa27)(aoa28)(aoa29)
            (aoa30)(aoa31)(aoa32)(aoa33)(aoa34)(aoa35)(aoa36)(aoa37)(aoa38)(aoa39)

            (bob00)(bob01)(bob02)(bob03)(bob04)(bob05)(bob06)(bob07)(bob08)(bob09)
            (bob10)(bob11)(bob12)(bob13)(bob14)(bob15)(bob16)(bob17)(bob18)(bob19)
            (bob20)(bob21)(bob22)(bob23)(bob24)(bob25)(bob26)(bob27)(bob28)(bob29)
            (bob30)(bob31)(bob32)(bob33)(bob34)(bob35)(bob36)(bob37)(bob38)(bob39)
          );

    auto _voters =
      {
        "aoa00", "aoa01", "aoa02", "aoa03", "aoa04", "aoa05", "aoa06", "aoa07", "aoa08", "aoa09",
        "aoa10", "aoa11", "aoa12", "aoa13", "aoa14", "aoa15", "aoa16", "aoa17", "aoa18", "aoa19",
        "aoa20", "aoa21", "aoa22", "aoa23", "aoa24", "aoa25", "aoa26", "aoa27", "aoa28", "aoa29",
        "aoa30", "aoa31", "aoa32", "aoa33", "aoa34", "aoa35", "aoa36", "aoa37", "aoa38", "aoa39",

        "bob00", "bob01", "bob02", "bob03", "bob04", "bob05", "bob06", "bob07", "bob08", "bob09",
        "bob10", "bob11", "bob12", "bob13", "bob14", "bob15", "bob16", "bob17", "bob18", "bob19",
        "bob20", "bob21", "bob22", "bob23", "bob24", "bob25", "bob26", "bob27", "bob28", "bob29",
        "bob30", "bob31", "bob32", "bob33", "bob34", "bob35", "bob36", "bob37", "bob38", "bob39"
      };
    std::copy( _voters.begin(), _voters.end(), std::back_inserter( voters ) );

    auto _active_voter_keys =
      {
        active_key(aoa00), active_key(aoa01), active_key(aoa02), active_key(aoa03), active_key(aoa04), active_key(aoa05), active_key(aoa06), active_key(aoa07), active_key(aoa08), active_key(aoa09),
        active_key(aoa10), active_key(aoa11), active_key(aoa12), active_key(aoa13), active_key(aoa14), active_key(aoa15), active_key(aoa16), active_key(aoa17), active_key(aoa18), active_key(aoa19),
        active_key(aoa20), active_key(aoa21), active_key(aoa22), active_key(aoa23), active_key(aoa24), active_key(aoa25), active_key(aoa26), active_key(aoa27), active_key(aoa28), active_key(aoa29),
        active_key(aoa30), active_key(aoa31), active_key(aoa32), active_key(aoa33), active_key(aoa34), active_key(aoa35), active_key(aoa36), active_key(aoa37), active_key(aoa38), active_key(aoa39),

        active_key(bob00), active_key(bob01), active_key(bob02), active_key(bob03), active_key(bob04), active_key(bob05), active_key(bob06), active_key(bob07), active_key(bob08), active_key(bob09),
        active_key(bob10), active_key(bob11), active_key(bob12), active_key(bob13), active_key(bob14), active_key(bob15), active_key(bob16), active_key(bob17), active_key(bob18), active_key(bob19),
        active_key(bob20), active_key(bob21), active_key(bob22), active_key(bob23), active_key(bob24), active_key(bob25), active_key(bob26), active_key(bob27), active_key(bob28), active_key(bob29),
        active_key(bob30), active_key(bob31), active_key(bob32), active_key(bob33), active_key(bob34), active_key(bob35), active_key(bob36), active_key(bob37), active_key(bob38), active_key(bob39)
      };
    std::copy( _active_voter_keys.begin(), _active_voter_keys.end(), std::back_inserter( active_voter_keys ) );

    auto _post_voter_keys =
      {
        post_key(aoa00), post_key(aoa01), post_key(aoa02), post_key(aoa03), post_key(aoa04), post_key(aoa05), post_key(aoa06), post_key(aoa07), post_key(aoa08), post_key(aoa09),
        post_key(aoa10), post_key(aoa11), post_key(aoa12), post_key(aoa13), post_key(aoa14), post_key(aoa15), post_key(aoa16), post_key(aoa17), post_key(aoa18), post_key(aoa19),
        post_key(aoa20), post_key(aoa21), post_key(aoa22), post_key(aoa23), post_key(aoa24), post_key(aoa25), post_key(aoa26), post_key(aoa27), post_key(aoa28), post_key(aoa29),
        post_key(aoa30), post_key(aoa31), post_key(aoa32), post_key(aoa33), post_key(aoa34), post_key(aoa35), post_key(aoa36), post_key(aoa37), post_key(aoa38), post_key(aoa39),

        post_key(bob00), post_key(bob01), post_key(bob02), post_key(bob03), post_key(bob04), post_key(bob05), post_key(bob06), post_key(bob07), post_key(bob08), post_key(bob09),
        post_key(bob10), post_key(bob11), post_key(bob12), post_key(bob13), post_key(bob14), post_key(bob15), post_key(bob16), post_key(bob17), post_key(bob18), post_key(bob19),
        post_key(bob20), post_key(bob21), post_key(bob22), post_key(bob23), post_key(bob24), post_key(bob25), post_key(bob26), post_key(bob27), post_key(bob28), post_key(bob29),
        post_key(bob30), post_key(bob31), post_key(bob32), post_key(bob33), post_key(bob34), post_key(bob35), post_key(bob36), post_key(bob37), post_key(bob38), post_key(bob39)
      };
    std::copy( _post_voter_keys.begin(), _post_voter_keys.end(), std::back_inserter( post_voter_keys ) );
  }

  void prepare_voters_80_160()
  {
    ACTORS_EXT( test_object, DEFAULT_VESTING,
            (coc00)(coc01)(coc02)(coc03)(coc04)(coc05)(coc06)(coc07)(coc08)(coc09)
            (coc10)(coc11)(coc12)(coc13)(coc14)(coc15)(coc16)(coc17)(coc18)(coc19)
            (coc20)(coc21)(coc22)(coc23)(coc24)(coc25)(coc26)(coc27)(coc28)(coc29)
            (coc30)(coc31)(coc32)(coc33)(coc34)(coc35)(coc36)(coc37)(coc38)(coc39)

            (dod00)(dod01)(dod02)(dod03)(dod04)(dod05)(dod06)(dod07)(dod08)(dod09)
            (dod10)(dod11)(dod12)(dod13)(dod14)(dod15)(dod16)(dod17)(dod18)(dod19)
            (dod20)(dod21)(dod22)(dod23)(dod24)(dod25)(dod26)(dod27)(dod28)(dod29)
            (dod30)(dod31)(dod32)(dod33)(dod34)(dod35)(dod36)(dod37)(dod38)(dod39)
          );

    auto _voters =
      {
        "coc00", "coc01", "coc02", "coc03", "coc04", "coc05", "coc06", "coc07", "coc08", "coc09",
        "coc10", "coc11", "coc12", "coc13", "coc14", "coc15", "coc16", "coc17", "coc18", "coc19",
        "coc20", "coc21", "coc22", "coc23", "coc24", "coc25", "coc26", "coc27", "coc28", "coc29",
        "coc30", "coc31", "coc32", "coc33", "coc34", "coc35", "coc36", "coc37", "coc38", "coc39",

        "dod00", "dod01", "dod02", "dod03", "dod04", "dod05", "dod06", "dod07", "dod08", "dod09",
        "dod10", "dod11", "dod12", "dod13", "dod14", "dod15", "dod16", "dod17", "dod18", "dod19",
        "dod20", "dod21", "dod22", "dod23", "dod24", "dod25", "dod26", "dod27", "dod28", "dod29",
        "dod30", "dod31", "dod32", "dod33", "dod34", "dod35", "dod36", "dod37", "dod38", "dod39"
      };
    std::copy( _voters.begin(), _voters.end(), std::back_inserter( voters ) );

    auto _active_voter_keys =
      {
        active_key(coc00), active_key(coc01), active_key(coc02), active_key(coc03), active_key(coc04), active_key(coc05), active_key(coc06), active_key(coc07), active_key(coc08), active_key(coc09),
        active_key(coc10), active_key(coc11), active_key(coc12), active_key(coc13), active_key(coc14), active_key(coc15), active_key(coc16), active_key(coc17), active_key(coc18), active_key(coc19),
        active_key(coc20), active_key(coc21), active_key(coc22), active_key(coc23), active_key(coc24), active_key(coc25), active_key(coc26), active_key(coc27), active_key(coc28), active_key(coc29),
        active_key(coc30), active_key(coc31), active_key(coc32), active_key(coc33), active_key(coc34), active_key(coc35), active_key(coc36), active_key(coc37), active_key(coc38), active_key(coc39),

        active_key(dod00), active_key(dod01), active_key(dod02), active_key(dod03), active_key(dod04), active_key(dod05), active_key(dod06), active_key(dod07), active_key(dod08), active_key(dod09),
        active_key(dod10), active_key(dod11), active_key(dod12), active_key(dod13), active_key(dod14), active_key(dod15), active_key(dod16), active_key(dod17), active_key(dod18), active_key(dod19),
        active_key(dod20), active_key(dod21), active_key(dod22), active_key(dod23), active_key(dod24), active_key(dod25), active_key(dod26), active_key(dod27), active_key(dod28), active_key(dod29),
        active_key(dod30), active_key(dod31), active_key(dod32), active_key(dod33), active_key(dod34), active_key(dod35), active_key(dod36), active_key(dod37), active_key(dod38), active_key(dod39)
      };
    std::copy( _active_voter_keys.begin(), _active_voter_keys.end(), std::back_inserter( active_voter_keys ) );

    auto _post_voter_keys =
      {
        post_key(coc00), post_key(coc01), post_key(coc02), post_key(coc03), post_key(coc04), post_key(coc05), post_key(coc06), post_key(coc07), post_key(coc08), post_key(coc09),
        post_key(coc10), post_key(coc11), post_key(coc12), post_key(coc13), post_key(coc14), post_key(coc15), post_key(coc16), post_key(coc17), post_key(coc18), post_key(coc19),
        post_key(coc20), post_key(coc21), post_key(coc22), post_key(coc23), post_key(coc24), post_key(coc25), post_key(coc26), post_key(coc27), post_key(coc28), post_key(coc29),
        post_key(coc30), post_key(coc31), post_key(coc32), post_key(coc33), post_key(coc34), post_key(coc35), post_key(coc36), post_key(coc37), post_key(coc38), post_key(coc39),

        post_key(dod00), post_key(dod01), post_key(dod02), post_key(dod03), post_key(dod04), post_key(dod05), post_key(dod06), post_key(dod07), post_key(dod08), post_key(dod09),
        post_key(dod10), post_key(dod11), post_key(dod12), post_key(dod13), post_key(dod14), post_key(dod15), post_key(dod16), post_key(dod17), post_key(dod18), post_key(dod19),
        post_key(dod20), post_key(dod21), post_key(dod22), post_key(dod23), post_key(dod24), post_key(dod25), post_key(dod26), post_key(dod27), post_key(dod28), post_key(dod29),
        post_key(dod30), post_key(dod31), post_key(dod32), post_key(dod33), post_key(dod34), post_key(dod35), post_key(dod36), post_key(dod37), post_key(dod38), post_key(dod39)
      };
    std::copy( _post_voter_keys.begin(), _post_voter_keys.end(), std::back_inserter( post_voter_keys ) );
  }

  void prepare_voters()
  {
    prepare_voters_0_80();
    prepare_voters_80_160();
  }

  void prepare_10_voters()
  {
    ACTORS_EXT( test_object, DEFAULT_VESTING,
            (aoa00)(aoa01)(aoa02)(aoa03)(aoa04)(aoa05)(aoa06)(aoa07)(aoa08)(aoa09)
          );

    auto _voters =
      {
        "aoa00", "aoa01", "aoa02", "aoa03", "aoa04", "aoa05", "aoa06", "aoa07", "aoa08", "aoa09"
      };
    std::copy( _voters.begin(), _voters.end(), std::back_inserter( voters ) );

    auto _active_voter_keys =
      {
        active_key(aoa00), active_key(aoa01), active_key(aoa02), active_key(aoa03), active_key(aoa04), active_key(aoa05), active_key(aoa06), active_key(aoa07), active_key(aoa08), active_key(aoa09)
      };
    std::copy( _active_voter_keys.begin(), _active_voter_keys.end(), std::back_inserter( active_voter_keys ) );

    auto _post_voter_keys =
      {
        post_key(aoa00), post_key(aoa01), post_key(aoa02), post_key(aoa03), post_key(aoa04), post_key(aoa05), post_key(aoa06), post_key(aoa07), post_key(aoa08), post_key(aoa09)
      };
    std::copy( _post_voter_keys.begin(), _post_voter_keys.end(), std::back_inserter( post_voter_keys ) );
  }

  PIXA_asset prepare_funds_impl( uint32_t idx, PIXA_asset amount )
  {
    test_object.fund( voters[idx], amount );
    test_object.vest( voters[idx], voters[idx], amount / 10, active_voter_keys[idx] );
    return amount;
  }

  PIXA_asset prepare_funds( uint32_t& counter, const window_input_data& window )
  {
    PIXA_asset funds;
    for( uint32_t i = counter; i < counter + window.nr_voters; ++i )
    {
      funds += prepare_funds_impl( i, window.amount );
    }

    counter += window.nr_voters;
    return funds;
  }

  void prepare_funds( const window_input_data& early, const window_input_data& mid, const window_input_data& late )
  {
    BOOST_REQUIRE_GE( voters.size(), early.nr_voters + mid.nr_voters + late.nr_voters );

    uint32_t counter = 0;
    PIXA_asset funds;

    funds += prepare_funds( counter, early );
    funds += prepare_funds( counter, mid );
    funds += prepare_funds( counter, late );

    test_object.issue_funds( HIVE_INIT_MINER_NAME, funds );
  }

  void prepare_funds( PIXA_asset amount = PIXA_asset( curation_rewards_handler::default_amount ) )
  {
    PIXA_asset funds;
    for( uint32_t i = 0; i < voters.size(); ++i )
    {
      funds += prepare_funds_impl( i, amount );
    }
    test_object.issue_funds( HIVE_INIT_MINER_NAME, funds );
  }

  void prepare_comment( const std::string& permlink, uint32_t creator_number )
  {
    auto found_keys = author_keys.find( creator_number );
    BOOST_REQUIRE( found_keys != author_keys.end() );

    auto found_author = authors.find( creator_number );
    BOOST_REQUIRE( found_author != authors.end() );

    test_object.post_comment( found_author->second, permlink, "title", "body", "test", found_keys->second.second );
  }

  void create_printer()
  {
    curve_printers.emplace_back( curve_printer() );
  }

  void clear_printer( uint32_t comment_idx = 0 )
  {
    BOOST_REQUIRE_LT( comment_idx, curve_printers.size() );

    curve_printers[ comment_idx ].clear();
  }

  const curve_printer& get_printer( uint32_t comment_idx = 0 ) const
  {
    BOOST_REQUIRE_LT( comment_idx, curve_printers.size() );
    return curve_printers[ comment_idx ];
  }

  void set_start_time( const time_point_sec& _time, uint32_t comment_idx = 0 )
  {
    BOOST_REQUIRE_LT( comment_idx, curve_printers.size() );

    curve_printers[ comment_idx ].start_time = _time;
  }

  /*
    Pixa's curation rule, written out a second time: what a vote weighs is the growth of the curation
    curve of the reward fund over the votes of its comment (convergent_square_root: on Pixa hardfork 25
    kept the curves of hardfork 21, where upstream made both linear), reduced by the reverse auction
    before hardfork 25 and halved in the mid window or divided by eight in the late window from
    hardfork 25 on. With that curve an earlier vote weighs more than a later one of the same size,
    which upstream's expectations (equal votes in a window earn the same) do not allow for.
  */
  struct vote_weight
  {
    uint64_t weight = 0;     // what the curator is paid by
    uint64_t max_weight = 0; // what the vote adds to the total of its comment
  };

  vote_weight expected_vote_weight( int64_t votes_before, int64_t votes_after, const time_point_sec& created ) const
  {
    const auto& fund = db.get_reward_fund();
    const auto& dgpo = db.get_dynamic_global_properties();
    auto curve = [&]( int64_t rshares )
    {
      return fc::uint128_to_uint64( hive::chain::util::evaluate_reward_curve( fc::uint128_t( uint64_t( rshares ) ),
        fund.get_curation_reward_curve(), fund.get_content_constant() ) );
    };

    vote_weight result;
    const uint64_t before = curve( votes_before );
    const uint64_t after = curve( votes_after );
    if( after <= before )
      return result;

    result.weight = after - before;
    const uint64_t seconds = ( db.head_block_time() - created ).to_seconds();
    if( seconds < dgpo.get_reverse_auction_seconds() )
    {
      result.max_weight = result.weight; // the part the reverse auction takes goes back to the fund
      result.weight = fc::uint128_to_uint64( ( fc::uint128_t( result.weight ) * seconds ) / dgpo.get_reverse_auction_seconds() );
    }
    else
    {
      if( dgpo.get_early_voting_seconds() && seconds >= dgpo.get_early_voting_seconds() )
        result.weight /= ( seconds < dgpo.get_early_voting_seconds() + dgpo.get_mid_voting_seconds() ) ? 2 : 8;
      result.max_weight = result.weight;
    }
    return result;
  }

  /*
    The payout of a comment (database::cashout_comment_helper, pay_curators): curation takes the
    curation percent of the reward fund (40% on Pixa, 50% upstream) of what the comment is paid,
    rounded down, and the author gets the rest. Every curator is paid that part * weight / total
    weight of the comment, rounded down; what the reverse auction and the roundings leave goes back
    to the fund. `paid_order` lists the authors in the order their comments were paid, which is the
    order of `comment_rewards`. The comments of these tests have no beneficiaries.
  */
  void verify_curation( const std::vector<uint32_t>& paid_order = { 0 } )
  {
    BOOST_REQUIRE_EQUAL( comment_rewards.size(), paid_order.size() );
    const uint16_t curation_percent = db.get_reward_fund().get_percent_curation_rewards();
    BOOST_REQUIRE_EQUAL( curation_percent, 40 * HIVE_1_PERCENT );

    for( size_t paid = 0; paid < paid_order.size(); ++paid )
    {
      const comment_reward_info& info = comment_rewards[ paid ];
      const fc::uint128_t for_curation = ( fc::uint128_t( uint64_t( info.total_reward.get_amount() ) ) * curation_percent ) / HIVE_100_PERCENT;
      BOOST_REQUIRE_EQUAL( info.author_tokens.get_amount(), info.total_reward.get_amount() - fc::uint128_to_int64( for_curation ) );

      fc::uint128_t total_weight = 0;
      for( auto& printer : curve_printers )
        for( auto& item : printer.curve_items )
          if( item.author_number == paid_order[ paid ] )
            total_weight += item.max_weight;

      int64_t paid_to_curators = 0;
      for( auto& printer : curve_printers )
      {
        for( auto& item : printer.curve_items )
        {
          if( item.author_number != paid_order[ paid ] )
            continue;
          BOOST_REQUIRE( total_weight > 0 );
          const int64_t expected = fc::uint128_to_int64( ( for_curation * item.weight ) / total_weight );
          BOOST_REQUIRE_EQUAL( db.get_account( item.account ).curation_rewards.get_amount(), expected );
          paid_to_curators += expected;
        }
      }
      // what the node reports as the curation of the comment is what the curators were paid
      BOOST_REQUIRE_EQUAL( info.curation_tokens.get_amount(), paid_to_curators );
    }
  }

  void voting( size_t& vote_counter, uint32_t author_number, const std::string& permlink, const std::vector<uint32_t>& votes_time, uint32_t comment_idx = 0 )
  {
    if( votes_time.empty() )
      return;

    BOOST_REQUIRE_LT( comment_idx, curve_printers.size() );
    BOOST_REQUIRE_GE( voters.size() + vote_counter, votes_time.size() );

    auto found_author = authors.find( author_number );
    BOOST_REQUIRE( found_author != authors.end() );

    auto author = found_author->second;

    uint32_t vote_percent = HIVE_1_PERCENT * 90;

    auto comment_id = db.get_comment( author, permlink )->get_id();

    for( auto& time : votes_time )
    {
      if( time )
        test_object.generate_blocks( db.head_block_time() + fc::seconds( time ) );

      const comment_cashout_object* cashout = db.find_comment_cashout( *db.get_comment( author, permlink ) );
      BOOST_REQUIRE( cashout != nullptr );
      const int64_t votes_before = cashout->get_vote_rshares();

      test_object.vote( author, permlink, voters[ vote_counter ], vote_percent, post_voter_keys[ vote_counter ] );

      auto& cvo = db.get< comment_vote_object, by_comment_voter >( boost::make_tuple( comment_id, test_object.get_account_id( voters[ vote_counter ] ) ) );

      // the weight the chain gave the vote is the one the rule gives
      const vote_weight expected = expected_vote_weight( votes_before, cashout->get_vote_rshares(), cashout->get_creation_time() );
      BOOST_REQUIRE_EQUAL( cvo.get_weight(), expected.weight );

      curve_printers[ comment_idx ].curve_items.emplace_back( curve_printer::curve_item{ db.head_block_time(), cvo.get_weight(), 0, voters[ vote_counter ],
        author_number, expected.max_weight } );

      ++vote_counter;
    }
  }

  void curation_gathering( reward_stat::rewards_stats& early_stats, reward_stat::rewards_stats& mid_stats, reward_stat::rewards_stats& late_stats, uint32_t comment_idx = 0 )
  {
    BOOST_REQUIRE_LT( comment_idx, curve_printers.size() );

    const auto& dgpo = db.get_dynamic_global_properties();

    for( auto& item : curve_printers[ comment_idx ].curve_items )
    {
      const auto& acc = db.get_account( item.account );
      item.reward = static_cast<uint32_t>( acc.curation_rewards.get_amount() );

      uint64_t _seconds = static_cast<uint64_t>( ( item.time - curve_printers[ comment_idx ].start_time ).to_seconds() );

      if( _seconds >= dgpo.get_early_voting_seconds() )
      {
        if( _seconds < ( dgpo.get_early_voting_seconds() + dgpo.get_mid_voting_seconds() ) )
          mid_stats.emplace_back( reward_stat{ PIXA_asset( item.reward ) } );
        else
          late_stats.emplace_back( reward_stat{ PIXA_asset( item.reward ) } );
      }
      else
      {
        early_stats.emplace_back( reward_stat{ PIXA_asset( item.reward ) } );
      }
    }
  }

  void curation_gathering( reward_stat::rewards_stats& early_stats, reward_stat::rewards_stats& late_stats, uint32_t comment_idx = 0 )
  {
    BOOST_REQUIRE_LT( comment_idx, curve_printers.size() );

    const auto& dgpo = db.get_dynamic_global_properties();

    for( auto& item : curve_printers[ comment_idx ].curve_items )
    {
      const auto& acc = db.get_account( item.account );
      item.reward = static_cast<uint32_t>( acc.curation_rewards.get_amount() );

      uint64_t _seconds = static_cast<uint64_t>( ( item.time - curve_printers[ comment_idx ].start_time ).to_seconds() );

      if( _seconds >= dgpo.get_reverse_auction_seconds() )
      {
        late_stats.emplace_back( reward_stat{ PIXA_asset( item.reward ) } );
      }
      else
      {
        early_stats.emplace_back( reward_stat{ PIXA_asset( item.reward ) } );
      }
    }
  }

  void make_payment( uint32_t back_offset_blocks = 0, uint32_t comment_idx = 0 )
  {
    BOOST_REQUIRE_LT( comment_idx, curve_printers.size() );

    auto _time = db.head_block_time();
    uint64_t _seconds = static_cast<uint64_t>( ( _time - curve_printers[ comment_idx ].start_time ).to_seconds() );

    _seconds += back_offset_blocks * HIVE_BLOCK_INTERVAL;

    if( cashout_time > _seconds )
      test_object.generate_blocks( _time + fc::seconds( cashout_time - _seconds ) );
  }

  PIXA_asset calculate_reward()
  {
    const auto& props = db.get_dynamic_global_properties();

    int64_t start_inflation_rate = int64_t( HIVE_INFLATION_RATE_START_PERCENT );
    int64_t inflation_rate_adjustment = int64_t( db.head_block_num() / HIVE_INFLATION_NARROWING_PERIOD );
    int64_t inflation_rate_floor = int64_t( HIVE_INFLATION_RATE_STOP_PERCENT );

    // below subtraction cannot underflow int64_t because inflation_rate_adjustment is <2^32
    int64_t current_inflation_rate = std::max( start_inflation_rate - inflation_rate_adjustment, inflation_rate_floor );

    auto new_pixa = ( props.get_virtual_supply() * current_inflation_rate ) / ( int64_t( HIVE_100_PERCENT ) * int64_t( HIVE_BLOCKS_PER_YEAR ) );
    return new_pixa * props.get_content_reward_percent() / HIVE_100_PERCENT;
  }

  PIXA_asset current_total_reward()
  {
    const auto& reward_idx = db.get_index< reward_fund_index, by_id >();

    auto fund_id = db.get_reward_fund().get_id();

    auto found = reward_idx.find( fund_id );
    if( found == reward_idx.end() )
      return PIXA_asset( 0 );

    return found->get_reward_balance();
  }

};

BOOST_FIXTURE_TEST_SUITE( curation_reward_tests, curation_database_fixture )

void basic_test_impl(
                      const std::string& test_name,
                      clean_database_fixture& mgr_test,
                      const window_input_data& early,
                      const window_input_data& mid,
                      const window_input_data& late,
                      const fc::optional<uint32_t>& offset = fc::optional<uint32_t>() )
{
  curation_rewards_handler crh( mgr_test, *( mgr_test.db ) );

  crh.prepare_author( { 0 } );
  crh.prepare_voters();
  mgr_test.generate_block();

  mgr_test.set_price_feed( PXS_price( 1000, 1000 ) );
  mgr_test.generate_block();

  crh.prepare_funds( early, mid, late );
  mgr_test.generate_block();

  uint32_t author_number = 0;
  std::string permlink  = "somethingpermlink";

  crh.prepare_comment( permlink, author_number );
  const auto creation_time = mgr_test.db->head_block_time();
  crh.set_start_time( creation_time );
  mgr_test.generate_block();

  if( offset.valid() )
    mgr_test.generate_blocks( mgr_test.db->head_block_time() + fc::seconds( *offset ) );

  std::vector<uint32_t> early_votes_time( early.nr_voters,  early.interval );
  std::vector<uint32_t> mid_votes_time(   mid.nr_voters,    mid.interval );
  std::vector<uint32_t> late_votes_time(  late.nr_voters,   late.interval );

  size_t vote_counter = 0;
  crh.voting( vote_counter, author_number, permlink, early_votes_time );
  BOOST_REQUIRE_LT( mgr_test.db->head_block_time(), creation_time + fc::seconds(crh.early_window) ); //too many early voters?
  if( !mid_votes_time.empty() )
  {
    mgr_test.generate_blocks( creation_time + fc::seconds( crh.early_window ) );
    mid_votes_time.front() = 0;
  }
  crh.voting( vote_counter, author_number, permlink, mid_votes_time );
  BOOST_REQUIRE_LT( mgr_test.db->head_block_time(), creation_time + fc::seconds( crh.mid_window ) ); //too many mid voters?
  if( !late_votes_time.empty() )
  {
    mgr_test.generate_blocks( creation_time + fc::seconds( crh.mid_window ) );
    late_votes_time.front() = 0;
  }
  crh.voting( vote_counter, author_number, permlink, late_votes_time );
  BOOST_REQUIRE_LT( mgr_test.db->head_block_time(), creation_time + fc::seconds( crh.late_window ) ); //too many late voters?
  crh.make_payment();

  reward_stat::rewards_stats early_stats;
  reward_stat::rewards_stats mid_stats;
  reward_stat::rewards_stats late_stats;

  crh.curation_gathering( early_stats, mid_stats, late_stats );
  BOOST_REQUIRE_EQUAL(early_stats.size(), early.nr_voters);
  BOOST_REQUIRE_EQUAL( mid_stats.size(), mid.nr_voters );
  BOOST_REQUIRE_EQUAL( late_stats.size(), late.nr_voters );

  reward_stat::display_stats( early_stats );
  reward_stat::display_stats( mid_stats );
  reward_stat::display_stats( late_stats );

  // Upstream expects every vote of the early window to earn the same, a vote of the mid window half
  // of that and one of the late window an eighth: that is its linear curation curve. Pixa kept
  // convergent_square_root, so what a vote earns also depends on the votes cast before it. Every
  // weight was checked against the rule when the vote was cast (crh.voting); here every curator has
  // to be paid by that weight.
  crh.verify_curation();

  print_all( std::cout, crh.get_printer() );
  print( std::cout, crh.get_printer() );

  std::ofstream file( test_name );
  print( file, crh.get_printer() );

  mgr_test.validate_database();
}

BOOST_AUTO_TEST_CASE( basic_test_v0 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Voting in every window." );

    PIXA_asset _a( curation_rewards_handler::default_amount );

    basic_test_impl( "00.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data{ 44/*nr_voters*/, 12/*interval*/    , _a }/*early*/,
                      window_input_data{ 38/*nr_voters*/, 4480/*interval*/  , _a }/*mid*/,
                      window_input_data{ 77/*nr_voters*/, 3925/*interval*/  , _a }/*late*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( basic_test_v1 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Voting in 2 windows: early, mid." );

    PIXA_asset _a( curation_rewards_handler::default_amount );

    basic_test_impl( "01.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data{ 44/*nr_voters*/, 12/*interval*/    , _a }/*early*/,
                      window_input_data{ 20/*nr_voters*/, 4479/*interval*/  , _a }/*mid*/,
                      window_input_data()/*late*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( basic_test_v2 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Voting in 2 windows: early, mid." );

    PIXA_asset _a( curation_rewards_handler::default_amount );

    basic_test_impl( "02.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data{ 69/*nr_voters*/, 12/*interval*/    , _a }/*early*/,
                      window_input_data{ 90/*nr_voters*/, 1930/*interval*/ , _a }/*mid*/,
                      window_input_data()/*late*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( basic_test_v3 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Voting in early window." );

    PIXA_asset _a( curation_rewards_handler::default_amount );

    basic_test_impl( "03.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data{ 50/*nr_voters*/, 1720/*interval*/, _a }/*early*/,
                      window_input_data()/*mid*/,
                      window_input_data()/*late*/, 12/*offset*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( basic_test_v4 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Voting in mid window." );

    PIXA_asset _a( curation_rewards_handler::default_amount );

    basic_test_impl( "04.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data()/*early*/,
                      window_input_data{ 50/*nr_voters*/, 300/*interval*/, _a }/*mid*/,
                      window_input_data()/*late*/, 12/*offset*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( basic_test_v5 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Voting in early window." );

    PIXA_asset _a( curation_rewards_handler::default_amount * 2 );

    basic_test_impl( "05.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data{ 50/*nr_voters*/, 1720/*interval*/, _a }/*early*/,
                      window_input_data()/*mid*/,
                      window_input_data()/*late*/, 12/*offset*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( basic_test_v6 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Voting in mid window." );

    PIXA_asset _a( curation_rewards_handler::default_amount * 2 );

    basic_test_impl( "06.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data()/*early*/,
                      window_input_data{ 50/*nr_voters*/, 300/*interval*/, _a }/*mid*/,
                      window_input_data()/*late*/, 12/*offset*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( basic_test_v7 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days)." );
    BOOST_TEST_MESSAGE( "Totally 50 voters vote on 1 comment" );
    BOOST_TEST_MESSAGE( "1 voter votes in early window, rest of voters vote in mid window." );

    PIXA_asset _a( curation_rewards_handler::default_amount * 2 );

    basic_test_impl( "07.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data{ 1/*nr_voters*/, 12/*interval*/, _a }/*early*/,
                      window_input_data{ 49/*nr_voters*/, 300/*interval*/, _a }/*mid*/,
                      window_input_data()/*late*/, 12/*offset*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( basic_test_v8 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days)." );
    BOOST_TEST_MESSAGE( "Totally 50 voters vote on 1 comment" );
    BOOST_TEST_MESSAGE( "5 voters vote in early window, rest of voters vote in mid window." );

    PIXA_asset _a( curation_rewards_handler::default_amount * 2 );

    basic_test_impl( "08.content_format.time:curation_reward.csv",
                      *this,
                      window_input_data{ 5/*nr_voters*/, 12/*interval*/, _a }/*early*/,
                      window_input_data{ 45/*nr_voters*/, 300/*interval*/, _a }/*mid*/,
                      window_input_data()/*late*/, 12/*offset*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( no_votes )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Lack of votes." );

    curation_rewards_handler crh( *this, *db );

    crh.prepare_author( { 0 } );
    generate_block();

    set_price_feed( PXS_price( 1000, 1000 ) );
    generate_block();

    uint32_t author_number = 0;
    std::string permlink  = "somethingpermlink";

    crh.prepare_comment( permlink, author_number );
    generate_block();

    generate_blocks( db->head_block_time() + fc::seconds( 60*60*24*7/*7 days like in mainnet*/ ) );

    reward_stat::rewards_stats early_stats;
    reward_stat::rewards_stats mid_stats;
    reward_stat::rewards_stats late_stats;

    crh.curation_gathering( early_stats, mid_stats, late_stats );

    auto found_author = crh.authors.find( author_number );
    BOOST_REQUIRE( found_author != crh.authors.end() );
    const auto& creator = db->get_account( found_author->second );
    BOOST_REQUIRE_EQUAL( creator.posting_rewards.get_amount(), 0 );

    auto cmp = []( const reward_stat& item )
    {
      return item.value.get_amount() == 0;
    };
    reward_stat::check_phase( early_stats, cmp );
    reward_stat::check_phase( mid_stats, cmp );
    reward_stat::check_phase( late_stats, cmp );

    print_all( std::cout, crh.get_printer() );
    print( std::cout, crh.get_printer() );

    validate_database();
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( one_vote_for_comment )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Only 1 vote per 1 comment." );

    curation_rewards_handler crh( *this, *db );

    crh.prepare_author( { 0, 1, 2 } );
    crh.prepare_10_voters();
    generate_block();

    set_price_feed( PXS_price( 1000, 1000 ) );
    generate_block();

    crh.prepare_funds();
    generate_block();

    std::string permlink  = "somethingpermlink";

    for( uint32_t i = 0 ; i < 3; ++i )
      crh.prepare_comment( permlink, i/*author_number*/ );
    crh.set_start_time( db->head_block_time() );
    generate_block();

    //Every comment has only 1 vote, but votes are created in different windows.
    size_t vote_counter = 0;

    uint32_t vote_time_early_window = 12;
    uint32_t vote_time_mid_window   = crh.early_window; // crh.early_window + 12
    uint32_t vote_time_late_window  = crh.mid_window;   // crh.early_window + 12 + crh.mid_window

    crh.voting( vote_counter, 0/*author_number*/, permlink, { vote_time_early_window } );
    crh.voting( vote_counter, 1/*author_number*/, permlink, { vote_time_mid_window } );
    crh.voting( vote_counter, 2/*author_number*/, permlink, { vote_time_late_window } );
    crh.make_payment();

    reward_stat::rewards_stats early_stats;
    reward_stat::rewards_stats mid_stats;
    reward_stat::rewards_stats late_stats;

    crh.curation_gathering( early_stats, mid_stats, late_stats );
    /*
      Description:
        vc0 - vote for comment_0
        vc1 - vote for comment_1
        vc2 - vote for comment_2

      |*****early_window*****|*****mid_window*****|*****late_window*****|
                vc0
                                      vc1
                                                            vc2

      Results:
          vc0 == vc1 == vc2
    */

    {
      // the only vote of a comment takes all of its curation, whatever its window; the three comments
      // have the same votes and are paid in the same block, so the three earn the same
      // (upstream: 623715 each, with its own split of the inflation and of a payout)
      crh.verify_curation( { 0, 1, 2 } );
      BOOST_REQUIRE_EQUAL( early_stats.size(), 1 );
      BOOST_REQUIRE_EQUAL( mid_stats.size(), 1 );
      BOOST_REQUIRE_EQUAL( late_stats.size(), 1 );
      BOOST_REQUIRE_EQUAL( early_stats[0].value, crh.comment_rewards[0].curation_tokens );
      BOOST_REQUIRE_EQUAL( mid_stats[0].value, crh.comment_rewards[1].curation_tokens );
      BOOST_REQUIRE_EQUAL( late_stats[0].value, crh.comment_rewards[2].curation_tokens );
      auto cmp = []( const reward_stat& item_a, const reward_stat& item_b )
      {
        return item_a.value.get_amount() > 0 && item_a.value == item_b.value;
      };
      reward_stat::check_phases( early_stats, mid_stats, cmp );
      reward_stat::check_phases( mid_stats, late_stats, cmp );
    }

    print_all( std::cout, crh.get_printer() );
    print( std::cout, crh.get_printer() );

    validate_database();
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( two_votes_for_comment )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards after HF25. Reward during whole rewards-time (7 days). Only 2 votes per 1 comment." );

    curation_rewards_handler crh( *this, *db );

    crh.prepare_author( { 0, 1, 2 } );
    crh.prepare_10_voters();
    generate_block();

    set_price_feed( PXS_price( 1000, 1000 ) );
    generate_block();

    crh.prepare_funds();
    generate_block();

    std::string permlink  = "somethingpermlink";

    for( uint32_t i = 0 ; i < 3; ++i )
      crh.prepare_comment( permlink, i/*author_number*/ );
    crh.set_start_time( db->head_block_time() );
    generate_block();

    /*
      Every comment has only 2 votes in different windows.
      comment_0: early_window,  mid_window
      comment_1: early_window,  late_window
      comment_2: mid_window,    late_window
    */
    size_t vote_counter = 0;

    uint32_t vote_time_early_window = 3600;
    uint32_t vote_time_mid_window   = crh.early_window;       // crh.early_window + 3600
    uint32_t vote_time_late_window  = crh.mid_window + 3600;  // crh.early_window + 3600 + crh.mid_window + 3600

    //Both votes are in the same block.
    crh.voting( vote_counter, 0/*author_number*/, permlink, { vote_time_early_window } );
    crh.voting( vote_counter, 1/*author_number*/, permlink, { 0 } );

    //Both votes are in the same block.
    crh.voting( vote_counter, 0/*author_number*/, permlink, { vote_time_mid_window } );
    crh.voting( vote_counter, 2/*author_number*/, permlink, { 0 } );

    //Both votes are in the same block.
    crh.voting( vote_counter, 1/*author_number*/, permlink, { vote_time_late_window } );
    crh.voting( vote_counter, 2/*author_number*/, permlink, { 0 } );

    crh.make_payment();

    reward_stat::rewards_stats early_stats;
    reward_stat::rewards_stats mid_stats;
    reward_stat::rewards_stats late_stats;

    crh.curation_gathering( early_stats, mid_stats, late_stats );
    /*
      Description:
        vc0a - vote(a) for comment_0      vc0b - vote(b) for comment_0
        vc1a - vote(a) for comment_1      vc1b - vote(b) for comment_1
        vc2a - vote(a) for comment_2      vc2b - vote(b) for comment_2

      |*****early_window*****|*****mid_window*****|*****late_window*****|
                vc0a                  vc0b
                vc1a                                        vc1b
                                      vc2a                  vc2b

      Results:
        sum( vc0a + vc0b ) == sum( vc1a + vc1b ) == sum( vc2a + vc2b )

        vc0a < vc1a
        vc1a > vc2a

        vc0b > vc1b
        vc1b < vc2b
    */
    {
      BOOST_REQUIRE_EQUAL( early_stats.size(),  2 );
      BOOST_REQUIRE_EQUAL( mid_stats.size(),    2 );
      BOOST_REQUIRE_EQUAL( late_stats.size(),   2 );

      // every curator is paid by the weight of its vote: the curve of the fund over the votes of the
      // comment, halved in the mid window and divided by eight in the late one (upstream's amounts,
      // for its linear curve: 415810 and 554413, 207905 and 498972, 69301 and 124743)
      crh.verify_curation( { 0, 1, 2 } );

      reward_stat::display_stats( early_stats );
      reward_stat::display_stats( mid_stats );
      reward_stat::display_stats( late_stats );

      auto vc0a = early_stats[ 0 ].value.get_amount();
      auto vc0b =   mid_stats[ 0 ].value.get_amount();

      auto vc1a = early_stats[ 1 ].value.get_amount();
      auto vc1b =  late_stats[ 0 ].value.get_amount();

      auto vc2a =   mid_stats[ 1 ].value.get_amount();
      auto vc2b =  late_stats[ 1 ].value.get_amount();

      BOOST_REQUIRE_LE( std::llabs( (int64_t)(vc0a + vc0b) - (int64_t)(vc1a + vc1b) ), 1 ); // equal totals may differ by 1 due to integer rounding
      BOOST_REQUIRE_LE( std::llabs( (int64_t)(vc1a + vc1b) - (int64_t)(vc2a + vc2b) ), 1 ); // equal totals may differ by 1 due to integer rounding

      BOOST_REQUIRE_LT( vc0a, vc1a );
      BOOST_REQUIRE_GT( vc1a, vc2a );

      BOOST_REQUIRE_GT( vc0b, vc1b );
      BOOST_REQUIRE_LT( vc1b, vc2b );
    }

    validate_database();
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_SUITE_END()


void two_comments_in_the_same_blocks_impl( cluster_database_fixture& cluster, bool restore_author_reward_curve )
{
    auto preparation = []( curation_rewards_handler& crh, cluster_database_fixture::ptr_hardfork_database_fixture& executor )
    {
      crh.prepare_author( { 0, 1 } );
      crh.prepare_voters_0_80();
      crh.create_printer();
      executor->generate_block();

      executor->set_price_feed( PXS_price( 1000, 1000 ) );
      executor->generate_block();

      crh.prepare_funds();
      executor->generate_block();

      return crh.calculate_reward();
    };

    auto execution = []( curation_rewards_handler& crh, cluster_database_fixture::ptr_hardfork_database_fixture& executor,
                          PIXA_asset& total_rewards_pool_before, PIXA_asset& total_rewards_pool_after )
    {
      size_t vote_counter = 0;

      std::string permlink  = "somethingpermlink";

      crh.prepare_comment( permlink, 0/*author_number*/ );
      crh.prepare_comment( permlink, 1/*author_number*/ );
      crh.set_start_time( executor->db->head_block_time() );
      executor->generate_block();

      const uint32_t nr_votes_first = 75;
      const uint32_t nr_votes_second = 1;

      //All votes( for both comments ) are in the same block.
      for( uint32_t i = 0; i < nr_votes_first; ++i )
        crh.voting( vote_counter, 0/*author_number*/, permlink, { 0 } );
      for( uint32_t i = 0; i < nr_votes_second; ++i )
        crh.voting( vote_counter, 1/*author_number*/, permlink, { 0 } );

      crh.make_payment( 1/*back_offset_blocks*/ );
      total_rewards_pool_before = crh.current_total_reward();
      crh.make_payment();
      total_rewards_pool_after = crh.current_total_reward();
    };

    std::vector<comment_reward_info> comment_rewards_hf24;

    auto hf24_content = [&]( cluster_database_fixture::ptr_hardfork_database_fixture& executor )
    {
      //=====hf24=====
      reward_stat::rewards_stats early_stats[2];
      reward_stat::rewards_stats late_stats[2];

      PIXA_asset total_rewards_pool_before;
      PIXA_asset total_rewards_pool_after;

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats[0], late_stats[0] );

        BOOST_REQUIRE_EQUAL( crh.comment_rewards.size(), 2 );
        comment_rewards_hf24 = crh.comment_rewards;
      }
      {
        //Move one element into second collection in order to display in better way.
        if( !early_stats[0].empty() )
        {
          early_stats[1].emplace_back( early_stats[0].back() );
          early_stats[0].pop_back();
        }

        if( !late_stats[0].empty() )
        {
          late_stats[1].emplace_back( late_stats[0].back() );
          late_stats[0].pop_back();
        }
      }
      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-24*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats[0] );
        reward_stat::display_stats( late_stats[0] );

        BOOST_TEST_MESSAGE( "curation rewards(2)" );
        reward_stat::display_stats( early_stats[1] );
        reward_stat::display_stats( late_stats[1] );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }

      uint32_t _sum_curation_rewards[2]  = { 0, 0 };
      {
        for( uint32_t c = 0; c < 2; ++c )
        {
          for( auto& item : early_stats[c] )
            _sum_curation_rewards[c] += item.value.get_amount();
        }

        BOOST_TEST_MESSAGE( "*****HF24:SUM CURATION REWARDS*****" );
        BOOST_TEST_MESSAGE( "sum_curation_rewards" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards[0] ).c_str() );
        BOOST_TEST_MESSAGE( "sum_curation_rewards(2)" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards[1] ).c_str() );

        BOOST_REQUIRE_EQUAL( _sum_curation_rewards[0], crh.comment_rewards[0].curation_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( _sum_curation_rewards[1], crh.comment_rewards[1].curation_tokens.get_amount() );
      }
      {
        /*
          Not used rewards are returned back after(!) processing all comments, therefore it doesn't matter how much it's returned,
          if all comments are in the same block.
        */
        crh.verify_curation( { 0, 1 } );
        // upstream, with 50% for curation and its own split of the inflation: 1839593 and 23845
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2376220 );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[1].author_tokens.get_amount(), 31683 );
      }

      executor->validate_database();
    };

    std::vector<comment_reward_info> comment_rewards_hf25;

    auto hf25_content = [&]( cluster_database_fixture::ptr_hardfork_database_fixture& executor )
    {
      //=====hf25=====
      reward_stat::rewards_stats early_stats[2];
      reward_stat::rewards_stats mid_stats[2];
      reward_stat::rewards_stats late_stats[2];

      PIXA_asset total_rewards_pool_before;
      PIXA_asset total_rewards_pool_after;

      if( restore_author_reward_curve )
      {
        executor->db_plugin->debug_update( []( database& db )
        {
          db.modify( db.get_reward_fund(), [&]( reward_fund_object& rfo )
          {
            rfo.set_author_reward_curve( convergent_linear );
          });
        });
      }

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 25 is activated**********************
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats[0], mid_stats[0], late_stats[0] );

        BOOST_REQUIRE_EQUAL( crh.comment_rewards.size(), 2 );
        comment_rewards_hf25 = crh.comment_rewards;
      }

      {
        //Move one element into second collection in order to display in better way.
        if( !early_stats[0].empty() )
        {
          early_stats[1].emplace_back( early_stats[0].back() );
          early_stats[0].pop_back();
        }

        if( !mid_stats[0].empty() )
        {
          mid_stats[1].emplace_back( mid_stats[0].back() );
          mid_stats[0].pop_back();
        }

        if( !late_stats[0].empty() )
        {
          late_stats[1].emplace_back( late_stats[0].back() );
          late_stats[0].pop_back();
        }
      }
      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-25*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats[0] );
        reward_stat::display_stats( mid_stats[0] );
        reward_stat::display_stats( late_stats[0] );

        BOOST_TEST_MESSAGE( "curation rewards(2)" );
        reward_stat::display_stats( early_stats[1] );
        reward_stat::display_stats( mid_stats[1] );
        reward_stat::display_stats( late_stats[1] );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment(2)" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment(2)" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }

      uint32_t _sum_curation_rewards[2]  = { 0, 0 };
      {
        for( uint32_t c = 0; c < 2; ++c )
        {
          for( auto& item : early_stats[c] )
            _sum_curation_rewards[c] += item.value.get_amount();
        }

        BOOST_TEST_MESSAGE( "*****HF25:SUM CURATION REWARDS*****" );
        BOOST_TEST_MESSAGE( "sum_curation_rewards" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards[0] ).c_str() );
        BOOST_TEST_MESSAGE( "sum_curation_rewards(2)" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards[1] ).c_str() );

        BOOST_REQUIRE_EQUAL( _sum_curation_rewards[0], crh.comment_rewards[0].curation_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( _sum_curation_rewards[1], crh.comment_rewards[1].curation_tokens.get_amount() );
      }
      {
        /*
          Not used rewards are returned back after(!) processing all comments, therefore it doesn't matter how much it's returned,
          if all comments are in the same block.
        */
        // Pixa's hardfork 25 leaves the author curve of hardfork 21 in place (upstream moved to linear, and paid
        // 1838919 and 24519 with it), so restoring that curve by hand changes nothing: both variants pay the same
        BOOST_REQUIRE( executor->db->get_reward_fund().get_author_reward_curve() == convergent_linear );
        crh.verify_curation( { 0, 1 } );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2376220 );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[1].author_tokens.get_amount(), 31683 );
      }

      executor->validate_database();
    };

    cluster.execute_hardfork<24>( hf24_content );
    cluster.execute_hardfork<25>( hf25_content );

    // Upstream expects its linear curve of hardfork 25 to move tokens from the first author to the second unless the
    // curve is restored ( hf24[0] > hf25[0], hf24[1] < hf25[1] ). With the curve kept, the two hardforks pay the same.
    BOOST_REQUIRE_EQUAL( comment_rewards_hf24[0].author_tokens.get_amount(), comment_rewards_hf25[0].author_tokens.get_amount() );
    BOOST_REQUIRE_EQUAL( comment_rewards_hf24[1].author_tokens.get_amount(), comment_rewards_hf25[1].author_tokens.get_amount() );
}

void two_comments_in_different_blocks_impl( cluster_database_fixture& cluster, bool restore_author_reward_curve )
{
    auto preparation = []( curation_rewards_handler& crh, cluster_database_fixture::ptr_hardfork_database_fixture& executor )
    {
      crh.prepare_author( { 0, 1 } );
      crh.prepare_voters_0_80();
      crh.create_printer();
      executor->generate_block();

      executor->set_price_feed( PXS_price( 1000, 1000 ) );
      executor->generate_block();

      crh.prepare_funds();
      executor->generate_block();

      return crh.calculate_reward();
    };

    auto execution = []( curation_rewards_handler& crh, cluster_database_fixture::ptr_hardfork_database_fixture& executor,
                          PIXA_asset total_rewards_pool_before[], PIXA_asset total_rewards_pool_after[] )
    {
      size_t vote_counter = 0;

      const uint32_t nr_votes_first = 75;
      const uint32_t nr_votes_second = 1;

      std::string permlink  = "somethingpermlink";

      crh.prepare_comment( permlink, 0/*author_number*/ );
      crh.set_start_time( executor->db->head_block_time() );
      executor->generate_block();

      //All votes( for both comments ) are in the same block.
      for( uint32_t i = 0; i < nr_votes_first; ++i )
        crh.voting( vote_counter, 0/*author_number*/, permlink, { 0 } );
      executor->generate_block();

      //More blocks in order to generate some rewards by inflation( especially, when HF is applied )
      const int increasing_rewards_factor = 100;
      executor->generate_blocks( increasing_rewards_factor );

      crh.prepare_comment( permlink, 1/*author_number*/ );
      crh.set_start_time( executor->db->head_block_time(), 1/*comment_idx*/ );
      executor->generate_block();

      //All votes( for both comments ) are in the same block.
      for( uint32_t i = 0; i < nr_votes_second; ++i )
        crh.voting( vote_counter, 1/*author_number*/, permlink, { 0 }, 1/*comment_idx*/ );
      executor->generate_block();

      crh.make_payment( 1/*back_offset_blocks*/ );
      total_rewards_pool_before[0] = crh.current_total_reward();
      crh.make_payment();
      total_rewards_pool_after[0] = crh.current_total_reward();

      executor->generate_blocks( increasing_rewards_factor );

      crh.make_payment( 1/*back_offset_blocks*/, 1/*comment_idx*/ );
      total_rewards_pool_before[1] = crh.current_total_reward();
      crh.make_payment( 0/*back_offset_blocks*/, 1/*comment_idx*/ );
      total_rewards_pool_after[1] = crh.current_total_reward();
    };

    std::vector<comment_reward_info> comment_rewards_hf24;

    auto hf24_content = [&]( cluster_database_fixture::ptr_hardfork_database_fixture& executor )
    {
      //=====hf24=====
      reward_stat::rewards_stats early_stats[2];
      reward_stat::rewards_stats late_stats[2];

      PIXA_asset total_rewards_pool_before[2];
      PIXA_asset total_rewards_pool_after[2];

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 24 is activated**********************
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats[0], late_stats[0] );
        crh.curation_gathering( early_stats[1], late_stats[1], 1/*comment_idx*/ );

        BOOST_REQUIRE_EQUAL( crh.comment_rewards.size(), 2 );
        comment_rewards_hf24 = crh.comment_rewards;
      }

      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-24*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats[0] );
        reward_stat::display_stats( late_stats[0] );

        BOOST_TEST_MESSAGE( "curation rewards(2)" );
        reward_stat::display_stats( early_stats[1] );
        reward_stat::display_stats( late_stats[1] );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before[0] );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after[0] );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment(2)" );
        reward_stat::display_reward( total_rewards_pool_before[1] );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment(2)" );
        reward_stat::display_reward( total_rewards_pool_after[1] );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }

      uint32_t _sum_curation_rewards[2]  = { 0, 0 };
      {
        for( uint32_t c = 0; c < 2; ++c )
        {
          for( auto& item : early_stats[c] )
            _sum_curation_rewards[c] += item.value.get_amount();
        }

        BOOST_TEST_MESSAGE( "*****HF24:SUM CURATION REWARDS*****" );
        BOOST_TEST_MESSAGE( "sum_curation_rewards" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards[0] ).c_str() );
        BOOST_TEST_MESSAGE( "sum_curation_rewards(2)" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards[1] ).c_str() );

        BOOST_REQUIRE_EQUAL( _sum_curation_rewards[0], crh.comment_rewards[0].curation_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( _sum_curation_rewards[1], crh.comment_rewards[1].curation_tokens.get_amount() );
      }
      {
        /*
          Not used rewards are returned back after processing first comment,
          therefore second reward in HF24 is higher than second reward in HF25.
        */
        crh.verify_curation( { 0, 1 } );
        // upstream: 2022264 and 14830
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2613141 );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[1].author_tokens.get_amount(), 16295 );
      }

      executor->validate_database();
    };

    std::vector<comment_reward_info> comment_rewards_hf25;

    auto hf25_content = [&]( cluster_database_fixture::ptr_hardfork_database_fixture& executor )
    {
      //=====hf25=====
      reward_stat::rewards_stats early_stats[2];
      reward_stat::rewards_stats mid_stats[2];
      reward_stat::rewards_stats late_stats[2];

      PIXA_asset total_rewards_pool_before[2];
      PIXA_asset total_rewards_pool_after[2];

      if( restore_author_reward_curve )
      {
        executor->db_plugin->debug_update( []( database& db )
        {
          db.modify( db.get_reward_fund(), [&]( reward_fund_object& rfo )
          {
            rfo.set_author_reward_curve( convergent_linear );
          });
        });
      }

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 25 is activated**********************
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats[0], mid_stats[0], late_stats[0] );
        crh.curation_gathering( early_stats[1], mid_stats[1], late_stats[1], 1/*comment_idx*/ );

        BOOST_REQUIRE( !crh.comment_rewards.empty() );
        comment_rewards_hf25 = crh.comment_rewards;
      }

      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-25*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats[0] );
        reward_stat::display_stats( mid_stats[0] );
        reward_stat::display_stats( late_stats[0] );

        BOOST_TEST_MESSAGE( "curation rewards(2)" );
        reward_stat::display_stats( early_stats[1] );
        reward_stat::display_stats( mid_stats[1] );
        reward_stat::display_stats( late_stats[1] );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before[0] );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after[0] );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment(2)" );
        reward_stat::display_reward( total_rewards_pool_before[1] );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment(2)" );
        reward_stat::display_reward( total_rewards_pool_after[1] );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }

      uint32_t _sum_curation_rewards[2]  = { 0, 0 };
      {
        for( uint32_t c = 0; c < 2; ++c )
        {
          for( auto& item : early_stats[c] )
            _sum_curation_rewards[c] += item.value.get_amount();
        }

        BOOST_TEST_MESSAGE( "*****HF25:SUM CURATION REWARDS*****" );
        BOOST_TEST_MESSAGE( "sum_curation_rewards" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards[0] ).c_str() );
        BOOST_TEST_MESSAGE( "sum_curation_rewards(2)" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards[1] ).c_str() );

        BOOST_REQUIRE_EQUAL( _sum_curation_rewards[0], crh.comment_rewards[0].curation_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( _sum_curation_rewards[1], crh.comment_rewards[1].curation_tokens.get_amount() );
      }
      {
        /*
          Not used rewards are returned back after processing first comment,
          therefore second reward in HF24 is higher than second reward in HF25.
        */
        // Pixa's hardfork 25 leaves the author curve of hardfork 21 in place, so both variants pay the same
        // (upstream: 2022264, then 2013 with the curve restored and 2070 with its linear curve). The second comment
        // gets less than at hardfork 24: there the reverse auction sent nearly all the curation of the first
        // comment back to the fund before the second one was paid.
        BOOST_REQUIRE( executor->db->get_reward_fund().get_author_reward_curve() == convergent_linear );
        crh.verify_curation( { 0, 1 } );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2613141 );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[1].author_tokens.get_amount(), 2675 );
      }

      executor->validate_database();
    };

    cluster.execute_hardfork<24>( hf24_content );
    cluster.execute_hardfork<25>( hf25_content );

    BOOST_REQUIRE_EQUAL(  comment_rewards_hf24[0].author_tokens.get_amount(), comment_rewards_hf25[0].author_tokens.get_amount() );
    BOOST_REQUIRE_GT(     comment_rewards_hf24[1].author_tokens.get_amount(), comment_rewards_hf25[1].author_tokens.get_amount() );
}

BOOST_FIXTURE_TEST_SUITE( curation_reward_tests2, cluster_database_fixture )

BOOST_AUTO_TEST_CASE( one_vote_per_comment )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards before and after HF25. Reward during whole rewards-time (7 days). Only 1 vote per 1 comment." );
    BOOST_TEST_MESSAGE( "HF24: inside `reverse_auction_seconds` window. HF25: inside `early` window." );

    auto preparation = []( curation_rewards_handler& crh, ptr_hardfork_database_fixture& executor )
    {
      crh.prepare_author( { 0 } );
      crh.prepare_10_voters();
      executor->generate_block();

      executor->set_price_feed( PXS_price( 1000, 1000 ) );
      executor->generate_block();

      crh.prepare_funds();
      executor->generate_block();

      return crh.calculate_reward();
    };

    auto execution = []( curation_rewards_handler& crh, ptr_hardfork_database_fixture& executor,
                          PIXA_asset& total_rewards_pool_before, PIXA_asset& total_rewards_pool_after )
    {
      size_t vote_counter = 0;
      uint32_t vote_01_time = 12;

      std::string permlink  = "somethingpermlink";

      crh.prepare_comment( permlink, 0/*author_number*/ );
      crh.set_start_time( executor->db->head_block_time() );
      executor->generate_block();

      crh.voting( vote_counter, 0/*author_number*/, permlink, { vote_01_time } );
      crh.make_payment( 1/*back_offset_blocks*/ );
      total_rewards_pool_before = crh.current_total_reward();
      crh.make_payment();
      total_rewards_pool_after = crh.current_total_reward();
    };

    std::vector<comment_reward_info> comment_rewards_hf24;

    auto hf24_content = [&]( ptr_hardfork_database_fixture& executor )
    {
      reward_stat::rewards_stats early_stats;
      reward_stat::rewards_stats late_stats;
      PIXA_asset total_rewards_pool_before;
      PIXA_asset total_rewards_pool_after;

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 24 is activated**********************
        //Only 1 vote in `reverse_auction_seconds` window.
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats, late_stats );

        BOOST_REQUIRE( !crh.comment_rewards.empty() );
        comment_rewards_hf24 = crh.comment_rewards;
      }

      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-24*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats );
        reward_stat::display_stats( late_stats );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }
      {
        /*
          early_stats.size() == 1
          late_stats == empty
          early_stats[0] < author_tokens[0]                 ( curation_reward < author_reward )
          reward > early_stats[0] + author_tokens[0]   ( current_reward > curation_reward + author_reward )
          checking exact values
        */
        BOOST_REQUIRE_EQUAL( early_stats.size(), 1 );
        BOOST_REQUIRE( late_stats.empty() );
        BOOST_REQUIRE_LT( early_stats[0].value.get_amount(), crh.comment_rewards[0].author_tokens.get_amount() );
        BOOST_REQUIRE_GT( crh.comment_rewards[0].total_reward.get_amount(), early_stats[0].value.get_amount() + crh.comment_rewards[0].author_tokens.get_amount() );
        crh.verify_curation();
        // upstream: 92506 and 1866522
        BOOST_REQUIRE_EQUAL( early_stats[0].value.get_amount(),   80376 );
        BOOST_REQUIRE_EQUAL( early_stats[0].value.get_amount(),   crh.comment_rewards[0].curation_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2411888 );
      }
      {
        /*
          total_rewards_pool_before + reward_per_block == total_rewards_pool_after + early_stats[0] + author_tokens[0]
        */
        auto _temp_before = total_rewards_pool_before.get_amount() + reward_per_block.get_amount();
        auto _temp_after = total_rewards_pool_after.get_amount() + early_stats[0].value.get_amount() + crh.comment_rewards[0].author_tokens.get_amount();
        BOOST_REQUIRE_EQUAL( _temp_before, _temp_after );
      }

      executor->validate_database();
    };

    std::vector<comment_reward_info> comment_rewards_hf25;

    auto hf25_content = [&]( ptr_hardfork_database_fixture& executor )
    {
      reward_stat::rewards_stats early_stats;
      reward_stat::rewards_stats mid_stats;
      reward_stat::rewards_stats late_stats;
      PIXA_asset total_rewards_pool_before;
      PIXA_asset total_rewards_pool_after;

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 25 is activated**********************
        //Only 1 vote in `early` window.
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats, mid_stats, late_stats );

        BOOST_REQUIRE( !crh.comment_rewards.empty() );
        comment_rewards_hf25 = crh.comment_rewards;
      }

      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-25*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats );
        reward_stat::display_stats( mid_stats );
        reward_stat::display_stats( late_stats );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }
      {
        /*
          early_stats.size() == 1
          mid_stats == empty
          late_stats == empty
          early_stats[0] == 40% of total_reward[0], author_tokens[0] the rest
          total_reward[0] = early_stats[0] + author_tokens[0]   ( current_reward == curation_reward + author_reward )
          checking exact values
        */
        BOOST_REQUIRE_EQUAL( early_stats.size(), 1 );
        BOOST_REQUIRE( mid_stats.empty() );
        BOOST_REQUIRE( late_stats.empty() );
        // the only curator takes the whole curation part: 40% of the payout on Pixa, the author 60%
        // (upstream, half and half: 1866521 and 1866522)
        crh.verify_curation();
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].total_reward.get_amount(), early_stats[0].value.get_amount() + crh.comment_rewards[0].author_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( early_stats[0].value.get_amount(),   1607925 );
        BOOST_REQUIRE_EQUAL( early_stats[0].value.get_amount(),   crh.comment_rewards[0].curation_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2411888 );
      }
      {
        /*
          total_rewards_pool_before + reward_per_block == total_rewards_pool_after + early_stats[0] + author_tokens[0]
        */
        auto _temp_before = total_rewards_pool_before.get_amount() + reward_per_block.get_amount();
        auto _temp_after = total_rewards_pool_after.get_amount() + early_stats[0].value.get_amount() + crh.comment_rewards[0].author_tokens.get_amount();
        BOOST_REQUIRE_EQUAL( _temp_before, _temp_after );
      }

      executor->validate_database();
    };

    execute_hardfork<24>( hf24_content );
    execute_hardfork<25>( hf25_content );

    BOOST_REQUIRE_EQUAL( comment_rewards_hf24[0].author_tokens.get_amount(), comment_rewards_hf25[0].author_tokens.get_amount() );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( one_vote_per_comment_v2 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards before and after HF25. Reward during whole rewards-time (7 days). Only 1 vote per 1 comment." );
    BOOST_TEST_MESSAGE( "HF24: exactly when `reverse_auction_seconds` window finishes. HF25: inside `early` window." );

    auto preparation = []( curation_rewards_handler& crh, ptr_hardfork_database_fixture& executor )
    {
      crh.prepare_author( { 0 } );
      crh.prepare_10_voters();
      executor->generate_block();

      executor->set_price_feed( PXS_price( 1000, 1000 ) );
      executor->generate_block();

      crh.prepare_funds();
      executor->generate_block();

      return crh.calculate_reward();
    };

    auto execution = []( curation_rewards_handler& crh, ptr_hardfork_database_fixture& executor,
                          PIXA_asset& total_rewards_pool_before, PIXA_asset& total_rewards_pool_after )
    {
      size_t vote_counter = 0;
      uint32_t vote_01_time = 300/*old value of 'reverse_auction_seconds'*/;

      std::string permlink  = "somethingpermlink";

      crh.prepare_comment( permlink, 0/*author_number*/ );
      crh.set_start_time( executor->db->head_block_time() );
      executor->generate_block();

      crh.voting( vote_counter, 0/*author_number*/, permlink, { vote_01_time } );
      crh.make_payment( 1/*back_offset_blocks*/ );
      total_rewards_pool_before = crh.current_total_reward();
      crh.make_payment();
      total_rewards_pool_after = crh.current_total_reward();
    };

    std::vector<comment_reward_info> comment_rewards_hf24;

    auto hf24_content = [&]( ptr_hardfork_database_fixture& executor )
    {
      reward_stat::rewards_stats early_stats;
      reward_stat::rewards_stats late_stats;
      PIXA_asset total_rewards_pool_before;
      PIXA_asset total_rewards_pool_after;

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 24 is activated**********************
        //Only 1 vote in `reverse_auction_seconds` window.
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats, late_stats );
        BOOST_REQUIRE( !crh.comment_rewards.empty() );
        comment_rewards_hf24 = crh.comment_rewards;
      }

      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-24*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats );
        reward_stat::display_stats( late_stats );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }
      {
        /*
          early_stats.size() == empty
          late_stats == 1
          late_stats[0] == 40% of total_reward[0], author_tokens[0] the rest
          crh.comment_rewards[0].total_reward.get_amount() == late_stats[0] + author_tokens[0]   ( current_reward == curation_reward + author_reward )
          checking exact values
        */
        BOOST_REQUIRE( early_stats.empty() );
        BOOST_REQUIRE_EQUAL( late_stats.size(), 1 );
        // the only curator takes the whole curation part: 40% of the payout on Pixa, the author 60%
        // (upstream, half and half: 1866521 and 1866522)
        crh.verify_curation();
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].total_reward.get_amount(), late_stats[0].value.get_amount() + crh.comment_rewards[0].author_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( late_stats[0].value.get_amount(),    1607925 );
        BOOST_REQUIRE_EQUAL( late_stats[0].value.get_amount(),    crh.comment_rewards[0].curation_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2411888 );
      }
      {
        /*
          total_rewards_pool_before + reward_per_block == total_rewards_pool_after + late_stats[0] + author_tokens[0]
        */
        auto _temp_before = total_rewards_pool_before.get_amount() + reward_per_block.get_amount();
        auto _temp_after = total_rewards_pool_after.get_amount() + late_stats[0].value.get_amount() + crh.comment_rewards[0].author_tokens.get_amount();
        BOOST_REQUIRE_EQUAL( _temp_before, _temp_after );
      }

      executor->validate_database();
    };

    std::vector<comment_reward_info> comment_rewards_hf25;

    auto hf25_content = [&]( ptr_hardfork_database_fixture& executor )
    {
      reward_stat::rewards_stats early_stats;
      reward_stat::rewards_stats mid_stats;
      reward_stat::rewards_stats late_stats;
      PIXA_asset total_rewards_pool_before;
      PIXA_asset total_rewards_pool_after;

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 25 is activated**********************
        //Only 1 vote in `early` window.
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats, mid_stats, late_stats );
        BOOST_REQUIRE( !crh.comment_rewards.empty() );
        comment_rewards_hf25 = crh.comment_rewards;
      }

      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-25*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats );
        reward_stat::display_stats( mid_stats );
        reward_stat::display_stats( late_stats );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }
      {
        /*
          early_stats.size() == 1
          mid_stats == empty
          late_stats == empty
          early_stats[0] == 40% of total_reward[0], author_tokens[0] the rest
          crh.comment_rewards[0].total_reward.get_amount() = early_stats[0] + author_tokens[0]   ( current_reward == curation_reward + author_reward )
          checking exact values
        */
        BOOST_REQUIRE_EQUAL( early_stats.size(), 1 );
        BOOST_REQUIRE( mid_stats.empty() );
        BOOST_REQUIRE( late_stats.empty() );
        // the only curator takes the whole curation part: 40% of the payout on Pixa, the author 60%
        // (upstream, half and half: 1866521 and 1866522)
        crh.verify_curation();
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].total_reward.get_amount(), early_stats[0].value.get_amount() + crh.comment_rewards[0].author_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( early_stats[0].value.get_amount(),   1607925 );
        BOOST_REQUIRE_EQUAL( early_stats[0].value.get_amount(),   crh.comment_rewards[0].curation_tokens.get_amount() );
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2411888 );
      }
      {
        /*
          total_rewards_pool_before + reward_per_block == total_rewards_pool_after + early_stats[0] + author_tokens[0]
        */
        auto _temp_before = total_rewards_pool_before.get_amount() + reward_per_block.get_amount();
        auto _temp_after = total_rewards_pool_after.get_amount() + early_stats[0].value.get_amount() + crh.comment_rewards[0].author_tokens.get_amount();
        BOOST_REQUIRE_EQUAL( _temp_before, _temp_after );
      }

      executor->validate_database();
    };

    execute_hardfork<24>( hf24_content );
    execute_hardfork<25>( hf25_content );

    BOOST_REQUIRE_EQUAL( comment_rewards_hf24[0].author_tokens.get_amount(), comment_rewards_hf25[0].author_tokens.get_amount() );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( five_votes_per_comment )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards before and after HF25. Reward during whole rewards-time (7 days). 5 votes per 1 comment." );
    BOOST_TEST_MESSAGE( "HF24: after `reverse_auction_seconds` window. HF25: inside `early` window." );

    auto preparation = []( curation_rewards_handler& crh, ptr_hardfork_database_fixture& executor )
    {
      crh.prepare_author( { 0 } );
      crh.prepare_10_voters();
      executor->generate_block();

      executor->set_price_feed( PXS_price( 1000, 1000 ) );
      executor->generate_block();

      crh.prepare_funds();
      executor->generate_block();

      return crh.calculate_reward();
    };

    auto execution = []( curation_rewards_handler& crh, ptr_hardfork_database_fixture& executor,
                          PIXA_asset& total_rewards_pool_before, PIXA_asset& total_rewards_pool_after )
    {
      size_t vote_counter = 0;
      uint32_t vote_01_time = 300/*old value of 'reverse_auction_seconds'*/ + 3;

      std::string permlink  = "somethingpermlink";

      crh.prepare_comment( permlink, 0/*author_number*/ );
      crh.set_start_time( executor->db->head_block_time() );
      executor->generate_block();

      crh.voting( vote_counter, 0/*author_number*/, permlink, { vote_01_time } );
      crh.voting( vote_counter, 0/*author_number*/, permlink, { 0 } );
      crh.voting( vote_counter, 0/*author_number*/, permlink, { 0 } );
      crh.voting( vote_counter, 0/*author_number*/, permlink, { 0 } );
      crh.voting( vote_counter, 0/*author_number*/, permlink, { 0 } );
      crh.make_payment( 1/*back_offset_blocks*/ );
      total_rewards_pool_before = crh.current_total_reward();
      crh.make_payment();
      total_rewards_pool_after = crh.current_total_reward();
    };

    std::vector<comment_reward_info> comment_rewards_hf24;

    auto hf24_content = [&]( ptr_hardfork_database_fixture& executor )
    {
      reward_stat::rewards_stats early_stats;
      reward_stat::rewards_stats late_stats;
      PIXA_asset total_rewards_pool_before;
      PIXA_asset total_rewards_pool_after;

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 24 is activated**********************
        //5 votes in `reverse_auction_seconds` window.
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats, late_stats );
        BOOST_REQUIRE( !crh.comment_rewards.empty() );
        comment_rewards_hf24 = crh.comment_rewards;
      }

      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-24*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats );
        reward_stat::display_stats( late_stats );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }

      const uint32_t nr_votes = 5;
      uint32_t _sum_curation_rewards = 0;
      {
        /*
          early_stats.size() == empty
          late_stats == nr_votes
          every reward == 40% of total_reward[0] * weight of the vote / weight of all votes
          author_tokens[0] == 60% of total_reward[0]
          total_reward[0] == _sum_curation_rewards + author_tokens[0] + what the divisions left
          checking exact values
        */
        BOOST_REQUIRE( early_stats.empty() );
        BOOST_REQUIRE_EQUAL( late_stats.size(), nr_votes );

        //calculating of auxiliary sum
        for( uint32_t i = 0; i < nr_votes; ++i )
          _sum_curation_rewards += late_stats[i].value.get_amount();

        BOOST_TEST_MESSAGE( "sum_curation_rewards" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards ).c_str() );

        BOOST_REQUIRE_EQUAL( _sum_curation_rewards, crh.comment_rewards[0].curation_tokens.get_amount() );

        // Five equal votes in one block: each is paid by the growth of the curation curve over the votes before it
        // (crh.voting checked every weight). Upstream's amounts go down slowly from vote to vote (373867, 373632,
        // 373398, 372928, 372694): its votes are small against its content constant. Pixa's constant is far
        // smaller (HIVE_CONTENT_CONSTANT_HF21), the curve is close to a square root there and the first vote
        // takes the largest part. The amounts do not go down in order either: the votes cross a step of the
        // square root the curve approximates (fc::uint128_approx_sqrt), after which a vote weighs more again.
        crh.verify_curation();
        BOOST_REQUIRE_EQUAL( late_stats[0].value.get_amount(),  711744 );
        BOOST_REQUIRE_EQUAL( late_stats[1].value.get_amount(),  286179 );
        BOOST_REQUIRE_EQUAL( late_stats[2].value.get_amount(),  197094 );
        BOOST_REQUIRE_EQUAL( late_stats[3].value.get_amount(),  228470 );
        BOOST_REQUIRE_EQUAL( late_stats[4].value.get_amount(),  184436 );

        // the author's 60%, and what the five divisions left for the fund (upstream: 1866522, 3 and 2 of rounding)
        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2411888 );
        const int64_t back_to_fund = crh.comment_rewards[0].total_reward.get_amount() - _sum_curation_rewards - crh.comment_rewards[0].author_tokens.get_amount();
        BOOST_REQUIRE_GE( back_to_fund, 0 );
        BOOST_REQUIRE_LT( back_to_fund, int64_t( nr_votes ) );
      }
      {
        /*
          total_rewards_pool_before + reward_per_block == total_rewards_pool_after + _sum + author_tokens[0]
        */
        auto _temp_before = total_rewards_pool_before.get_amount() + reward_per_block.get_amount();
        auto _temp_after = total_rewards_pool_after.get_amount() + _sum_curation_rewards + crh.comment_rewards[0].author_tokens.get_amount();
        BOOST_REQUIRE_EQUAL( _temp_before, _temp_after );
      }

      executor->validate_database();
    };

    std::vector<comment_reward_info> comment_rewards_hf25;

    auto hf25_content = [&]( ptr_hardfork_database_fixture& executor )
    {
      reward_stat::rewards_stats early_stats;
      reward_stat::rewards_stats mid_stats;
      reward_stat::rewards_stats late_stats;
      PIXA_asset total_rewards_pool_before;
      PIXA_asset total_rewards_pool_after;

      curation_rewards_handler crh( *executor, *( executor->db ) );

      PIXA_asset reward_per_block = preparation( crh, executor );

      {
        //**********************HF 25 is activated**********************
        //5 votes in `reverse_auction_seconds` window.
        execution( crh, executor, total_rewards_pool_before, total_rewards_pool_after );

        crh.curation_gathering( early_stats, mid_stats, late_stats );
        BOOST_REQUIRE( !crh.comment_rewards.empty() );
        comment_rewards_hf25 = crh.comment_rewards;
      }

      {
        BOOST_TEST_MESSAGE( "reward_per_block" );
        reward_stat::display_reward( reward_per_block );

        BOOST_TEST_MESSAGE( "*****HF-25*****" );
        BOOST_TEST_MESSAGE( "curation rewards" );
        reward_stat::display_stats( early_stats );
        reward_stat::display_stats( mid_stats );
        reward_stat::display_stats( late_stats );

        BOOST_TEST_MESSAGE( "current pool of rewards before payment" );
        reward_stat::display_reward( total_rewards_pool_before );
        BOOST_TEST_MESSAGE( "current pool of rewards after payment" );
        reward_stat::display_reward( total_rewards_pool_after );

        BOOST_TEST_MESSAGE( "comment rewards" );
        for( auto& item : crh.comment_rewards )
          reward_stat::display_comment_rewards( item );
      }

      const uint32_t nr_votes = 5;
      uint32_t _sum_curation_rewards = 0;
      {
        /*
          early_stats.size() == nr_votes
          mid_stats == empty
          late_stats == empty
          every reward == 40% of total_reward[0] * weight of the vote / weight of all votes
          author_tokens[0] == 60% of total_reward[0]
          total_reward[0] == _sum_curation_rewards + author_tokens[0] + what the divisions left
          checking exact values
        */
        BOOST_REQUIRE_EQUAL( early_stats.size(), nr_votes );
        BOOST_REQUIRE( mid_stats.empty() );
        BOOST_REQUIRE( late_stats.empty() );

        //calculating of auxiliary sum
        for( uint32_t i = 0; i < nr_votes; ++i )
          _sum_curation_rewards += early_stats[i].value.get_amount();

        BOOST_TEST_MESSAGE( "sum_curation_rewards" );
        BOOST_TEST_MESSAGE( std::to_string( _sum_curation_rewards ).c_str() );

        BOOST_REQUIRE_EQUAL( _sum_curation_rewards, crh.comment_rewards[0].curation_tokens.get_amount() );

        // Upstream's hardfork 25 pays five equal votes of the early window the same (373304 each): its curation
        // curve is linear. Pixa kept the curve of hardfork 21, so the five are paid as at hardfork 24.
        BOOST_REQUIRE( executor->db->get_reward_fund().get_curation_reward_curve() == convergent_square_root );
        crh.verify_curation();
        BOOST_REQUIRE_EQUAL( early_stats[0].value.get_amount(),  711744 );
        BOOST_REQUIRE_EQUAL( early_stats[1].value.get_amount(),  286179 );
        BOOST_REQUIRE_EQUAL( early_stats[2].value.get_amount(),  197094 );
        BOOST_REQUIRE_EQUAL( early_stats[3].value.get_amount(),  228470 );
        BOOST_REQUIRE_EQUAL( early_stats[4].value.get_amount(),  184436 );

        BOOST_REQUIRE_EQUAL( crh.comment_rewards[0].author_tokens.get_amount(), 2411888 );
        const int64_t back_to_fund = crh.comment_rewards[0].total_reward.get_amount() - _sum_curation_rewards - crh.comment_rewards[0].author_tokens.get_amount();
        BOOST_REQUIRE_GE( back_to_fund, 0 );
        BOOST_REQUIRE_LT( back_to_fund, int64_t( nr_votes ) );
      }
      {
        /*
          total_rewards_pool_before + reward_per_block == total_rewards_pool_after + _sum + author_tokens[0]
        */
        auto _temp_before = total_rewards_pool_before.get_amount() + reward_per_block.get_amount();
        auto _temp_after = total_rewards_pool_after.get_amount() + _sum_curation_rewards + crh.comment_rewards[0].author_tokens.get_amount();
        BOOST_REQUIRE_EQUAL( _temp_before, _temp_after );
      }

      executor->validate_database();
    };

    execute_hardfork<24>( hf24_content );
    execute_hardfork<25>( hf25_content );

    BOOST_REQUIRE_EQUAL( comment_rewards_hf24[0].author_tokens.get_amount(), comment_rewards_hf25[0].author_tokens.get_amount() );

  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( two_comments_in_the_same_blocks )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards before and after HF25. Reward during whole rewards-time (7 days). 2 comments in every hardfork." );
    BOOST_TEST_MESSAGE( "HF24: Both comments in `reverse_auction_seconds` window in the same block. First comment with many votes, second comment with 1 vote." );
    BOOST_TEST_MESSAGE( "HF25: Both comments in `early_window` in the same block. First comment with many votes, second comment with 1 vote." );

    /*
      Changes in HF25: 
        1)  curation_reward_curve:  convergent_square_root  ->  linear
        2)  author_reward_curve:    convergent_linear       ->  linear

      This test checks only the change number `1`, so it's possible to check how this change influences on author rewards,
      taking into consideration HF24 vs HF25.
    */
    two_comments_in_the_same_blocks_impl( *this, true/*restore_author_reward_curve*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( two_comments_in_the_same_blocks_v2 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards before and after HF25. Reward during whole rewards-time (7 days). 2 comments in every hardfork." );
    BOOST_TEST_MESSAGE( "HF24: Both comments in `reverse_auction_seconds` window in the same block. First comment with many votes, second comment with 1 vote." );
    BOOST_TEST_MESSAGE( "HF25: Both comments in `early_window` in the same block. First comment with many votes, second comment with 1 vote." );

    two_comments_in_the_same_blocks_impl( *this, false/*restore_author_reward_curve*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( two_comments_in_different_blocks )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards before and after HF25. Reward during whole rewards-time (7 days). 2 comments in every hardfork." );
    BOOST_TEST_MESSAGE( "HF24: Both comments in `reverse_auction_seconds` window in different blocks. First comment with many votes, second comment with 1 vote." );
    BOOST_TEST_MESSAGE( "HF25: Both comments in `early_window` in different blocks. First comment with many votes, second comment with 1 vote." );

    /*
      Changes in HF25: 
        1)  curation_reward_curve:  convergent_square_root  ->  linear
        2)  author_reward_curve:    convergent_linear       ->  linear

      This test checks only the change number `1`, so it's possible to check how this change influences on author rewards,
      taking into consideration HF24 vs HF25.
    */
    two_comments_in_different_blocks_impl( *this, true/*restore_author_reward_curve*/ );

  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_CASE( two_comments_in_different_blocks_v2 )
{
  try
  {
    BOOST_TEST_MESSAGE( "Testing: curation rewards before and after HF25. Reward during whole rewards-time (7 days). 2 comments in every hardfork." );
    BOOST_TEST_MESSAGE( "HF24: Both comments in `reverse_auction_seconds` window in different blocks. First comment with many votes, second comment with 1 vote." );
    BOOST_TEST_MESSAGE( "HF25: Both comments in `early_window` in different blocks. First comment with many votes, second comment with 1 vote." );

    two_comments_in_different_blocks_impl( *this, false/*restore_author_reward_curve*/ );
  }
  FC_LOG_AND_RETHROW()
}

BOOST_AUTO_TEST_SUITE_END()
