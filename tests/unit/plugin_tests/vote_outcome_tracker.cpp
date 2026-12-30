#include <boost/test/unit_test.hpp>

#include "../../../libraries/plugins/p2p/vote_outcome_tracker.hpp"

using namespace hive::plugins::p2p::detail;

BOOST_AUTO_TEST_SUITE( vote_outcome_tracker_tests )

BOOST_AUTO_TEST_CASE( tracks_competitor_across_blocks_until_our_vote_is_included )
{
  bool beaten = false;
  std::string first_competing_voter;

  observe_race_vote( beaten, first_competing_voter, "bot", "nabbas0786" );
  BOOST_CHECK( beaten );
  BOOST_CHECK_EQUAL( first_competing_voter, "nabbas0786" );

  const auto later = included_vote_outcome( beaten, "bot", first_competing_voter );
  BOOST_CHECK( !later.win );
  BOOST_CHECK_EQUAL( later.first_voter, "nabbas0786" );
  BOOST_CHECK_EQUAL( later.reason, "included_late" );
}

BOOST_AUTO_TEST_CASE( reports_first_when_unbeaten_and_ignores_own_vote_operations )
{
  bool beaten = false;
  std::string first_competing_voter;

  observe_race_vote( beaten, first_competing_voter, "bot", "bot" );
  BOOST_CHECK( !beaten );

  const auto first = included_vote_outcome( beaten, "bot", first_competing_voter );
  BOOST_CHECK( first.win );
  BOOST_CHECK_EQUAL( first.first_voter, "bot" );
  BOOST_CHECK_EQUAL( first.reason, "first" );
}

BOOST_AUTO_TEST_CASE( retains_earliest_competing_voter )
{
  bool beaten = false;
  std::string first_competing_voter;

  observe_race_vote( beaten, first_competing_voter, "bot", "first_rival" );
  observe_race_vote( beaten, first_competing_voter, "bot", "bot" );
  observe_race_vote( beaten, first_competing_voter, "bot", "second_rival" );

  const auto late = included_vote_outcome( beaten, "bot", first_competing_voter );
  BOOST_CHECK( !late.win );
  BOOST_CHECK_EQUAL( late.first_voter, "first_rival" );
}

BOOST_AUTO_TEST_CASE( timeout_distinguishes_outpaced_from_timeout )
{
  const auto outpaced = timeout_vote_outcome( true, "nabbas0786" );
  BOOST_CHECK( !outpaced.win );
  BOOST_CHECK_EQUAL( outpaced.reason, "outpaced" );
  BOOST_CHECK_EQUAL( outpaced.first_voter, "nabbas0786" );

  const auto timed_out = timeout_vote_outcome( false, "" );
  BOOST_CHECK( !timed_out.win );
  BOOST_CHECK_EQUAL( timed_out.reason, "timeout" );
  BOOST_CHECK( timed_out.first_voter.empty() );
}

BOOST_AUTO_TEST_SUITE_END()
