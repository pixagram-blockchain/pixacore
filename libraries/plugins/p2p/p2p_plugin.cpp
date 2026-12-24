#include <hive/plugins/p2p/p2p_plugin.hpp>
#include <hive/plugins/p2p/p2p_default_seeds.hpp>
#include <hive/plugins/statsd/utility.hpp>

#include "downvote_math.hpp"
#include "producer_api_client.hpp"
#include "route_controller.hpp"
#include "voter_policy.hpp"
#include "vote_outcome_tracker.hpp"

#include <graphene/net/node.hpp>
#include <graphene/net/exceptions.hpp>

#include <hive/chain/database_exceptions.hpp>
#include <hive/chain/blockchain_worker_thread_pool.hpp>
#include <hive/chain/full_transaction.hpp>
#include <hive/chain/detail/state/account_object.hpp>
#include <hive/chain/detail/state/comment_object_multiindex.hpp>
#include <hive/protocol/crypto_memo.hpp>
#include <hive/protocol/hive_operations.hpp>

#include <appbase/shutdown_mgr.hpp>

#include <fc/network/ip.hpp>
#include <fc/network/resolve.hpp>
#include <fc/thread/thread.hpp>
#include <fc/io/json.hpp>

#include <boost/range/algorithm/reverse.hpp>
#include <boost/range/adaptor/reversed.hpp>
#include <boost/algorithm/string.hpp>

#include <boost/any.hpp>
#include <boost/scope_exit.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <utility>

using std::string;
using std::vector;

namespace hive { namespace plugins { namespace p2p {

using graphene::net::item_hash_t;
using graphene::net::item_id;
using graphene::net::message;
using graphene::net::block_message;
using graphene::net::trx_message;

using hive::protocol::block_header;
using hive::protocol::block_id_type;

namespace detail {

/// how often unresolved seed node hostnames are retried while the node runs
constexpr uint32_t HIVE_P2P_SEED_RESOLVE_RETRY_SECONDS = 60;

fc::variant read_voter_json( std::istream& input )
{
  std::stringstream contents;
  contents << input.rdbuf();
  return fc::json::from_string( contents.str(), fc::json::format_validation_mode::full );
}

class p2p_plugin_impl : public graphene::net::node_delegate
{
public:

  p2p_plugin_impl( plugins::chain::chain_plugin& c, appbase::application& app )
    : shutdown_helper( "P2P plugin", c.get_app(), c ), chain( c ), theApp( app )
  {
    producer_apis.set_event_handler( [this]( const fc::variant_object& event )
    {
      try
      {
        p2p_thread.async( [this, event]
        {
          write_route_event( event );
          ilog( "PRODUCER_API transaction=${transaction} producer=${producer} accepted=${accepted} "
            "status=${status} request_us=${request_us} end_to_end_us=${end_to_end_us}",
            ( "transaction", event["transaction"] )( "producer", event["producer"] )
            ( "accepted", event["accepted"] )( "status", event["http_status"] )
            ( "request_us", event["request_us"] )( "end_to_end_us", event["end_to_end_us"] ) );
        }, "producer_api_event" );
      }
      catch( const fc::exception& e )
      {
        wlog( "Unable to queue producer API result: ${e}", ( "e", e.to_string() ) );
      }
    } );
  }
  virtual ~p2p_plugin_impl()
  {
    ilog("P2P plugin is closing...");
    try
    {
      shutdown_helper.shutdown();
    }
    catch (...)
    {
      // this seems like it should never happen, the plugin should always be shut down
      // via pre_shutdown_plugin().  But if we do get here, we want to make
      // sure that exceptions thrown by shutdown() are caught so the standard library
      // doesn't terminate us
      elog("Swallowing exceptions from shutdown_helper");
    }
    ilog("P2P plugin was closed...");
    theApp.notify_status("P2P stopped");
  }

  bool is_included_block(const block_id_type& block_id);
  virtual hive::protocol::chain_id_type get_new_chain_id() const override;
  virtual hive::protocol::chain_id_type get_chain_id() const override;

  // node_delegate interface
  virtual bool has_item( const graphene::net::item_id& ) override;
  virtual bool handle_block(const std::shared_ptr<hive::chain::full_block_type>& full_block, bool) override;
  virtual void handle_transaction(const std::shared_ptr<hive::chain::full_transaction_type>& full_transaction) override;
  virtual void handle_message( const graphene::net::message& ) override;
  virtual std::vector< graphene::net::item_hash_t > get_block_ids( const std::vector< graphene::net::item_hash_t >&, uint32_t&, uint32_t ) override;
  virtual std::shared_ptr<chain::full_block_type> get_full_block(const block_id_type&) override;
  virtual std::vector< graphene::net::item_hash_t > get_blockchain_synopsis( const graphene::net::item_hash_t&, uint32_t ) override;
  virtual void sync_status( uint32_t, uint32_t ) override;
  virtual void connection_count_changed( uint32_t ) override;
  virtual uint32_t get_block_number( const graphene::net::item_hash_t& ) override;
  virtual fc::time_point_sec get_block_time(const graphene::net::item_hash_t& ) override;
  virtual fc::time_point_sec get_blockchain_now() override;
  virtual graphene::net::item_hash_t get_head_block_id() const override;
  virtual uint32_t get_last_irreversible_block_num() const override;
  virtual uint32_t estimate_last_known_fork_from_git_revision_timestamp( uint32_t ) const override;
  virtual void error_encountered( const std::string& message, const fc::oexception& error ) override;
  virtual std::deque<block_id_type>::const_iterator find_first_item_not_in_blockchain(const std::deque<block_id_type>& item_hashes_received) override;

  void notify_root_comment_transaction( const std::shared_ptr<chain::full_transaction_type>& full_transaction,
    const fc::time_point& received_at ) noexcept;
  void request_precomputing_transaction_signatures_if_useful();
  struct prepared_vote
  {
    hive::protocol::account_name_type voter;
    hive::protocol::account_name_type author;
    string permlink;
    int16_t weight = 0;
    string source = "root";
    hive::chain::full_transaction_ptr transaction;
    string root_transaction;
    string expected_producer;
    std::vector<string> producer_targets;
    string route;
    string route_state;
    bool exploration = false;
    bool track_outcome = true;
    bool allow_revote = false;
    bool accepted = false;
    int64_t mana_cost = 0;
    double trust_score = 0.0;
    double route_score = 0.0;
    fc::time_point broadcast_at = fc::time_point::min();
  };
  struct pending_vote
  {
    hive::protocol::account_name_type voter;
    hive::protocol::account_name_type author;
    string permlink;
    int16_t weight = 0;
    string source = "root";
    string transaction;
    string root_transaction;
    string expected_producer;
    string route;
    string route_state;
    bool exploration = false;
    fc::time_point broadcast_at;
    bool beaten = false;
    string first_competing_voter;
  };
  fc::optional<prepared_vote> prepare_vote( const hive::protocol::account_name_type& voter,
    const hive::protocol::account_name_type& author, const string& permlink, int16_t weight,
    const hive::protocol::signed_transaction& reference, const string& root_transaction,
    const string& source, const std::vector<string>& producers, bool track_outcome, double trust_score = 0.0 );
  std::vector<prepared_vote> prepare_root_votes( const hive::chain::full_transaction_ptr& full_transaction );
  void prepare_trail_votes( const pending_vote& primary,
    const hive::chain::full_transaction_ptr& primary_transaction );
  void broadcast_prepared_votes( std::vector<prepared_vote>& votes, const fc::time_point& received_at );
  void broadcast_producer_direct( const prepared_vote& vote, const fc::time_point& received_at );
  void accept_root_votes( std::vector<prepared_vote>& votes, const fc::time_point& received_at,
    const fc::time_point& prepared_at, const fc::time_point& root_accepted_at );
  void observe_vote_outcomes( const std::shared_ptr<hive::chain::full_block_type>& full_block );
  void finish_vote_outcome( const pending_vote& vote, const string& producer, bool included, bool win,
    uint32_t block_num, uint32_t transaction_position, const string& first_voter, bool same_block,
    const string& reason );
  void write_vote_event( const prepared_vote& vote, bool accepted, const fc::time_point& received_at,
    const fc::time_point& prepared_at, const fc::time_point& root_accepted_at,
    const fc::time_point& vote_accepted_at );
  void write_route_event( const fc::variant_object& event );
  void load_route_history();
  void load_voter_policy( const string& import_path );
  void save_voter_policy();
  void refresh_mana_cache();
  void observe_transaction_commands( const std::shared_ptr<chain::full_block_type>& full_block );
  void process_downvote_jobs();
  void process_downvote_job( const downvote_job& job );
  std::vector<string> expected_producers() const;
  void notify_full_block( const std::shared_ptr<chain::p2p_block_flow_control>& block_ctrl ) noexcept;

  fc::optional<fc::ip::endpoint> endpoint;
  vector<fc::ip::endpoint> seeds;
  /// seed node strings that did not resolve during initialization (e.g. no DNS yet); retried
  /// periodically on the p2p thread once the network is up, see retry_unresolved_seeds_loop()
  vector<string> unresolved_seeds;
  fc::future<void> retry_unresolved_seeds_task;
  void retry_unresolved_seeds_loop();
  string user_agent;
  fc::mutable_variant_object config;
  uint32_t max_connections = 0;
  bool force_validate = false;
  bool block_producer = false;

  hive::protocol::account_name_type voter_account;
  fc::optional<hive::protocol::private_key_type> voter_private_key;
  fc::optional<hive::protocol::private_key_type> voter_memo_private_key;
  std::set<std::tuple<hive::protocol::account_name_type, hive::protocol::account_name_type, string>> voted_posts;
  voter_policy policy;
  bool voter_policy_enabled = false;
  bool vote_trail_enabled = false;
  string voter_state_path;
  std::set<string> command_senders;
  uint32_t downvote_poll_ms = 30000;
  struct mana_cache
  {
    int64_t current = 0;
    int64_t maximum = 0;
    uint32_t last_update = 0;
  } voter_mana;
  producer_api_client producer_apis;
  route_controller routes;
  std::map<string, pending_vote> pending_votes;
  string route_events_path;
  std::ofstream route_events;
  uint32_t route_fallback_ms = 0;

