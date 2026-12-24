#include <boost/test/unit_test.hpp>

#include "../../../libraries/plugins/p2p/route_controller.hpp"

#include <cmath>
#include <string>
#include <vector>

using hive::plugins::p2p::detail::route_controller;
using hive::plugins::p2p::detail::route_stats;

namespace {
struct route_controller_fixture {};
}

BOOST_FIXTURE_TEST_SUITE( route_controller_tests, route_controller_fixture )

BOOST_AUTO_TEST_CASE( ignores_producer_mismatches )
{
  route_controller routes;
  const std::vector<std::string> candidates = { "a" };
  BOOST_CHECK_CLOSE( routes.choose( candidates, "rex" ).score, 0.5, 0.0001 );

  routes.record( "a", "", true );
  BOOST_CHECK_CLOSE( routes.choose( candidates, "rex" ).score, 0.5, 0.0001 );

  routes.record( "a", "rex", true );
  BOOST_CHECK( routes.choose( candidates, "rex" ).score > 0.5 );
}

BOOST_AUTO_TEST_CASE( ranks_win_probability_instead_of_accumulated_wins )
{
  route_controller routes;
  for( size_t index = 0; index < 21; ++index )
    routes.record( "a", "training", index < 5 );
  routes.record( "b", "training", true );

  const auto decision = routes.choose( { "a", "b" }, "rex" );
  BOOST_CHECK_EQUAL( decision.route, "b" );
  BOOST_CHECK( decision.score > 0.0 );
}

BOOST_AUTO_TEST_CASE( producer_history_overrides_global_history )
{
  route_controller routes;
  for( size_t index = 0; index < 10; ++index )
  {
    routes.record( "a", "training", true );
    routes.record( "b", "training", false );
  }
  for( size_t index = 0; index < 5; ++index )
  {
    routes.record( "a", "rex", false );
    routes.record( "b", "rex", true );
  }

  BOOST_CHECK_EQUAL( routes.choose( { "a", "b" }, "rex" ).route, "b" );
  routes.choose( { "a", "b" }, "rex" );
  const auto decision = routes.choose( { "a", "b" }, "rex" );
  BOOST_CHECK_EQUAL( decision.route, "b" );
  BOOST_CHECK( !decision.exploration );
}

BOOST_AUTO_TEST_CASE( backup_producer_retries_a_winning_route )
{
  route_controller routes;
  const std::vector<std::string> candidates = { "primary-route", "anti-route" };
  const std::vector<std::string> targets = { "thorkellnft", "anti" };
  routes.record( "primary-route", "thorkellnft", true );
  routes.record( "anti-route", "anti", true );

  const auto primary = routes.choose( candidates, "thorkellnft", targets );
  BOOST_CHECK_EQUAL( primary.route, "primary-route" );
  BOOST_CHECK_EQUAL( primary.state, "retry_winner" );

  const auto backup = routes.choose( candidates, "thorkellnft", targets );
  BOOST_CHECK_EQUAL( backup.route, "anti-route" );
  BOOST_CHECK_EQUAL( backup.state, "retry_winner_backup" );
  BOOST_CHECK( !backup.exploration );
}

BOOST_AUTO_TEST_CASE( exploration_uses_producer_route_coverage )
{
  route_controller routes;
  routes.record( "a", "rex", false );
  routes.record( "a", "rex", false );
  routes.record( "b", "whale", false );
  routes.record( "b", "whale", false );

  routes.choose( { "a", "b" }, "rex" );
  BOOST_CHECK_EQUAL( routes.choose( { "a", "b" }, "rex" ).route, "b" );
  routes.choose( { "a", "b" }, "whale" );
  BOOST_CHECK_EQUAL( routes.choose( { "a", "b" }, "whale" ).route, "a" );
}

BOOST_AUTO_TEST_CASE( soft_lock_exploration_is_per_producer )
{
  route_controller routes;
  for( size_t index = 0; index < 20; ++index )
  {
    routes.record( "a", "rex", index < 13 );
    routes.record( "a", "whale", index < 13 );
  }
  routes.choose( { "a", "b" }, "rex" );

  for( size_t index = 0; index < 9; ++index )
  {
    const auto decision = routes.choose( { "a", "b" }, "whale" );
    BOOST_CHECK_EQUAL( decision.route, "a" );
    BOOST_CHECK( !decision.exploration );
  }
  const auto exploration = routes.choose( { "a", "b" }, "whale" );
  BOOST_CHECK_EQUAL( exploration.route, "b" );
  BOOST_CHECK( exploration.exploration );
}

BOOST_AUTO_TEST_CASE( decisions_use_recent_window_and_retain_full_history )
{
  route_stats stats;
  for( size_t index = 0; index < 5000; ++index )
    stats.add( true );
  for( size_t index = 0; index < 20; ++index )
    stats.add( false );

  BOOST_CHECK_EQUAL( stats.samples(), size_t{ 5000 } );
  BOOST_CHECK_EQUAL( stats.wins, uint32_t{ 4980 } );
  BOOST_CHECK_EQUAL( stats.decision_samples(), size_t{ 100 } );
  BOOST_CHECK_CLOSE( stats.decision_win_rate(), 0.8, 0.0001 );
  BOOST_CHECK( !stats.hard_locked() );
  BOOST_CHECK( stats.soft_locked() );
}

BOOST_AUTO_TEST_SUITE_END()
