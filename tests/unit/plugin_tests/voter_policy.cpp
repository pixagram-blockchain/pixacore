#include <boost/test/unit_test.hpp>

#include "../../../libraries/plugins/p2p/downvote_math.hpp"
#include "../../../libraries/plugins/p2p/voter_policy.hpp"

#include <fstream>
#include <sstream>

using namespace hive::plugins::p2p::detail;

namespace {
struct voter_policy_fixture {};
}

BOOST_FIXTURE_TEST_SUITE( voter_policy_tests, voter_policy_fixture )

BOOST_AUTO_TEST_CASE( imports_the_live_pvote_snapshot )
{
  std::ifstream input( PVOTE_EXPORT_PATH );
  BOOST_REQUIRE( input.good() );
  voter_policy policy;
  std::stringstream contents;
  contents << input.rdbuf();
  try
  {
    policy.import_pvote( fc::json::from_string( contents.str(),
      fc::json::format_validation_mode::full ).get_object() );
  }
  catch( const fc::exception& e )
  {
    BOOST_FAIL( "pvote import failed: " << e.to_detail_string() );
  }
  catch( const std::exception& e )
  {
    BOOST_FAIL( "pvote import failed: " << e.what() );
  }

  BOOST_CHECK_EQUAL( policy.account_count( "bad-sheep" ), 24u );
  BOOST_CHECK_EQUAL( policy.account_count( "blacklist" ), 1u );
  BOOST_CHECK_EQUAL( policy.account_count( "downvote" ), 5u );
  BOOST_CHECK_EQUAL( policy.account_count( "good-sheep" ), 3u );
  BOOST_CHECK_EQUAL( policy.account_count( "og" ), 4u );
  BOOST_CHECK_EQUAL( policy.trust_count(), 4u );
  BOOST_CHECK_EQUAL( policy.trail_count(), 4u );
  BOOST_CHECK_EQUAL( policy.downvote_count(), 66u );
  BOOST_CHECK_EQUAL( policy.command_count(), 38u );
  BOOST_CHECK( policy.has( "downvote", "tiket" ) );
  BOOST_CHECK( policy.command_processed( "5b30d752c6e48eb572adfa4db0642a2c5ed92e95" ) );
  policy.remap_primary_voter( "bot", "anti" );
  BOOST_CHECK_EQUAL( policy.due_downvotes( "anti", 2000000000 ).size(), 5u );
  BOOST_CHECK( policy.due_downvotes( "bot", 2000000000 ).empty() );

  voter_policy restored;
  restored.restore_state( policy.export_state() );
  BOOST_CHECK_EQUAL( restored.downvote_count(), 66u );
  BOOST_CHECK_EQUAL( restored.command_count(), 38u );
  BOOST_CHECK_EQUAL( restored.active_trail_accounts().size(), 4u );
}

BOOST_AUTO_TEST_CASE( applies_list_precedence_and_trust_weights )
{
  voter_policy policy;
  const int64_t maximum = 1000000000000LL;
  const int64_t almost_full = maximum * 85 / 100;
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", almost_full, maximum ).reason, "trust_below_minimum" );
  policy.min_trust_score = 0.0;
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", almost_full, maximum ).weight, 100 );

  command_receipt receipt;
  receipt.account = "bot";
  receipt.transaction_id = "command-1";
  receipt.sender = "anti";
  payment_command command{ "list", "alice", "+", "og", "", "" };
  BOOST_CHECK( policy.apply_list_command( command, receipt ) );
  const auto og = policy.root_vote( "bot", "alice", almost_full, maximum );
  BOOST_CHECK( og.should_vote );
  BOOST_CHECK_EQUAL( og.weight, 10000 );
  BOOST_CHECK_EQUAL( og.trust_score, 100.0 );

  command.target = "alice";
  command.list = "bad-sheep";
  receipt.transaction_id = "command-2";
  BOOST_CHECK( policy.apply_list_command( command, receipt ) );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", almost_full, maximum ).weight, 50 );

  command.list = "blacklist";
  receipt.transaction_id = "command-3";
  BOOST_CHECK( policy.apply_list_command( command, receipt ) );
  BOOST_CHECK( !policy.root_vote( "bot", "alice", almost_full, maximum ).should_vote );

  command.action = "-";
  receipt.transaction_id = "command-4";
  BOOST_CHECK( policy.apply_list_command( command, receipt ) );
  command.list = "bad-sheep";
  command.action = "+";
  receipt.transaction_id = "command-5";
  BOOST_CHECK( policy.apply_list_command( command, receipt ) );
  const auto bad = policy.root_vote( "bot", "alice", almost_full, maximum );
  BOOST_CHECK_EQUAL( bad.weight, 50 );
  BOOST_CHECK_EQUAL( bad.account_list, "bad-sheep" );
  BOOST_CHECK( !policy.apply_list_command( command, receipt ) );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", maximum * 70 / 100, maximum ).reason, "mana_floor" );
}

