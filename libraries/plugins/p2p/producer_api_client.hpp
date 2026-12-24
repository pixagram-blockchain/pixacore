#pragma once

#include <hive/chain/full_transaction.hpp>

#include <fc/io/json.hpp>
#include <fc/network/http/connection.hpp>
#include <fc/network/resolve.hpp>
#include <fc/network/url.hpp>
#include <fc/thread/mutex.hpp>
#include <fc/thread/thread.hpp>
#include <fc/variant_object.hpp>

#include <boost/algorithm/string.hpp>
#include <boost/thread/lock_guard.hpp>

#include <functional>
#include <map>
#include <string>

namespace hive { namespace plugins { namespace p2p { namespace detail {

class producer_api_client
{
public:
  using event_handler_type = std::function< void( const fc::variant_object& ) >;

  void set_event_handler( event_handler_type handler )
  {
    event_handler = std::move( handler );
  }

  void add_target( const std::string& producer, const std::string& configured_url )
  {
    FC_ASSERT( !producer.empty(), "Producer API target requires a producer name" );
    FC_ASSERT( !configured_url.empty(), "Producer API target requires a URL" );

    const std::string url_string = configured_url.find( "://" ) == std::string::npos ?
      "http://" + configured_url : configured_url;
    const fc::url url( url_string );
    FC_ASSERT( url.proto() == "http" || url.proto() == "https",
      "Producer API target must use HTTP or HTTPS: ${url}", ( "url", url_string ) );
    FC_ASSERT( url.host().valid(), "Producer API target must include a host: ${url}", ( "url", url_string ) );
    FC_ASSERT( !url.user().valid() && !url.pass().valid(), "Producer API target must not contain credentials" );

    const uint16_t port = url.port().valid() ? *url.port() : ( url.proto() == "https" ? 443 : 80 );
    const auto endpoints = fc::resolve( *url.host(), port );
    FC_ASSERT( !endpoints.empty(), "Unable to resolve producer API target: ${url}", ( "url", url_string ) );

    target new_target;
    new_target.name = producer;
    new_target.url = url_string;
    new_target.host = *url.host();
    new_target.endpoint = endpoints.front();
    new_target.use_tls = url.proto() == "https";
    const auto inserted = targets.emplace( producer, std::move( new_target ) );
    FC_ASSERT( inserted.second, "Duplicate producer API target for ${producer}", ( "producer", producer ) );
  }

  bool empty() const
  {
    return targets.empty();
  }

  void warmup()
  {
    for( auto selected = targets.begin(); selected != targets.end(); ++selected )
      worker.async( [this, selected] { maintain_target( selected ); }, "producer_api_warmup" );
  }

  bool submit( const std::string& producer, const chain::full_transaction_ptr& transaction,
    const std::string& root_transaction, const fc::time_point& root_received_at, uint32_t attempt = 0 )
  {
    const auto selected = targets.find( producer );
    if( selected == targets.end() || !worker.is_running() )
      return false;

    const auto submitted_at = fc::time_point::now();
    const auto transaction_id = transaction->get_transaction_id().str();
    const auto producer_name = selected->first;
    worker.async( [this, selected, producer_name, transaction, root_transaction, root_received_at,
      submitted_at, transaction_id, attempt]
    {
      auto request_started_at = fc::time_point::now();
      int http_status = -1;
      bool accepted = false;
      bool connection_reused = false;
      int64_t connection_us = 0;
      std::string error;

      try
      {
        fc::mutable_variant_object params;
        params( "trx", transaction->get_transaction() )( "max_block_age", -1 );
        auto result = post( selected->second, "network_broadcast_api.broadcast_transaction", fc::variant( params ) );
        request_started_at = result.started_at;
        connection_reused = result.reused;
        connection_us = result.connection_us;
        http_status = result.response.status;

        if( !result.response.body.empty() )
        {
          const auto body = fc::json::from_string(
            std::string( result.response.body.begin(), result.response.body.end() ),
            fc::json::format_validation_mode::full ).get_object();
          accepted = http_status == fc::http::reply::OK && body.contains( "result" ) && !body.contains( "error" );
          if( body.contains( "error" ) )
          {
            const auto error_object = body["error"].get_object();
            error = error_object.contains( "message" ) ? error_object["message"].as_string() : "JSON-RPC error";
          }
        }
        else
          error = "Empty HTTP response";
      }
      catch( const fc::exception& e )
      {
        error = e.to_string();
        reset_connection( producer_name );
      }
      catch( const std::exception& e )
      {
        error = e.what();
        reset_connection( producer_name );
      }
      catch( ... )
      {
        error = "Unknown producer API error";
        reset_connection( producer_name );
      }

      const auto completed_at = fc::time_point::now();
      fc::variant_object_builder event;
      event( "type", "producer_api" )( "time", completed_at )
        ( "transaction", transaction_id )( "root_transaction", root_transaction )
        ( "producer", selected->first )( "endpoint", selected->second.url )
        ( "accepted", accepted )( "http_status", http_status )( "attempt", attempt + 1 )
        ( "connection_reused", connection_reused )( "connection_us", connection_us )
        ( "submission_delay_us", ( submitted_at - root_received_at ).count() )
        ( "queue_us", ( request_started_at - submitted_at ).count() )
        ( "request_us", ( completed_at - request_started_at ).count() )
        ( "end_to_end_us", ( completed_at - root_received_at ).count() );
      if( !error.empty() )
        event( "error", error.substr( 0, 512 ) );
      if( event_handler )
        event_handler( event.get() );

      if( attempt == 0 && boost::algorithm::icontains( error, "comment with" )
        && boost::algorithm::icontains( error, "not found" ) )
      {
        worker.schedule( [this, producer_name, transaction, root_transaction, root_received_at]
        {
          submit( producer_name, transaction, root_transaction, root_received_at, 1 );
        }, fc::time_point::now() + fc::milliseconds( 5 ), "producer_api_missing_root_retry" );
      }
    }, "producer_api_broadcast" );
    return true;
  }

