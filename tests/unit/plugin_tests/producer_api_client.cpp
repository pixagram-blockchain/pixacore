#include <boost/test/unit_test.hpp>

#include "../../../libraries/plugins/p2p/producer_api_client.hpp"

#include <fc/network/http/server.hpp>
#include <fc/thread/future.hpp>

using hive::plugins::p2p::detail::producer_api_client;

namespace {
struct producer_api_client_fixture {};
}

BOOST_FIXTURE_TEST_SUITE( producer_api_client_tests, producer_api_client_fixture )

BOOST_AUTO_TEST_CASE( validates_targets )
{
  producer_api_client client;
  BOOST_CHECK( client.empty() );
  BOOST_CHECK( !client.submit( "alice", {}, {}, fc::time_point::now() ) );

  client.add_target( "alice", "127.0.0.1:8080" );
  BOOST_CHECK( !client.empty() );
  BOOST_CHECK_THROW( client.add_target( "alice", "127.0.0.1:8081" ), fc::exception );
  BOOST_CHECK_THROW( client.add_target( "bob", "ftp://127.0.0.1:8080" ), fc::exception );
  BOOST_CHECK_THROW( client.add_target( "bob", "http://user@127.0.0.1:8080" ), fc::exception );
}

BOOST_AUTO_TEST_CASE( submits_transaction_and_reports_acceptance )
{
  fc::http::server server;
  server.listen( fc::ip::endpoint::from_string( "127.0.0.1:0" ) );
  std::string request_body;
  server.on_request( [&]( const fc::http::request& request, const fc::http::server::response& response )
  {
    request_body.assign( request.body.begin(), request.body.end() );
    const std::string body = R"({"jsonrpc":"2.0","result":{},"id":1})";
    response.set_status( fc::http::reply::OK );
    response.set_length( body.size() );
    response.write( body.data(), body.size() );
  } );

  producer_api_client client;
  auto result_promise = fc::promise<fc::variant_object>::create( "producer_api_test_result" );
  client.set_event_handler( [result_promise]( const fc::variant_object& event )
  {
    result_promise->set_value( event );
  } );
  client.add_target( "alice", std::string( "http://" ) + std::string( server.get_local_endpoint() ) );

  hive::protocol::signed_transaction transaction;
  transaction.ref_block_num = 1;
  transaction.ref_block_prefix = 2;
  transaction.expiration = fc::time_point_sec( fc::time_point::now() + fc::seconds( 30 ) );
  const auto full_transaction = hive::chain::full_transaction_type::create_from_signed_transaction(
    transaction, hive::protocol::pack_type::hf26, false );
  const auto received_at = fc::time_point::now();

  BOOST_CHECK( client.submit( "alice", full_transaction, "root-transaction", received_at ) );
  const auto result = result_promise->wait( fc::seconds( 5 ) );
  client.quit();

  const auto request = fc::json::from_string( request_body, fc::json::format_validation_mode::full ).get_object();
  BOOST_CHECK_EQUAL( request["method"].as_string(), "network_broadcast_api.broadcast_transaction" );
  BOOST_CHECK_EQUAL( request["params"].get_object()["max_block_age"].as_int64(), -1 );
  BOOST_CHECK( request["params"].get_object()["trx"].is_object() );
  BOOST_CHECK_EQUAL( result["type"].as_string(), "producer_api" );
  BOOST_CHECK_EQUAL( result["producer"].as_string(), "alice" );
  BOOST_CHECK_EQUAL( result["root_transaction"].as_string(), "root-transaction" );
  BOOST_CHECK( result["accepted"].as_bool() );
  BOOST_CHECK_EQUAL( result["http_status"].as_int64(), fc::http::reply::OK );
  BOOST_CHECK_GE( result["request_us"].as_int64(), 0 );
  BOOST_CHECK_GE( result["end_to_end_us"].as_int64(), 0 );
}

BOOST_AUTO_TEST_CASE( retries_once_when_root_comment_is_missing )
{
  fc::tcp_server server;
  server.listen( fc::ip::endpoint::from_string( "127.0.0.1:0" ) );
  uint32_t request_count = 0;
  auto server_task = fc::async( [&]
  {
    auto connection = std::make_shared<fc::http::connection>();
    server.accept( connection->get_socket() );
    for( uint32_t attempt = 0; attempt < 2; ++attempt )
    {
      connection->read_request();
      ++request_count;
      const std::string body = request_count == 1
        ? R"({"jsonrpc":"2.0","error":{"code":-32003,"message":"Comment with id/permlink alice/post not found"},"id":1})"
        : R"({"jsonrpc":"2.0","result":{},"id":1})";
      const std::string headers = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string( body.size() ) + "\r\n\r\n";
      connection->get_socket().write( headers.data(), headers.size() );
      connection->get_socket().write( body.data(), body.size() );
    }
    connection->get_socket().close();
  }, "persistent_producer_test_server" );

  producer_api_client client;
  auto second_attempt = fc::promise<fc::variant_object>::create( "producer_api_second_attempt" );
  client.set_event_handler( [second_attempt]( const fc::variant_object& event )
  {
    if( event["attempt"].as_int64() == 2 )
      second_attempt->set_value( event );
  } );
  client.add_target( "alice", std::string( "http://" ) + std::string( server.get_local_endpoint() ) );

  hive::protocol::signed_transaction transaction;
  transaction.ref_block_num = 1;
  transaction.ref_block_prefix = 2;
  transaction.expiration = fc::time_point_sec( fc::time_point::now() + fc::seconds( 30 ) );
  const auto full_transaction = hive::chain::full_transaction_type::create_from_signed_transaction(
    transaction, hive::protocol::pack_type::hf26, false );

  BOOST_CHECK( client.submit( "alice", full_transaction, "root-transaction", fc::time_point::now() ) );
  const auto result = second_attempt->wait( fc::seconds( 5 ) );
  client.quit();
  server_task.wait( fc::seconds( 5 ) );

  BOOST_CHECK_EQUAL( request_count, 2u );
  BOOST_CHECK( result["accepted"].as_bool() );
  BOOST_CHECK_EQUAL( result["attempt"].as_int64(), 2 );
  BOOST_CHECK( result["connection_reused"].as_bool() );
  BOOST_CHECK_EQUAL( result["connection_us"].as_int64(), 0 );
  BOOST_CHECK_GE( result["end_to_end_us"].as_int64(), 5000 );
}

BOOST_AUTO_TEST_SUITE_END()