BOOST_AUTO_TEST_CASE( uses_the_pvote_mana_curve_with_six_times_boost )
{
  voter_policy policy;
  policy.min_trust_score = 0.0;
  const int64_t maximum = 1000000000LL;
  BOOST_CHECK_EQUAL( voter_policy::mana_max_boost, 6.0 );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", maximum * 70 / 100, maximum ).reason, "curve_weight_below_minimum" );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", maximum * 85 / 100, maximum ).weight, 100 );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", maximum * 95 / 100, maximum ).weight, 433 );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", maximum * 99 / 100, maximum ).weight, 567 );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", maximum, maximum ).weight, 1200 );
}

BOOST_AUTO_TEST_CASE( uses_hf31_vote_cost_and_regeneration )
{
  const int64_t maximum = 1000000000LL;
  BOOST_CHECK_EQUAL( used_downvote_mana( 10000, maximum, 5, 576000 ), 30000000 );
  BOOST_CHECK_EQUAL( regenerate_voter_mana( maximum / 2, maximum, 100, 100 + 576000, 576000 ), maximum );

  voter_policy policy;
  policy.min_trust_score = 0.0;
  const auto decision = policy.root_vote( "bot", "alice", maximum, maximum, 5, 576000 );
  BOOST_REQUIRE( decision.should_vote );
  BOOST_CHECK_EQUAL( decision.weight, 1200 );
  BOOST_CHECK_EQUAL( decision.mana_cost, 3600000 );
}

BOOST_AUTO_TEST_CASE( ignores_authors_below_minimum_trust )
{
  voter_policy policy;
  const auto data = fc::json::from_string( R"({
    "format": "blockhit-pvote-export-v1",
    "account_lists": [],
    "author_stats": [
      {"author":"lowtrust","matured_posts":10,"big_posts":0,"weighted_posts":1.0,"prior_rate":0.01,"trust_score":19.0,"updated_at":100},
      {"author":"hightrust","matured_posts":10,"big_posts":0,"weighted_posts":2.0,"prior_rate":0.01,"trust_score":25.0,"updated_at":100}
    ],
    "vote_trail_accounts": [],
    "downvote_jobs": [],
    "list_command_receipts": [],
    "moderation_actions": [],
    "sync_state": []
  })", fc::json::format_validation_mode::full ).get_object();
  policy.import_pvote( data );
  const int64_t maximum = 1000000000000LL;

  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "alice", maximum, maximum ).reason, "trust_below_minimum" );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "lowtrust", maximum, maximum ).reason, "trust_below_minimum" );
  BOOST_CHECK( policy.root_vote( "bot", "hightrust", maximum, maximum ).should_vote );

  command_receipt receipt;
  receipt.account = "bot";
  receipt.transaction_id = "gs-cmd";
  payment_command gs{ "list", "bob", "+", "good-sheep", "", "" };
  BOOST_CHECK( policy.apply_list_command( gs, receipt ) );
  BOOST_CHECK_EQUAL( policy.root_vote( "bot", "bob", maximum, maximum ).reason, "trust_below_minimum" );

  receipt.transaction_id = "og-cmd";
  payment_command og{ "list", "bob", "+", "og", "", "" };
  BOOST_CHECK( policy.apply_list_command( og, receipt ) );
  BOOST_CHECK( policy.root_vote( "bot", "bob", maximum, maximum ).should_vote );
}