  void quit()
  {
    if( worker.is_running() )
      worker.quit();
  }

private:
  struct target
  {
    std::string name;
    std::string url;
    std::string host;
    fc::ip::endpoint endpoint;
    bool use_tls = false;
  };
  struct connection_state
  {
    fc::http::connection_ptr plain;
    fc::http::ssl_connection_ptr tls;
    fc::mutex request_mutex;
  };
  struct post_result
  {
    fc::http::reply response;
    fc::time_point started_at;
    int64_t connection_us = 0;
    bool reused = false;
  };

  using target_iterator = std::map< std::string, target >::const_iterator;

  void reset_connection( const std::string& producer )
  {
    connections[ producer ].plain.reset();
    connections[ producer ].tls.reset();
  }

  post_result post( const target& selected, const std::string& method, const fc::variant& params )
  {
    auto& connection = connections[ selected.name ];
    boost::lock_guard<fc::mutex> lock( connection.request_mutex );

    post_result result;
    result.started_at = fc::time_point::now();
    result.reused = selected.use_tls ? static_cast<bool>( connection.tls ) : static_cast<bool>( connection.plain );
    if( selected.use_tls )
    {
      if( !connection.tls )
      {
        connection.tls = std::make_shared<fc::http::ssl_connection>();
        connection.tls->connect_to( selected.endpoint, selected.host );
      }
    }
    else if( !connection.plain )
    {
      connection.plain = std::make_shared<fc::http::connection>();
      connection.plain->connect_to( selected.endpoint );
    }
    result.connection_us = ( fc::time_point::now() - result.started_at ).count();

    fc::mutable_variant_object request;
    request( "jsonrpc", "2.0" )( "method", method )( "params", params )( "id", 1 );
    const auto request_body = fc::json::to_string( fc::variant( request ) );
    const fc::http::headers headers{
      fc::http::header( "User-Agent", "pixagram-voter/1.0" ),
      fc::http::header( "Accept", "application/json" ) };
    result.response = selected.use_tls ?
      connection.tls->request( "POST", selected.url, request_body, headers ) :
      connection.plain->request( "POST", selected.url, request_body, headers );
    return result;
  }

  void maintain_target( target_iterator selected )
  {
    try
    {
      const auto result = post( selected->second, "database_api.get_dynamic_global_properties",
        fc::variant( fc::variant_object() ) );
      if( result.response.status != fc::http::reply::OK || result.response.body.empty() )
        reset_connection( selected->first );
    }
    catch( ... )
    {
      reset_connection( selected->first );
    }

    if( worker.is_running() )
      worker.schedule( [this, selected] { maintain_target( selected ); },
        fc::time_point::now() + fc::seconds( 30 ), "producer_api_keepalive" );
  }

  std::map< std::string, target > targets;
  std::map< std::string, connection_state > connections;
  fc::thread worker{ "producer_api" };
  event_handler_type event_handler;
};

} } } }