  shutdown_mgr shutdown_helper;

  std::unique_ptr<graphene::net::node> node;

  plugins::chain::chain_plugin& chain;

  fc::thread p2p_thread;
  fc::thread full_block_notification_thread{ "full_block_notify" };
  std::atomic_bool full_block_notification_pending{ false };
  std::atomic_uint64_t full_block_notifications_dropped{ 0 };

  appbase::application& theApp;
  bool transaction_gossip_notifications = false;
  fc::thread transaction_gossip_notification_thread{ "transaction_gossip_notify" };
  std::atomic_bool transaction_gossip_notification_pending{ false };
  std::atomic_uint64_t transaction_gossip_notifications_dropped{ 0 };
};

////////////////////////////// Begin node_delegate Implementation //////////////////////////////
bool p2p_plugin_impl::has_item( const graphene::net::item_id& id )
{
  try
  {
    if( id.item_type == graphene::net::block_message_type )
      return chain.block_reader().is_known_block(id.item_hash);
    else
      return chain.db().with_read_lock( [&]() {
        return chain.db().is_known_transaction(id.item_hash);
      });
  }
  FC_CAPTURE_LOG_AND_RETHROW( (id) )
}

void p2p_plugin_impl::notify_full_block( const std::shared_ptr<chain::p2p_block_flow_control>& block_ctrl ) noexcept
{
  if( !chain::block_flow_control::full_block_notification_enabled() )
    return;

  bool expected = false;
  if( !full_block_notification_pending.compare_exchange_strong( expected, true ) )
  {
    const uint64_t dropped = ++full_block_notifications_dropped;
    if( dropped == 1 || dropped % 100 == 0 )
      wlog( "Dropped ${count} full block notifications because the notification worker is busy", ("count", dropped) );
    return;
  }

  try
  {
    full_block_notification_thread.async( [this, block_ctrl]
    {
      BOOST_SCOPE_EXIT(this_) {
        this_->full_block_notification_pending.store( false );
      } BOOST_SCOPE_EXIT_END

      try
      {
        theApp.notify_information( "Full block", "block", block_ctrl->get_full_block_report() );
      }
      catch( const fc::exception& e )
      {
        wlog( "Full block notification failed: ${e}", (e) );
      }
      catch( const std::exception& e )
      {
        wlog( "Full block notification failed: ${e}", ("e", e.what()) );
      }
      catch( ... )
      {
        wlog( "Full block notification failed with an unknown exception" );
      }
    }, "full_block_notification" );
  }
  catch( const fc::exception& e )
  {
    full_block_notification_pending.store( false );
    wlog( "Could not queue full block notification: ${e}", (e) );
  }
  catch( ... )
  {
    full_block_notification_pending.store( false );
    wlog( "Could not queue full block notification" );
  }
}

bool p2p_plugin_impl::handle_block(const std::shared_ptr<hive::chain::full_block_type>& full_block, bool sync_mode)
{ try {
  if( shutdown_helper.is_running() )
  {
    action_catcher ac( shutdown_helper, hive_p2p_handler_type::HIVE_P2P_BLOCK_HANDLER );

    uint32_t head_block_num = chain.block_reader().head_block_num();
    if (sync_mode)
      fc_ilog(fc::logger::get("sync"),
          "chain pushing sync block #${block_num} ${block_hash}, head is ${head_block_num}",
          ("block_num", full_block->get_block_num())
          ("block_hash", full_block->get_block_id())
          (head_block_num));
    else
      fc_ilog(fc::logger::get("sync"),
          "chain pushing block #${block_num} ${block_hash}, head is ${head_block_num}",
          ("block_num", full_block->get_block_num())
          ("block_hash", full_block->get_block_id())
          (head_block_num));

    try
    {
      // TODO: in the case where this block is valid but on a fork that's too old for us to switch to,
      // you can help the network code out by throwing a block_older_than_undo_history exception.
      // when the net code sees that, it will stop trying to push blocks from that chain, but
      // leave that peer connected so that they can get sync blocks from us
      bool result = false;
      {
        uint32_t skip_flags = (block_producer | force_validate) ? chain::database::skip_nothing : chain::database::skip_transaction_signatures;
        std::shared_ptr<chain::p2p_block_flow_control> p2p_block_ctrl;
        if (sync_mode)
          p2p_block_ctrl = std::make_shared<chain::sync_block_flow_control>(full_block, skip_flags);
        else
          p2p_block_ctrl = std::make_shared<chain::p2p_block_flow_control>(full_block, skip_flags);
        if( !sync_mode )
          notify_full_block( p2p_block_ctrl );
        result = chain.accept_block(p2p_block_ctrl, sync_mode);
        if( !sync_mode )
        {
          if( voter_policy_enabled )
          {
            refresh_mana_cache();
            observe_transaction_commands( full_block );
          }
          observe_vote_outcomes( full_block );
        }
      }

      if (!sync_mode)
      {
        fc::microseconds offset = fc::time_point::now() - full_block->get_block_header().timestamp;
        STATSD_TIMER("p2p", "offset", "block_arrival", offset, 1.0f, theApp)
        ilog("Got ${t} transactions on block ${b} by ${w} -- Block Time Offset: ${l} ms",
             ("t", full_block->get_block().transactions.size())
             ("b", full_block->get_block_num())
             ("w", full_block->get_block_header().witness)
             ("l", offset.count() / 1000));
      }

      return result;
    }
    catch (const chain::unlinkable_block_exception& e)
    {
      // translate to a graphene::net exception
      // this is already dlogged() to the default logger inside fork_database::push_block(),
      // additionally, we log it to the sync logger here
      fc_dlog(fc::logger::get("sync"), "Error when pushing block:\n${e}", ("e", e.to_detail_string()));
      FC_THROW_EXCEPTION(graphene::net::unlinkable_block_exception, "Error when pushing block:\n${e}", ("e", e.to_detail_string()));
    }
    catch (const fc::exception& e)
    {
      //fc_elog(fc::logger::get("sync"), "Error when pushing block:\n${e}", ("e", e.to_detail_string()));
      //elog("Error when pushing block:\n${e}", ("e", e.to_detail_string()));
      if (e.code() == 4080000)
      {
        elog("Rethrowing as graphene::net exception");
        FC_THROW_EXCEPTION(graphene::net::unlinkable_block_exception, "Error when pushing block:\n${e}", ("e", e.to_detail_string()));
      }
      else
      {
        throw;
      }
    }
  }
  else
  {
    dlog("Block ignored due to start p2p_plugin shutdown");
    FC_THROW_EXCEPTION(graphene::net::p2p_node_shutting_down_exception, "Preventing further processing of ignored block...");
  }
  return false;
} FC_CAPTURE_AND_RETHROW((sync_mode)) }

void p2p_plugin_impl::notify_root_comment_transaction(
  const std::shared_ptr<hive::chain::full_transaction_type>& full_transaction,
  const fc::time_point& received_at ) noexcept
{
  if( !transaction_gossip_notifications )
    return;

  bool has_root_comment = false;
  for( const auto& operation : full_transaction->get_transaction().operations )
  {
    if( operation.which() == hive::protocol::operation::tag<hive::protocol::comment_operation>::value
      && operation.get<hive::protocol::comment_operation>().parent_author == hive::protocol::account_name_type() )
    {
      has_root_comment = true;
      break;
    }
  }
  if( !has_root_comment )
    return;

  bool expected = false;
  if( !transaction_gossip_notification_pending.compare_exchange_strong( expected, true ) )
  {
    const uint64_t dropped = ++transaction_gossip_notifications_dropped;
    if( dropped == 1 || dropped % 100 == 0 )
      wlog( "Dropped ${count} transaction gossip notifications because the notification worker is busy", ("count", dropped) );
    return;
  }

  try
  {
    transaction_gossip_notification_thread.async( [this, full_transaction, received_at]
    {
      BOOST_SCOPE_EXIT(this_) {
        this_->transaction_gossip_notification_pending.store( false );
      } BOOST_SCOPE_EXIT_END

      try
      {
        const auto& transaction = full_transaction->get_transaction();
        const int64_t received_at_ms = received_at.sec_since_epoch() * 1000LL
          + ( received_at.time_since_epoch().count() % 1000000 ) / 1000;
        fc::variant_object_builder report;
        report
          ( "transaction_id", full_transaction->get_transaction_id() )
          ( "operations", transaction.operations )
          ( "received_at", received_at )
          ( "received_at_ms", received_at_ms );
        theApp.notify_information( "Root comment transaction", "transaction", report.get() );
      }
      catch( const fc::exception& e )
      {
        wlog( "Transaction gossip notification failed: ${e}", (e) );
      }
      catch( const std::exception& e )
      {
        wlog( "Transaction gossip notification failed: ${e}", ("e", e.what()) );
      }
      catch( ... )
      {
        wlog( "Transaction gossip notification failed with an unknown exception" );
      }
    }, "transaction_gossip_notification" );
  }
  catch( const fc::exception& e )
  {
    transaction_gossip_notification_pending.store( false );
    wlog( "Could not queue transaction gossip notification: ${e}", (e) );
  }
  catch( ... )
  {
    transaction_gossip_notification_pending.store( false );
    wlog( "Could not queue transaction gossip notification" );
  }
}

fc::optional<p2p_plugin_impl::prepared_vote> p2p_plugin_impl::prepare_vote(
  const hive::protocol::account_name_type& voter, const hive::protocol::account_name_type& author,
  const string& permlink, int16_t weight, const hive::protocol::signed_transaction& reference,
  const string& root_transaction, const string& source, const std::vector<string>& producers,
  bool track_outcome, double trust_score )
{
  try
  {
    hive::protocol::vote_operation vote;
    vote.voter = voter;
    vote.author = author;
    vote.permlink = permlink;
    vote.weight = weight;

    hive::protocol::signed_transaction vote_tx;
    vote_tx.ref_block_num = reference.ref_block_num;
    vote_tx.ref_block_prefix = reference.ref_block_prefix;
    vote_tx.expiration = reference.expiration;
    vote_tx.operations.emplace_back( std::move( vote ) );
    vote_tx.signatures.emplace_back( voter_private_key->sign_compact(
      vote_tx.sig_digest( chain.db().get_chain_id(), hive::protocol::pack_type::hf26 ) ) );

    prepared_vote prepared;
    prepared.voter = voter;
    prepared.author = author;
    prepared.permlink = permlink;
    prepared.weight = weight;
    prepared.source = source;
    prepared.trust_score = trust_score;
    prepared.root_transaction = root_transaction;
    prepared.expected_producer = producers.empty() ? string() : producers.front();
    prepared.producer_targets = producers;
    prepared.track_outcome = track_outcome;
    prepared.transaction = hive::chain::full_transaction_type::create_from_signed_transaction(
      vote_tx, hive::protocol::pack_type::hf26, false );
    return prepared;
  }
  catch( const fc::exception& e )
  {
    elog( "Internal voter preparation failed for ${voter} on ${author}/${permlink}: ${e}",
      ( "voter", voter )( "author", author )( "permlink", permlink )( "e", e.to_detail_string() ) );
  }
  catch( ... )
  {
    elog( "Internal voter preparation failed for ${voter} on ${author}/${permlink} with an unknown exception",
      ( "voter", voter )( "author", author )( "permlink", permlink ) );
  }
  return {};
}

std::vector<p2p_plugin_impl::prepared_vote> p2p_plugin_impl::prepare_root_votes(
  const hive::chain::full_transaction_ptr& full_transaction )
{
  std::vector<prepared_vote> votes;
  if( !voter_private_key.valid() )
    return votes;

  const string root_transaction = full_transaction->get_transaction_id().str();
  const auto& transaction = full_transaction->get_transaction();
  const auto producers = expected_producers();
  const auto now = fc::time_point::now();
  const auto& gpo = chain.db().get_dynamic_global_properties();
  const int64_t current_mana = regenerate_voter_mana( voter_mana.current, voter_mana.maximum,
    voter_mana.last_update, now.sec_since_epoch(), gpo.get_voting_mana_regeneration_seconds() );
  for( const auto& op : transaction.operations )
  {
    if( op.which() != hive::protocol::operation::tag<hive::protocol::comment_operation>::value )
      continue;

    const auto& comment = op.get<hive::protocol::comment_operation>();
    if( comment.parent_author.size() || voted_posts.count( { voter_account, comment.author, comment.permlink } ) )
      continue;

    int16_t weight = 100;
    int64_t mana_cost = 0;
    double trust_score = 0.0;
    if( voter_policy_enabled )
    {
      const auto decision = policy.root_vote( voter_account, comment.author, current_mana, voter_mana.maximum,
        gpo.get_vote_power_reserve_rate(), gpo.get_voting_mana_regeneration_seconds() );
      trust_score = decision.trust_score;
      if( decision.schedule_downvote &&
        !policy.get_downvote( voter_account, comment.author, comment.permlink ).valid() )
      {
        policy.schedule_downvote( voter_account, comment.author, comment.permlink, now.sec_since_epoch(),
          now.time_since_epoch().count() / 1000000.0 );
        save_voter_policy();
      }
      if( !decision.should_vote )
      {
        dlog( "VOTER_POLICY voter=${voter} author=${author} permlink=${permlink} reason=${reason} trust=${trust}",
          ( "voter", voter_account )( "author", comment.author )( "permlink", comment.permlink )
          ( "reason", decision.reason )( "trust", decision.trust_score ) );
        continue;
      }
      weight = decision.weight;
      mana_cost = decision.mana_cost;
    }

    auto prepared = prepare_vote( voter_account, comment.author, comment.permlink, weight, transaction,
      root_transaction, "root", producers, true, trust_score );
    if( prepared.valid() )
    {
      prepared->mana_cost = mana_cost;
      votes.emplace_back( std::move( *prepared ) );
    }
  }
  return votes;
}

void p2p_plugin_impl::prepare_trail_votes( const pending_vote& primary,
  const hive::chain::full_transaction_ptr& primary_transaction )
{
  if( !vote_trail_enabled )
    return;

  const auto registrations = policy.active_trail_accounts();
  if( registrations.empty() )
    return;
  const auto producers = expected_producers();
  std::vector<prepared_vote> votes;
  for( const auto& registration : registrations )
  {
    const hive::protocol::account_name_type trail_voter( registration.account );
    if( trail_voter == primary.voter || trail_voter == primary.author ||
      voted_posts.count( { trail_voter, primary.author, primary.permlink } ) )
      continue;

    bool eligible = false;
    chain.db().with_read_lock( [&]
    {
      const auto* account = chain.db().find_account( trail_voter );
      const auto comment = chain.db().find_comment( primary.author, primary.permlink );
      if( !account || !comment )
        return;
      const auto& votes_by_comment = chain.db().get_index<chain::comment_vote_index, chain::by_comment_voter>();
      if( votes_by_comment.find( boost::make_tuple( comment->get_id(), account->get_id() ) ) != votes_by_comment.end() )
        return;
      const int64_t maximum = account->get_effective_vesting_shares().get_amount();
      if( maximum <= 0 )
        return;
      const auto& gpo = chain.db().get_dynamic_global_properties();
      const int64_t now = gpo.get_head_block_time().sec_since_epoch();
      const int64_t current = regenerate_voter_mana( account->voting_manabar.current_mana, maximum,
        account->voting_manabar.last_update_time, now, gpo.get_voting_mana_regeneration_seconds() );
      const int64_t cost = used_downvote_mana( std::abs( primary.weight ), maximum,
        gpo.get_vote_power_reserve_rate(), gpo.get_voting_mana_regeneration_seconds() );
      const double before = static_cast<double>( current ) * 100.0 / maximum;
      const double after = static_cast<double>( current - cost ) * 100.0 / maximum;
      eligible = primary.weight != 0 && before >= 10.0 && after >= 10.0 && cost > voter_policy::dust_rshares;
    } );
    if( !eligible )
      continue;

    auto prepared = prepare_vote( trail_voter, primary.author, primary.permlink, primary.weight,
      primary_transaction->get_transaction(), primary.root_transaction, "trail", producers, false );
    if( prepared.valid() )
      votes.emplace_back( std::move( *prepared ) );
  }

  const auto received_at = fc::time_point::now();
  broadcast_prepared_votes( votes, received_at );
  const auto prepared_at = fc::time_point::now();
  accept_root_votes( votes, received_at, prepared_at, prepared_at );
}

void p2p_plugin_impl::broadcast_producer_direct( const prepared_vote& vote, const fc::time_point& received_at )
{
  uint32_t submissions = 0;
  for( const auto& producer : vote.producer_targets )
    if( !producer.empty() && producer_apis.submit( producer, vote.transaction, vote.root_transaction, received_at ) )
      ++submissions;

  if( submissions )
    ilog( "DIRECT_VOTE_QUEUED transaction=${transaction} current=${current} submissions=${submissions}",
      ( "transaction", vote.transaction->get_transaction_id() )( "current", vote.expected_producer )
      ( "submissions", submissions ) );
}

void p2p_plugin_impl::broadcast_prepared_votes( std::vector<prepared_vote>& votes, const fc::time_point& received_at )
{
  std::map<string, fc::ip::endpoint> connected_routes;
  for( const auto& peer : node->get_connected_peer_endpoints() )
    connected_routes.emplace( string( peer ), peer );
  std::vector<string> candidates;
  candidates.reserve( connected_routes.size() );
  for( const auto& route : connected_routes )
    candidates.push_back( route.first );

  for( auto& vote : votes )
  {
    if( !vote.allow_revote && !voted_posts.emplace( vote.voter, vote.author, vote.permlink ).second )
      continue;

    try
    {
      broadcast_producer_direct( vote, received_at );

      if( vote.track_outcome )
      {
        const auto decision = routes.choose( candidates, vote.expected_producer, vote.producer_targets );
        vote.route = decision.route;
        vote.route_state = decision.state;
        vote.exploration = decision.exploration;
        vote.route_score = decision.score;
      }
      else
      {
        vote.route = "gossip";
        vote.route_state = vote.source;
      }

      const auto selected = connected_routes.find( vote.route );
      if( selected != connected_routes.end() )
      {
        node->broadcast( vote.transaction, selected->second );
        p2p_thread.schedule( [this, transaction = vote.transaction]
        {
          try
          {
            if( shutdown_helper.is_running() && node )
              node->broadcast( transaction );
          }
          catch( const fc::exception& e )
          {
            wlog( "Delayed vote gossip failed: ${e}", ( "e", e.to_detail_string() ) );
          }
        }, fc::time_point::now() + fc::milliseconds( route_fallback_ms ), "delayed vote gossip" );
      }
      else
        node->broadcast( vote.transaction );

      vote.broadcast_at = fc::time_point::now();
      if( vote.track_outcome )
      {
        pending_vote pending;
        pending.voter = vote.voter;
        pending.author = vote.author;
        pending.permlink = vote.permlink;
        pending.weight = vote.weight;
        pending.source = vote.source;
        pending.transaction = vote.transaction->get_transaction_id().str();
        pending.root_transaction = vote.root_transaction;
        pending.expected_producer = vote.expected_producer;
        pending.route = vote.route;
        pending.route_state = vote.route_state;
        pending.exploration = vote.exploration;
        pending.broadcast_at = vote.broadcast_at;
        pending_votes[pending.transaction] = std::move( pending );
      }
      ilog( "ROUTE_SELECT transaction=${transaction} voter=${voter} route=${route} state=${state} exploration=${exploration} "
        "producer=${producer} score=${score} source=${source} weight=${weight}",
        ( "transaction", vote.transaction->get_transaction_id() )( "voter", vote.voter )( "route", vote.route )
        ( "state", vote.route_state )( "exploration", vote.exploration )
        ( "producer", vote.expected_producer )( "score", vote.route_score )
        ( "source", vote.source )( "weight", vote.weight ) );
    }
    catch( const fc::exception& e )
    {
      elog( "Internal vote broadcast failed for ${author}/${permlink}: ${e}",
        ( "author", vote.author )( "permlink", vote.permlink )( "e", e.to_detail_string() ) );
    }
    catch( ... )
    {
      elog( "Internal vote broadcast failed for ${author}/${permlink} with an unknown exception",
        ( "author", vote.author )( "permlink", vote.permlink ) );
    }
  }
}

void p2p_plugin_impl::accept_root_votes( std::vector<prepared_vote>& votes,
  const fc::time_point& received_at, const fc::time_point& prepared_at, const fc::time_point& root_accepted_at )
{
  for( auto& vote : votes )
  {
    if( vote.broadcast_at == fc::time_point::min() )
      continue;

    try
    {
      chain.accept_transaction( vote.transaction, chain::chain_plugin::lock_type::fc );
      vote.accepted = true;
      const fc::time_point vote_accepted_at = fc::time_point::now();
      if( voter_policy_enabled && vote.source == "root" && vote.voter == voter_account && vote.mana_cost > 0 )
      {
        const auto now = fc::time_point::now();
        voter_mana.current = regenerate_voter_mana( voter_mana.current, voter_mana.maximum,
          voter_mana.last_update, now.sec_since_epoch(),
          chain.db().get_dynamic_global_properties().get_voting_mana_regeneration_seconds() ) - vote.mana_cost;
        voter_mana.last_update = now.sec_since_epoch();
      }
      ilog( "INTERNAL_VOTE voter=${voter} author=${author} permlink=${permlink} transaction=${transaction} "
        "prepare_us=${prepare_us} root_accept_us=${root_accept_us} broadcast_us=${broadcast_us} "
        "vote_accept_us=${vote_accept_us} total_us=${total_us} source=${source} weight=${weight}",
        ( "voter", vote.voter )( "author", vote.author )( "permlink", vote.permlink )
        ( "transaction", vote.transaction->get_transaction_id() )
        ( "prepare_us", ( prepared_at - received_at ).count() )
        ( "root_accept_us", ( root_accepted_at - prepared_at ).count() )
        ( "broadcast_us", ( vote.broadcast_at - prepared_at ).count() )
        ( "vote_accept_us", ( vote_accepted_at - root_accepted_at ).count() )
        ( "total_us", ( vote.broadcast_at - received_at ).count() )
        ( "source", vote.source )( "weight", vote.weight ) );
      write_vote_event( vote, true, received_at, prepared_at, root_accepted_at, vote_accepted_at );
    }
    catch( const fc::exception& e )
    {
      elog( "Internal voter failed for ${author}/${permlink}: ${e}",
        ( "author", vote.author )( "permlink", vote.permlink )( "e", e.to_detail_string() ) );
      write_vote_event( vote, false, received_at, prepared_at, root_accepted_at, fc::time_point::now() );
    }
    catch( ... )
    {
      elog( "Internal voter failed for ${author}/${permlink} with an unknown exception",
        ( "author", vote.author )( "permlink", vote.permlink ) );
      write_vote_event( vote, false, received_at, prepared_at, root_accepted_at, fc::time_point::now() );
    }
  }
}

std::vector<string> p2p_plugin_impl::expected_producers() const
{
  try
  {
    return chain.db().with_read_lock( [this]
    {
      const auto now = fc::time_point::now();
      uint32_t slot = chain.db().get_slot_at_time( fc::time_point_sec( now ) );
      if( slot == 0 )
        slot = 1;

      const uint32_t target_count = chain.db().get_slot_time( slot ) <= now + fc::milliseconds( 250 ) ? 3 : 2;
      std::vector<string> producers;
      for( uint32_t offset = 0; offset < target_count; ++offset )
      {
        const string producer = chain.db().get_scheduled_witness( slot + offset );
        if( std::find( producers.begin(), producers.end(), producer ) == producers.end() )
          producers.emplace_back( producer );
      }
      return producers;
    } );
  }
  catch( const fc::exception& e )
  {
    wlog( "Unable to determine expected block producers: ${e}", ( "e", e.to_detail_string() ) );
    return {};
  }
}

void p2p_plugin_impl::write_route_event( const fc::variant_object& event )
{
  if( route_events_path.empty() )
    return;
  try
  {
    if( !route_events.is_open() )
      route_events.open( route_events_path, std::ios::app );
    route_events << fc::json::to_string( fc::variant( event ) ) << '\n';
    route_events.flush();
  }
  catch( const std::exception& e )
  {
    wlog( "Unable to write route event: ${e}", ( "e", e.what() ) );
  }
}

void p2p_plugin_impl::write_vote_event( const prepared_vote& vote, bool accepted,
  const fc::time_point& received_at, const fc::time_point& prepared_at,
  const fc::time_point& root_accepted_at, const fc::time_point& vote_accepted_at )
{
  fc::variant_object_builder event;
  event( "type", "vote" )( "time", fc::time_point::now() )
    ( "transaction", vote.transaction->get_transaction_id() )
    ( "root_transaction", vote.root_transaction )
    ( "voter", vote.voter )( "author", vote.author )( "permlink", vote.permlink )
    ( "weight", vote.weight )( "source", vote.source )( "trust_score", vote.trust_score )
    ( "route", vote.route )( "route_state", vote.route_state )
    ( "expected_producer", vote.expected_producer )( "producer_targets", vote.producer_targets )
    ( "exploration", vote.exploration )
    ( "route_score", vote.route_score )( "accepted", accepted )
    ( "prepare_us", ( prepared_at - received_at ).count() )
    ( "root_accept_us", ( root_accepted_at - prepared_at ).count() )
    ( "broadcast_us", ( vote.broadcast_at - prepared_at ).count() )
    ( "vote_accept_us", ( vote_accepted_at - root_accepted_at ).count() )
    ( "total_us", ( vote.broadcast_at - received_at ).count() );
  write_route_event( event.get() );
}

void p2p_plugin_impl::finish_vote_outcome( const pending_vote& vote, const string& producer,
  bool included, bool win, uint32_t block_num, uint32_t transaction_position,
  const string& first_voter, bool same_block, const string& reason )
{
  const string history_producer = vote.expected_producer == producer ? producer : string();
  routes.record( vote.route, history_producer, win );
  const auto* stats = routes.find_route( vote.route );
  fc::variant_object_builder event;
  event( "type", "outcome" )( "time", fc::time_point::now() )
    ( "transaction", vote.transaction )( "root_transaction", vote.root_transaction )
    ( "author", vote.author )( "permlink", vote.permlink )
    ( "route", vote.route )( "route_state", vote.route_state )
    ( "expected_producer", vote.expected_producer )( "producer", producer )
    ( "history_producer", history_producer )( "exploration", vote.exploration )
    ( "included", included )( "win", win )( "block_num", block_num )
    ( "transaction_position", transaction_position )( "first_voter", first_voter )
    ( "same_block", same_block )( "reason", reason )
    ( "latency_ms", ( fc::time_point::now() - vote.broadcast_at ).count() / 1000 );
  if( stats )
    event( "route_samples", stats->samples() )( "route_wins", stats->wins )
      ( "route_win_rate", stats->win_rate() )( "route_decision_samples", stats->decision_samples() )
      ( "route_decision_wins", stats->recent_wins )( "route_decision_win_rate", stats->decision_win_rate() )
      ( "route_confidence", stats->confidence() )( "hard_locked", stats->hard_locked() )
      ( "soft_locked", stats->soft_locked() );
  write_route_event( event.get() );
  pending_votes.erase( vote.transaction );
  ilog( "ROUTE_OUTCOME transaction=${transaction} route=${route} producer=${producer} win=${win} "
    "included=${included} reason=${reason} block=${block} position=${position}",
    ( "transaction", vote.transaction )( "route", vote.route )( "producer", producer )
    ( "win", win )( "included", included )( "reason", reason )( "block", block_num )
    ( "position", transaction_position ) );
}

void p2p_plugin_impl::observe_vote_outcomes( const std::shared_ptr<hive::chain::full_block_type>& full_block )
{
  if( pending_votes.empty() && !voter_policy_enabled )
    return;

  const auto& transactions = full_block->get_full_transactions();
  bool policy_changed = false;
  std::set<string> block_transactions;
  for( const auto& transaction : transactions )
    block_transactions.insert( transaction->get_transaction_id().str() );

  const string producer = full_block->get_block_header().witness;
  const uint32_t block_num = full_block->get_block_num();
  for( size_t transaction_position = 0; transaction_position < transactions.size(); ++transaction_position )
  {
    const auto& transaction = transactions[transaction_position];
    const string transaction_id = transaction->get_transaction_id().str();
    for( const auto& operation : transaction->get_transaction().operations )
    {
      if( operation.which() != hive::protocol::operation::tag<hive::protocol::vote_operation>::value )
        continue;
      const auto& vote = operation.get<hive::protocol::vote_operation>();
      for( auto& pending : pending_votes )
      {
        auto& pv = pending.second;
        if( !pv.beaten && pv.author == vote.author && pv.permlink == vote.permlink && pv.voter != vote.voter )
          detail::observe_race_vote( pv.beaten, pv.first_competing_voter, string( pv.voter ), string( vote.voter ) );
      }
      if( voter_policy_enabled && vote.weight < 0 )
        policy_changed = policy.confirm_downvote( vote.voter, vote.author, vote.permlink, block_num,
          transaction_id, fc::time_point::now().time_since_epoch().count() / 1000000.0 ) || policy_changed;
    }

    const auto own = pending_votes.find( transaction_id );
    if( own != pending_votes.end() )
    {
      const pending_vote vote = own->second;
      const auto outcome = detail::included_vote_outcome( vote.beaten, string( vote.voter ), vote.first_competing_voter );
      if( vote.source == "root" )
        prepare_trail_votes( vote, transaction );
      finish_vote_outcome( vote, producer, true, outcome.win, block_num,
        transaction_position, outcome.first_voter, block_transactions.count( vote.root_transaction ) != 0,
        outcome.reason );
      continue;
    }
  }

  std::vector<pending_vote> timeouts;
  const auto now = fc::time_point::now();
  for( const auto& pending : pending_votes )
    if( now - pending.second.broadcast_at > fc::seconds( 90 ) )
      timeouts.push_back( pending.second );
  for( const auto& vote : timeouts )
  {
    const auto outcome = detail::timeout_vote_outcome( vote.beaten, vote.first_competing_voter );
    finish_vote_outcome( vote, producer, false, outcome.win, block_num, 0, outcome.first_voter, false, outcome.reason );
  }
  if( policy_changed )
    save_voter_policy();
}

void p2p_plugin_impl::load_route_history()
{
  if( route_events_path.empty() )
    return;
  try
  {
    std::ifstream input( route_events_path );
    string line;
    while( std::getline( input, line ) )
    {
      try
      {
        const auto event = fc::json::from_string( line, fc::json::format_validation_mode::full,
          fc::json::strict_parser ).get_object();
        const auto type = event.find( "type" );
        if( type == event.end() || type->value().as_string() != "outcome" )
          continue;
        routes.record( event["route"].as_string(), event["history_producer"].as_string(),
          event["win"].as_bool() );
      }
      catch( const fc::exception& )
      {
      }
    }
    route_events.open( route_events_path, std::ios::app );
  }
  catch( const std::exception& e )
  {
    wlog( "Unable to restore route history: ${e}", ( "e", e.what() ) );
  }
}

void p2p_plugin_impl::load_voter_policy( const string& import_path )
{
  try
  {
    fc::variant_object data;
    if( !voter_state_path.empty() )
    {
      std::ifstream state( voter_state_path );
      if( state.good() )
        data = read_voter_json( state ).get_object();
    }
    if( data.size() == 0 && !import_path.empty() )
    {
      std::ifstream input( import_path );
      FC_ASSERT( input.good(), "Unable to open pvote import: ${path}", ( "path", import_path ) );
      data = read_voter_json( input ).get_object();
    }
    if( data.size() == 0 )
      return;
    if( data["format"].as_string() == "blockhit-voter-state-v1" )
      policy.restore_state( data );
    else
      policy.import_pvote( data );
    policy.remap_primary_voter( "bot", voter_account );
    voter_policy_enabled = true;
    if( data["format"].as_string() != "blockhit-voter-state-v1" )
      save_voter_policy();
    ilog( "VOTER_POLICY_LOADED trust=${trust} trails=${trails} downvotes=${downvotes} commands=${commands}",
      ( "trust", policy.trust_count() )( "trails", policy.trail_count() )
      ( "downvotes", policy.downvote_count() )( "commands", policy.command_count() ) );
  }
  catch( const fc::exception& e )
  {
    FC_THROW_EXCEPTION( fc::invalid_arg_exception, "Unable to load voter policy: ${e}", ( "e", e.to_detail_string() ) );
  }
}

void p2p_plugin_impl::save_voter_policy()
{
  if( voter_state_path.empty() )
    return;
  try
  {
    const string temporary_path = voter_state_path + ".tmp";
    {
      std::ofstream output( temporary_path, std::ios::trunc );
      if( !output.good() )
        throw std::runtime_error( "Unable to open voter state for writing" );
      output << fc::json::to_string( fc::variant( policy.export_state() ) ) << '\n';
      output.flush();
      if( !output.good() )
        throw std::runtime_error( "Unable to write voter state" );
    }
    if( std::rename( temporary_path.c_str(), voter_state_path.c_str() ) != 0 )
      throw std::runtime_error( "Unable to replace voter state" );
  }
  catch( const std::exception& e )
  {
    elog( "Unable to persist voter policy: ${e}", ( "e", e.what() ) );
  }
}

void p2p_plugin_impl::refresh_mana_cache()
{
  if( voter_account.size() == 0 )
    return;
  try
  {
    chain.db().with_read_lock( [this]
    {
      const auto* account = chain.db().find_account( voter_account );
      if( !account )
      {
        voter_mana = {};
        return;
      }
      voter_mana.maximum = account->get_effective_vesting_shares().get_amount();
      voter_mana.current = account->voting_manabar.current_mana;
      voter_mana.last_update = account->voting_manabar.last_update_time;
      const auto now = chain.db().head_block_time().sec_since_epoch();
      voter_mana.current = regenerate_voter_mana( voter_mana.current, voter_mana.maximum,
        voter_mana.last_update, now,
        chain.db().get_dynamic_global_properties().get_voting_mana_regeneration_seconds() );
      voter_mana.last_update = now;
    } );
  }
  catch( const fc::exception& e )
  {
    wlog( "Unable to refresh voter mana: ${e}", ( "e", e.to_detail_string() ) );
  }
}

void p2p_plugin_impl::observe_transaction_commands( const std::shared_ptr<chain::full_block_type>& full_block )
{
  if( !voter_memo_private_key.valid() || command_senders.empty() )
    return;

  for( const auto& transaction : full_block->get_full_transactions() )
  {
    const auto transaction_id = transaction->get_transaction_id().str();
    const auto& operations = transaction->get_transaction().operations;
    for( size_t operation_index = 0; operation_index < operations.size(); ++operation_index )
    {
      const auto& op = operations[operation_index];
      if( op.which() != hive::protocol::operation::tag<hive::protocol::transfer_operation>::value )
        continue;
      const auto& transfer = op.get<hive::protocol::transfer_operation>();
      const string command_id = transaction_id + ":" + std::to_string( operation_index );
      if( transfer.to != voter_account || !command_senders.count( string( transfer.from ) ) ||
        transfer.amount.symbol != PIXA_SYMBOL || transfer.amount.amount <= 0 || transfer.memo.empty() ||
        transfer.memo.front() != '#' || policy.command_processed( command_id ) )
        continue;

      command_receipt receipt;
      receipt.account = voter_account;
      receipt.transaction_id = command_id;
      receipt.block_num = full_block->get_block_num();
      receipt.block_time = full_block->get_block_header().timestamp.sec_since_epoch();
      receipt.sender = transfer.from;
      receipt.created_at = fc::time_point::now().time_since_epoch().count() / 1000000.0;
      try
      {
        hive::protocol::crypto_memo memo;
        auto command_text = memo.decrypt( [this]( const hive::protocol::public_key_type& key )
          -> fc::optional<hive::protocol::private_key_type>
        {
          if( key == voter_memo_private_key->get_public_key() )
            return *voter_memo_private_key;
          return {};
        }, transfer.memo );
        FC_ASSERT( command_text != transfer.memo, "memo_decryption_failed" );
        if( !command_text.empty() && command_text.front() == '#' )
          command_text.erase( command_text.begin() );
        boost::algorithm::trim( command_text );
        const auto command = parse_payment_command( command_text );
        receipt.target = command.target;
        receipt.action = command.action;
        receipt.list = command.list;
        if( !command.error.empty() )
          FC_THROW( command.error );
        if( command.kind == "list" )
        {
          policy.apply_list_command( command, receipt );
          receipt.status = "applied";
        }
        else if( command.kind == "zero" )
          FC_THROW( "zero_command_requires_moderation_worker" );
        else
          FC_THROW( "invalid_command" );
      }
      catch( const fc::exception& e )
      {
        receipt.status = "rejected";
        receipt.error = e.to_string();
      }
      catch( const std::exception& e )
      {
        receipt.status = "rejected";
        receipt.error = e.what();
      }
      if( receipt.status != "applied" )
        policy.record_command( receipt );
      save_voter_policy();
      fc::variant_object_builder event;
      event( "type", "voter_command" )( "time", fc::time_point::now() )( "transaction", transaction_id )
        ( "block_num", receipt.block_num )( "sender", receipt.sender )( "target", receipt.target )
        ( "action", receipt.action )( "list", receipt.list )( "status", receipt.status );
      if( !receipt.error.empty() )
        event( "error", receipt.error.substr( 0, 512 ) );
      write_route_event( event.get() );
      ilog( "VOTER_COMMAND transaction=${transaction} sender=${sender} target=${target} action=${action} "
        "list=${list} status=${status}", ( "transaction", transaction_id )( "sender", receipt.sender )
        ( "target", receipt.target )( "action", receipt.action )( "list", receipt.list )( "status", receipt.status ) );
    }
  }
}

void p2p_plugin_impl::process_downvote_job( const downvote_job& stored )
{
  auto job = stored;
  const auto now_wall = fc::time_point::now().time_since_epoch().count() / 1000000.0;
  if( !policy.has( "downvote", job.author ) )
  {
    job.status = "cancelled";
    job.error = "account_not_downvote_listed";
    job.updated_at = now_wall;
    policy.update_downvote( job );
    save_voter_policy();
    return;
  }

  fc::optional<downvote_result> calculation;
  hive::protocol::signed_transaction reference;
  chain.db().with_read_lock( [&]
  {
    const auto& gpo = chain.db().get_dynamic_global_properties();
    const int64_t now = gpo.get_head_block_time().sec_since_epoch();
    reference.set_reference_block( gpo.get_head_block_id() );
    reference.set_expiration( gpo.get_head_block_time() + fc::seconds( 65 ) );
    const auto comment = chain.db().find_comment( job.author, job.permlink );
    const auto* account = chain.db().find_account( job.voter );
    if( !comment || !account )
      return;
    const auto* cashout = chain.db().find_comment_cashout( *comment );
    if( !cashout )
      return;

    downvote_input input;
    input.net_rshares = cashout->get_net_rshares();
    input.cashout_time = cashout->get_cashout_time().sec_since_epoch();
    input.now = now;
    input.effective_vests = account->get_effective_vesting_shares().get_amount();
    input.voting_mana = account->voting_manabar.current_mana;
    input.downvote_mana = account->downvote_manabar.current_mana;
    input.voting_last_update = account->voting_manabar.last_update_time;
    input.downvote_last_update = account->downvote_manabar.last_update_time;
    input.downvote_pool_percent = gpo.get_downvote_pool_percent();
    input.vote_power_reserve_rate = gpo.get_vote_power_reserve_rate();
    input.voting_mana_regeneration_seconds = gpo.get_voting_mana_regeneration_seconds();
    const auto& vote_index = chain.db().get_index<chain::comment_vote_index, chain::by_comment_voter>();
    const auto own = vote_index.find( boost::make_tuple( comment->get_id(), account->get_id() ) );
    if( own != vote_index.end() )
    {
      if( own->get_vote_percent() < 0 )
      {
        job.status = "confirmed";
        job.updated_at = now_wall;
        return;
      }
      input.previous_rshares = own->get_rshares();
    }
    calculation = calculate_zeroing_downvote( input );
  } );

  if( job.status == "confirmed" )
  {
    policy.update_downvote( job );
    save_voter_policy();
    return;
  }
  if( !calculation.valid() )
  {
    job.status = "skipped";
    job.error = "post_not_found";
    job.updated_at = now_wall;
    policy.update_downvote( job );
    save_voter_policy();
    return;
  }
  if( !calculation->allowed )
  {
    const int64_t now = chain.db().head_block_time().sec_since_epoch();
    if( ( calculation->reason == "weight_cap" || calculation->reason == "insufficient_downvote_mana" ) &&
      calculation->cashout_time > now )
    {
      const int64_t delay = calculation->reason == "weight_cap" ? 300 : 60;
      job.status = "pending";
      job.next_attempt_at = std::min<int64_t>( calculation->cashout_time - 1, now + delay );
    }
    else
      job.status = "skipped";
    job.error = calculation->reason;
    job.updated_at = now_wall;
    policy.update_downvote( job );
    save_voter_policy();
    return;
  }

  job.weight = calculation->weight;
  job.target_rshares = std::to_string( calculation->target_rshares );
  job.error.clear();
  job.retryable = false;
  job.next_attempt_at = 0.0;
  auto prepared = prepare_vote( job.voter, job.author, job.permlink, job.weight, reference,
    string(), "downvote", expected_producers(), false );
  if( prepared.valid() )
  {
    prepared->allow_revote = job.attempts > 0;
    std::vector<prepared_vote> votes;
    votes.emplace_back( std::move( *prepared ) );
    const auto received_at = fc::time_point::now();
    broadcast_prepared_votes( votes, received_at );
    const auto prepared_at = fc::time_point::now();
    accept_root_votes( votes, received_at, prepared_at, prepared_at );
    job.attempts += 1;
    job.transaction_id = votes.front().transaction->get_transaction_id().str();
    if( votes.front().accepted )
    {
      job.status = "broadcast";
      job.broadcast_at = now_wall;
    }
    else
    {
      job.status = "error";
      job.error = "local_transaction_rejected";
      job.retryable = true;
      job.next_attempt_at = now_wall + std::min( 300, 1 << std::min( job.attempts, 8u ) );
    }
  }
  else
  {
    job.status = "error";
    job.error = "transaction_preparation_failed";
    job.retryable = true;
    job.next_attempt_at = now_wall + 30;
  }
  job.updated_at = now_wall;
  policy.update_downvote( job );
  save_voter_policy();
  fc::variant_object_builder event;
  event( "type", "downvote" )( "time", fc::time_point::now() )( "voter", job.voter )
    ( "author", job.author )( "permlink", job.permlink )( "weight", job.weight )
    ( "transaction", job.transaction_id )( "status", job.status )( "attempts", job.attempts );
  if( !job.error.empty() )
    event( "error", job.error );
  write_route_event( event.get() );
}

void p2p_plugin_impl::process_downvote_jobs()
{
  if( !voter_policy_enabled || !shutdown_helper.is_running() )
    return;
  try
  {
    const auto now = chain.db().head_block_time().sec_since_epoch();
    if( policy.requeue_stale_downvotes( voter_account,
      fc::time_point::now().time_since_epoch().count() / 1000000.0 ) )
      save_voter_policy();
    const auto due = policy.due_downvotes( voter_account, now );
    for( const auto& job : due )
      process_downvote_job( job );
    if( !due.empty() )
      refresh_mana_cache();
  }
  catch( const fc::exception& e )
  {
    elog( "Downvote worker failed: ${e}", ( "e", e.to_detail_string() ) );
  }
  catch( const std::exception& e )
  {
    elog( "Downvote worker failed: ${e}", ( "e", e.what() ) );
  }
  p2p_thread.schedule( [this] { process_downvote_jobs(); },
    fc::time_point::now() + fc::milliseconds( downvote_poll_ms ), "voter downvote jobs" );
}

void p2p_plugin_impl::handle_transaction(const std::shared_ptr<hive::chain::full_transaction_type>& full_transaction)
{
  if (shutdown_helper.is_running())
  {
    try
    {
      action_catcher ac( shutdown_helper, hive_p2p_handler_type::HIVE_P2P_TRANSACTION_HANDLER );

      const fc::time_point received_at = fc::time_point::now();
      auto prepared_votes = prepare_root_votes( full_transaction );
      const fc::time_point prepared_at = fc::time_point::now();
      broadcast_prepared_votes( prepared_votes, received_at );
      chain.accept_transaction(full_transaction, chain::chain_plugin::lock_type::fc);
      const fc::time_point root_accepted_at = fc::time_point::now();
      accept_root_votes( prepared_votes, received_at, prepared_at, root_accepted_at );
      notify_root_comment_transaction( full_transaction, received_at );

    } FC_CAPTURE_AND_RETHROW((full_transaction->get_transaction()))
  }
  else
  {
    ilog("Transaction ignored due to start p2p_plugin shutdown");
    FC_THROW("Preventing further processing of ignored transaction...");
  }
}

void p2p_plugin_impl::handle_message( const graphene::net::message& message_to_process )
{
  // not a transaction, not a block
  FC_THROW( "Invalid Message Type" );
}

std::vector<graphene::net::item_hash_t> p2p_plugin_impl::get_block_ids(const std::vector< graphene::net::item_hash_t >& blockchain_synopsis, uint32_t& remaining_item_count, uint32_t limit)
{ try {
  try
  {
    return chain.block_reader().get_block_ids(blockchain_synopsis, remaining_item_count, limit);
  }
  catch (const hive::chain::internal_peer_is_on_an_unreachable_fork&)
  {
    FC_THROW_EXCEPTION(graphene::net::peer_is_on_an_unreachable_fork, "Unable to provide a list of blocks starting at any of the blocks in peer's synopsis");
  }
} FC_CAPTURE_AND_RETHROW((blockchain_synopsis)(remaining_item_count)(limit)) }

std::shared_ptr<chain::full_block_type> p2p_plugin_impl::get_full_block(const block_id_type& id)
{ try {
  fc_dlog(fc::logger::get("chainlock"), "get_full_block will get forkdb read lock");
  return chain.block_reader().fetch_block_by_id(id);
} FC_CAPTURE_AND_RETHROW((id)) }

hive::protocol::chain_id_type p2p_plugin_impl::get_new_chain_id() const
{
  return chain.db().get_new_chain_id();
}

hive::protocol::chain_id_type p2p_plugin_impl::get_chain_id() const
{
  return chain.db().get_chain_id();
}

std::vector< graphene::net::item_hash_t > p2p_plugin_impl::get_blockchain_synopsis( const graphene::net::item_hash_t& reference_point, uint32_t number_of_blocks_after_reference_point )
{ try {
  try
  {
    return chain.block_reader().get_blockchain_synopsis(reference_point, number_of_blocks_after_reference_point);
  }
  catch (const hive::chain::internal_peer_is_on_an_unreachable_fork&)
  {
    // translate to the exception type the network layer's synopsis-construction path handles:
    // it disconnects the peer with a clear "you are on a fork I'm unable to switch to" reason
    // instead of letting a generic exception escape its handling
    FC_THROW_EXCEPTION(graphene::net::block_older_than_undo_history, "Unable to construct a blockchain synopsis for this peer; it is on a fork we cannot reconcile with");
  }
} FC_CAPTURE_AND_RETHROW((reference_point)(number_of_blocks_after_reference_point)) }

void p2p_plugin_impl::sync_status( uint32_t item_type, uint32_t item_count )
{
  // any status reports to GUI go here
}

void p2p_plugin_impl::connection_count_changed( uint32_t peer_count )
{
  // any status reports to GUI go here
  chain.connection_count_changed(peer_count);
}

uint32_t p2p_plugin_impl::get_block_number( const graphene::net::item_hash_t& block_id )
{ try {
  return block_header::num_from_id(block_id);
} FC_CAPTURE_AND_RETHROW( (block_id) ) }

fc::time_point_sec p2p_plugin_impl::get_block_time( const graphene::net::item_hash_t& block_id )
{
  try
  {
    std::shared_ptr<hive::chain::full_block_type> block = 
      chain.block_reader().fetch_block_by_id(block_id);
    return block ? block->get_block_header().timestamp : fc::time_point_sec::min();
  } FC_CAPTURE_AND_RETHROW((block_id))
}

graphene::net::item_hash_t p2p_plugin_impl::get_head_block_id() const
{ try {
  return chain.block_reader().head_block_id();
} FC_CAPTURE_AND_RETHROW() }

uint32_t p2p_plugin_impl::get_last_irreversible_block_num() const
{ try {
  return chain.db().get_last_irreversible_block_num();
} FC_CAPTURE_AND_RETHROW() }

// Runs on the p2p thread as a long-lived task while any seed string from the configuration is
// still unresolved.  Every HIVE_P2P_SEED_RESOLVE_RETRY_SECONDS it retries them; each one that
// resolves is handed to the node like a seed given at startup and dropped from the list.  A
// permanently dead seed costs one DNS lookup per interval (fc's resolver yields rather than
// blocking the thread).  The sleep is a cancellable fc::usleep, like the node's own loops, so
// plugin_pre_shutdown can cancel the task immediately rather than waiting out the interval.
void p2p_plugin_impl::retry_unresolved_seeds_loop()
{
  while( !unresolved_seeds.empty() && !theApp.is_interrupt_request() )
  {
    fc::usleep( fc::seconds(HIVE_P2P_SEED_RESOLVE_RETRY_SECONDS) );
    if( !node || theApp.is_interrupt_request() )
      return;

    for( auto iter = unresolved_seeds.begin(); iter != unresolved_seeds.end(); )
    {
      std::vector<fc::ip::endpoint> endpoints;
      try
      {
        endpoints = fc::resolve_string_to_ip_endpoints( *iter );
      }
      catch( const fc::canceled_exception& )
      {
        throw;
      }
      catch( const fc::exception& e )
      {
        dlog("seed node ${endpoint} still does not resolve: ${e}", ("endpoint", *iter)("e", e.to_detail_string()));
        ++iter;
        continue;
      }

      ilog("seed node ${endpoint} now resolves to ${count} address(es)", ("endpoint", *iter)("count", endpoints.size()));
      for( const auto& seed : endpoints )
      {
        try
        {
          ilog("P2P adding seed node ${s}", ("s", seed));
          seeds.push_back( seed );
          node->add_node( seed );
        }
        catch( graphene::net::already_connected_to_requested_peer& )
        {
          wlog( "Already connected to seed node ${s}", ("s", seed) );
        }
      }
      iter = unresolved_seeds.erase( iter );
    }
  }
}

uint32_t p2p_plugin_impl::estimate_last_known_fork_from_git_revision_timestamp(uint32_t) const
{
  return 0; // there are no forks in graphene
}

void p2p_plugin_impl::error_encountered( const string& message, const fc::oexception& error )
{
  // notify GUI or something cool
}

std::deque<block_id_type>::const_iterator p2p_plugin_impl::find_first_item_not_in_blockchain(const std::deque<block_id_type>& item_hashes_received)
{
  return chain.block_reader().find_first_item_not_in_blockchain(item_hashes_received);
}

void p2p_plugin_impl::request_precomputing_transaction_signatures_if_useful()
{
  if (force_validate)
    chain.get_thread_pool().set_p2p_force_validate();
  if (block_producer)
    chain.get_thread_pool().set_is_block_producer();
}

fc::time_point_sec p2p_plugin_impl::get_blockchain_now()
{ try {
  return fc::time_point::now();
} FC_CAPTURE_AND_RETHROW() }

bool p2p_plugin_impl::is_included_block(const block_id_type& block_id)
{ try {
  uint32_t block_num = block_header::num_from_id(block_id);
  try
  {
    block_id_type block_id_in_preferred_chain = 
      chain.block_reader().find_block_id_for_num(block_num);
    return block_id == block_id_in_preferred_chain;
  }
  catch (fc::key_not_found_exception&)
  {
    return false;
  }
} FC_CAPTURE_AND_RETHROW() }

////////////////////////////// End node_delegate Implementation //////////////////////////////

} // detail

p2p_plugin::p2p_plugin()
{
  set_pre_shutdown_order( p2p_order );
}

p2p_plugin::~p2p_plugin() {}

void p2p_plugin::set_program_options( bpo::options_description& cli, bpo::options_description& cfg)
{
  std::stringstream seed_ss;
  for( auto& s : default_seeds )
  {
    seed_ss << s << ' ';
  }

  cfg.add_options()
    ("p2p-endpoint", bpo::value<string>()->implicit_value("127.0.0.1:9876"), "The local IP address and port to listen for incoming connections.")
    ("p2p-max-connections", bpo::value<uint32_t>(), "Maxmimum number of incoming connections on P2P endpoint.")
    ("p2p-seed-node", bpo::value<vector<string>>()->composing()->default_value( default_seeds, seed_ss.str() ), "The IP address and port of a remote peer to sync with.")
    ("transaction-gossip-notifications", bpo::bool_switch()->default_value(false), "Notify root-comment transactions at p2p receipt. Default false.")
    ("p2p-parameters", bpo::value<string>(), ("P2P network parameters. (Default: " + fc::json::to_string(graphene::net::node_configuration()) + " )").c_str() )
    ("voter-account", bpo::value<string>(), "Account used by the internal root-post voter.")
    ("voter-private-key", bpo::value<string>(), "WIF posting private key used by the internal root-post voter.")
    ("voter-memo-private-key", bpo::value<string>(), "WIF memo private key used to decrypt voter transfer commands.")
    ("voter-command-sender", bpo::value<vector<string>>()->composing()->multitoken(), "Authorized voter command sender. Repeat for each sender.")
    ("voter-pvote-import", bpo::value<string>(), "Path to a blockhit-pvote-export-v1 JSON snapshot.")
    ("voter-state", bpo::value<string>(), "Durable Blockhit voter policy and downvote state.")
    ("voter-trail-enabled", bpo::bool_switch()->default_value(false), "Vote from imported trail accounts after the primary vote is included.")
    ("voter-min-trust-score", bpo::value<double>()->default_value( 20.0 ), "Minimum author trust score (0-100) required for internal root votes.")
    ("voter-downvote-poll-ms", bpo::value<uint32_t>()->default_value( 30000 ), "Delayed downvote worker interval in milliseconds.")
    ("voter-route-events", bpo::value<string>(), "JSONL event log used by the adaptive route controller and dashboard.")
    ("voter-route-fallback-ms", bpo::value<uint32_t>()->default_value( 0 ), "Delay before ordinary gossip follows a primary vote route.")
    ("voter-producer-api", bpo::value<vector<string>>()->composing()->multitoken(), "Direct producer API target: producer=http://host:port. Repeat for each producer.")
    ;
  cli.add_options()
    ("p2p-force-validate", bpo::bool_switch()->default_value(false), "Force validation of all transactions." )
    ;
}

void p2p_plugin::plugin_initialize(const boost::program_options::variables_map& options)
{
  my = std::make_unique<detail::p2p_plugin_impl>(get_app().get_plugin<plugins::chain::chain_plugin>(), get_app());

  if( options.count( "p2p-endpoint" ) )
    my->endpoint = fc::ip::endpoint::from_string( options.at( "p2p-endpoint" ).as< string >() );

  my->user_agent = "Hive Reference Implementation";

  if( options.count( "p2p-max-connections" ) )
    my->max_connections = options.at( "p2p-max-connections" ).as< uint32_t >();

  if (options.count("p2p-seed-node"))
  {
    vector<string> seeds;

    auto s = options.at("p2p-seed-node").as<vector<string>>();
    for (auto &arg : s)
    {
      vector<string> addresses;
      boost::split(addresses, arg, boost::is_any_of(" \t"));
      seeds.insert(seeds.end(), addresses.begin(), addresses.end());
    }

    for (const string &endpoint_string : seeds)
    {
      try
      {
        std::vector<fc::ip::endpoint> endpoints = fc::resolve_string_to_ip_endpoints(endpoint_string);
        my->seeds.insert(my->seeds.end(), endpoints.begin(), endpoints.end());
      }
      catch (const fc::exception &e)
      {
        // typically a DNS failure (no network yet, or a stale seed).  Keep the string and keep
        // trying after startup: a node started before its network was up used to stay peerless
        // forever, because this was the only place seeds were ever resolved
        wlog("caught exception ${e} while adding seed node ${endpoint}; will retry resolving it every ${secs} seconds once the P2P network is up",
             ("e", e.to_detail_string())("endpoint", endpoint_string)("secs", detail::HIVE_P2P_SEED_RESOLVE_RETRY_SECONDS));
        my->unresolved_seeds.push_back(endpoint_string);
      }
    }
  }

  my->force_validate = options.at( "p2p-force-validate" ).as< bool >();
  my->transaction_gossip_notifications = options.at( "transaction-gossip-notifications" ).as< bool >();

  FC_ASSERT( options.count( "voter-account" ) == options.count( "voter-private-key" ),
    "voter-account and voter-private-key must be configured together" );
  if( options.count( "voter-account" ) )
  {
    my->voter_account = options.at( "voter-account" ).as<string>();
    auto private_key = hive::protocol::private_key_type::wif_to_key(
      options.at( "voter-private-key" ).as<string>() );
    FC_ASSERT( private_key.valid(), "Unable to parse voter-private-key" );
    my->voter_private_key = *private_key;
    ilog( "Internal root-post voter enabled for ${voter}", ( "voter", my->voter_account ) );
  }
  if( options.count( "voter-memo-private-key" ) )
  {
    FC_ASSERT( my->voter_private_key.valid(), "voter-memo-private-key requires the internal voter" );
    auto memo_key = hive::protocol::private_key_type::wif_to_key(
      options.at( "voter-memo-private-key" ).as<string>() );
    FC_ASSERT( memo_key.valid(), "Unable to parse voter-memo-private-key" );
    my->voter_memo_private_key = *memo_key;
  }
  if( options.count( "voter-command-sender" ) )
    for( const auto& configured_senders : options.at( "voter-command-sender" ).as<vector<string>>() )
    {
      vector<string> senders;
      boost::split( senders, configured_senders, boost::is_any_of( ", \t" ) );
      for( const auto& sender : senders )
        if( !sender.empty() )
        {
          hive::protocol::validate_account_name( sender );
          my->command_senders.insert( sender );
        }
    }
  if( my->command_senders.empty() && my->voter_account.size() != 0 )
    my->command_senders.insert( my->voter_account );
  if( options.count( "voter-producer-api" ) )
  {
    FC_ASSERT( my->voter_private_key.valid(), "voter-producer-api requires the internal voter to be configured" );
    const auto targets = options.at( "voter-producer-api" ).as<vector<string>>();
    for( const auto& configured_target : targets )
    {
      const auto separator = configured_target.find( '=' );
      FC_ASSERT( separator != string::npos && separator > 0 && separator + 1 < configured_target.size(),
        "voter-producer-api must use producer=http://host:port" );
      my->producer_apis.add_target( configured_target.substr( 0, separator ),
        configured_target.substr( separator + 1 ) );
    }
    ilog( "Direct producer API broadcast enabled with ${count} target(s)", ( "count", targets.size() ) );
  }
  my->route_fallback_ms = options.at( "voter-route-fallback-ms" ).as<uint32_t>();
  if( options.count( "voter-route-events" ) )
  {
    my->route_events_path = options.at( "voter-route-events" ).as<string>();
    my->load_route_history();
  }
  my->downvote_poll_ms = options.at( "voter-downvote-poll-ms" ).as<uint32_t>();
  FC_ASSERT( my->downvote_poll_ms >= 1000, "voter-downvote-poll-ms must be at least 1000" );
  string pvote_import_path;
  if( options.count( "voter-pvote-import" ) )
    pvote_import_path = options.at( "voter-pvote-import" ).as<string>();
  if( options.count( "voter-state" ) )
    my->voter_state_path = options.at( "voter-state" ).as<string>();
  else if( !pvote_import_path.empty() && !my->route_events_path.empty() )
  {
    const auto separator = my->route_events_path.find_last_of( "/\\" );
    my->voter_state_path = separator == string::npos ? "voter-state.json" :
      my->route_events_path.substr( 0, separator + 1 ) + "voter-state.json";
  }
  if( !pvote_import_path.empty() || !my->voter_state_path.empty() )
  {
    FC_ASSERT( my->voter_private_key.valid(), "voter policy state requires the internal voter" );
    my->load_voter_policy( pvote_import_path );
  }
  my->vote_trail_enabled = options.at( "voter-trail-enabled" ).as<bool>();
  my->policy.min_trust_score = options.at( "voter-min-trust-score" ).as<double>();
  FC_ASSERT( !my->vote_trail_enabled || my->voter_policy_enabled,
    "voter-trail-enabled requires imported voter policy state" );

  my->request_precomputing_transaction_signatures_if_useful();

  if( options.count("p2p-parameters") )
  {
    fc::variant var = fc::json::from_string( options.at("p2p-parameters").as<string>(), fc::json::format_validation_mode::full, fc::json::strict_parser );
    my->config = var.get_object();
  }
  if( !my->producer_apis.empty() )
    my->producer_apis.warmup();
}

void p2p_plugin::plugin_startup()
{
//Everything was moved to `plugin_finalize_startup` to ensure that chain_plugin is fully started before p2p_plugin starts.
}

void p2p_plugin::plugin_finalize_startup()
{
  ilog("P2P plugin startup...");

  if( !my->chain.is_p2p_enabled() )
  {
    ilog("P2P plugin is not enabled...");
    return;
  }

  if( my->voter_policy_enabled )
    my->refresh_mana_cache();
  my->p2p_thread.async( [this]
  {
    my->node.reset(new graphene::net::node(my->user_agent, get_app(), my->chain.get_thread_pool()));
    my->node->load_configuration(get_app().data_dir() / "p2p");
    my->node->set_node_delegate( &(*my) );

    if( my->endpoint )
    {
      ilog("Configuring P2P to listen at ${ep}", ("ep", my->endpoint));
      my->node->listen_on_endpoint(*my->endpoint, true);
    }

    for( const auto& seed : my->seeds )
    {
      try
      {
        ilog("P2P adding seed node ${s}", ("s", seed));
        my->node->add_node(seed);
        //don't connect to seed nodes until we've started p2p network
        //my->node->connect_to_endpoint(seed);
      }
      catch( graphene::net::already_connected_to_requested_peer& )
      {
        wlog( "Already connected to seed node ${s}. Is it specified twice in config?", ("s", seed) );
      }
    }

    if( !my->unresolved_seeds.empty() )
    {
      ilog("${count} seed node(s) did not resolve during initialization, retrying every ${secs} seconds: ${seeds}",
           ("count", my->unresolved_seeds.size())("secs", detail::HIVE_P2P_SEED_RESOLVE_RETRY_SECONDS)("seeds", my->unresolved_seeds));
      my->retry_unresolved_seeds_task = fc::async( [this]() { my->retry_unresolved_seeds_loop(); }, "retry_unresolved_seeds" );
    }

    if( my->max_connections )
    {
      if( my->config.find( "maximum_number_of_connections" ) != my->config.end() )
        ilog( "Overriding advanded_node_parameters[ \"maximum_number_of_connections\" ] with ${cons}", ("cons", my->max_connections) );

      my->config.set( "maximum_number_of_connections", fc::variant( my->max_connections ) );
    }

    ilog("Setting parameters");
    my->node->set_advanced_node_parameters( my->config );

    ilog("Listening to P2P network");
    my->node->listen_to_p2p_network( [this](){ return get_app().is_interrupt_request(); } );
    if( get_app().is_interrupt_request() )
    {
      ilog("P2P plugin was manually closed. More details in p2p log.");
      return;
    }

    ilog("Connection to P2P network");
    my->node->connect_to_p2p_network();
    ilog("Connected to P2P network");

    block_id_type block_id;
    my->chain.db().with_read_lock( [&]()
    {
      block_id = my->chain.db().head_block_id();
    });
    my->node->sync_from(graphene::net::item_id(graphene::net::block_message_type, block_id), std::vector<uint32_t>());
    ilog("P2P node listening at ${ep}", ("ep", my->node->get_actual_listening_endpoint()));
    get_app().notify_webserver(
        "P2P",
        static_cast<fc::string>(my->node->get_actual_listening_endpoint().get_address()),
        my->node->get_actual_listening_endpoint().port()
    );
  }).wait();
  if( my->voter_policy_enabled )
    my->p2p_thread.async( [this] { my->process_downvote_jobs(); }, "start voter downvote jobs" );
  ilog( "P2P Plugin started" );
  get_app().notify_status("P2P started");
}

void p2p_plugin::plugin_pre_shutdown() {

  ilog("Shutting down P2P Plugin...");

  if( !my->chain.is_p2p_enabled() )
  {
    ilog("P2P plugin is not enabled...");
    return;
  }

  try
  {
    my->shutdown_helper.shutdown();
  }
  catch (const fc::exception& e)
  {
    // if shutdown fails, maybe because there are unprocessed blocks in the 
    // write queue and the write thread didn't finish processing them before
    // the timeout expired, swallow the exception and try to continue
    // shutting down the p2p plugin.  There's a small chance this will cause
    // a crash, but if we let the exception leak then we're guaranteed to 
    // exit uncleanly.
    elog("P2P shutdown timed out before all blocks/transactions were processed: ${e}", (e));
  }

  my->full_block_notification_thread.quit();
  my->producer_apis.quit();

  ilog("P2P Plugin: terminating p2p tasks");
  my->transaction_gossip_notification_thread.quit();
  if( my->retry_unresolved_seeds_task.valid() )
  {
    // cancel from the p2p thread, the way node_impl::close() cancels the node's own loops
    my->p2p_thread.async( [this]()
    {
      try
      {
        my->retry_unresolved_seeds_task.cancel_and_wait("p2p_plugin::plugin_pre_shutdown()");
      }
      catch (const fc::canceled_exception&)
      {
      }
      catch (const fc::exception& e)
      {
        wlog("Exception thrown while terminating retry_unresolved_seeds task, ignoring: ${e}", (e));
      }
    }, "cancel_retry_unresolved_seeds" ).wait();
  }
  if( my->node )
  {
    my->node->close();
    ilog("Waiting for p2p_thread quit");
    my->p2p_thread.quit();
    ilog("p2p_thread quit done");
    my->node.reset();
  }
  else
  {
    ilog("P2P node was not fully initialized, skipping close");
    my->p2p_thread.quit();
  }
}

void p2p_plugin::plugin_shutdown()
{
  //Nothing to do. Everything is closed/finished during `pre_shutdown` stage,
}

void p2p_plugin::broadcast_block(const std::shared_ptr<hive::chain::full_block_type>& full_block)
{
  if( !my->node )
    return;

  uint32_t block_num = full_block->get_block_num();
  size_t transaction_count = full_block->get_full_transactions().size();
  ulog("Broadcasting block #${block_num} with ${transaction_count} transactions", (block_num)(transaction_count));
  my->node->broadcast(full_block);
}

void p2p_plugin::broadcast_transaction(const std::shared_ptr<hive::chain::full_transaction_type>& full_transaction)
{
  if( !my->node )
    return;

  ulog("Broadcasting tx #${id}", ("id", full_transaction->get_transaction_id()));
  my->node->broadcast(full_transaction);
}

void p2p_plugin::set_block_production( bool producing_blocks )
{
  my->block_producer = producing_blocks;
  my->request_precomputing_transaction_signatures_if_useful();
}

fc::variant_object p2p_plugin::get_info()
{
  if( !my->node )
    return fc::variant_object();

  fc::mutable_variant_object result = my->node->network_get_info();
  result["connection_count"] = my->node->get_connection_count();
  return result;
}

void p2p_plugin::add_node(const fc::ip::endpoint& endpoint)
{
  if( !my->node )
    return;

  my->node->add_node(endpoint);
}

void p2p_plugin::set_allowed_peers(const std::vector<graphene::net::node_id_t>& allowed_peers)
{
  if( !my->node )
    return;

  my->node->set_allowed_peers(allowed_peers);
}

std::vector< api_peer_status > p2p_plugin::get_connected_peers()
{
  if( !my->node )
    return {};

  std::vector<graphene::net::peer_status> connected_peers = my->node->get_connected_peers();
  std::vector<api_peer_status> api_connected_peers;
  api_connected_peers.reserve( connected_peers.size() );
  for (const graphene::net::peer_status& peer : connected_peers)
    api_connected_peers.emplace_back(peer.version, peer.host, peer.info);
  return api_connected_peers;
}

} } } // namespace hive::plugins::p2p