BOOST_AUTO_TEST_CASE( schedules_and_cancels_delayed_downvotes )
{
  voter_policy policy;
  command_receipt receipt;
  receipt.account = "bot";
  receipt.sender = "anti";
  receipt.created_at = 100.0;
  payment_command command{ "list", "alice", "+", "downvote", "", "" };
  receipt.transaction_id = "add-downvote";
  BOOST_CHECK( policy.apply_list_command( command, receipt ) );

  const auto decision = policy.root_vote( "bot", "alice", 1000000000000LL, 1000000000000LL );
  BOOST_CHECK( decision.schedule_downvote );
  BOOST_CHECK( !decision.should_vote );
  policy.schedule_downvote( "bot", "alice", "post", 1000, 100.0 );
  BOOST_REQUIRE( policy.get_downvote( "bot", "alice", "post" ).valid() );
  BOOST_CHECK_EQUAL( policy.get_downvote( "bot", "alice", "post" )->due_at, 433000 );
  BOOST_CHECK_EQUAL( policy.due_downvotes( "bot", 432999 ).size(), 0u );
  BOOST_CHECK_EQUAL( policy.due_downvotes( "bot", 433000 ).size(), 1u );

  command.action = "-";
  receipt.transaction_id = "remove-downvote";
  BOOST_CHECK( policy.apply_list_command( command, receipt ) );
  BOOST_CHECK_EQUAL( policy.get_downvote( "bot", "alice", "post" )->status, "cancelled" );
  BOOST_CHECK( policy.due_downvotes( "bot", 433000 ).empty() );
}

BOOST_AUTO_TEST_CASE( parses_pvote_payment_commands )
{
  const auto list = parse_payment_command( "alice + bad-sheep" );
  BOOST_CHECK_EQUAL( list.kind, "list" );
  BOOST_CHECK_EQUAL( list.target, "alice" );
  BOOST_CHECK_EQUAL( list.action, "+" );
  BOOST_CHECK_EQUAL( list.list, "bad-sheep" );
  BOOST_CHECK( parse_payment_command( "alice + unknown" ).kind.empty() );
  const auto zero = parse_payment_command( "alice zero {\"note\":\"  reviewed <now>  \"}" );
  BOOST_CHECK_EQUAL( zero.kind, "zero" );
  BOOST_CHECK_EQUAL( zero.note, "reviewed now" );
  BOOST_CHECK_EQUAL( parse_payment_command( "alice zero {\"note\":1}" ).error, "invalid_zero_note" );
}

BOOST_AUTO_TEST_CASE( calculates_zeroing_downvote_and_mana_boundary )
{
  const int64_t maximum = 1000000000000LL;
  downvote_input input;
  input.voting_mana_regeneration_seconds = 432000;
  input.net_rshares = 100000;
  input.cashout_time = 1800086400;
  input.now = 1800000000;
  input.effective_vests = maximum;
  input.voting_mana = maximum;
  input.downvote_mana = maximum / 4;
  input.voting_last_update = input.now;
  input.downvote_last_update = input.now;
  input.downvote_pool_percent = 2500;
  input.vote_power_reserve_rate = 1;

  auto result = calculate_zeroing_downvote( input );
  BOOST_CHECK( result.allowed );
  BOOST_CHECK_EQUAL( result.weight, -1 );

  const int64_t full_cost = used_downvote_mana( 10000, maximum, 1, input.voting_mana_regeneration_seconds );
  const int64_t reserve = maximum / 4 / 100;
  input.net_rshares = full_cost - 50000;
  input.downvote_mana = full_cost + reserve;
  result = calculate_zeroing_downvote( input );
  BOOST_CHECK( result.allowed );
  BOOST_CHECK_EQUAL( result.weight, -10000 );
  BOOST_CHECK_EQUAL( result.remaining_downvote_mana, reserve );

  --input.downvote_mana;
  result = calculate_zeroing_downvote( input );
  BOOST_CHECK( !result.allowed );
  BOOST_CHECK_EQUAL( result.reason, "insufficient_downvote_mana" );
  BOOST_CHECK_EQUAL( result.remaining_downvote_mana, reserve - 1 );
}

BOOST_AUTO_TEST_SUITE_END()
