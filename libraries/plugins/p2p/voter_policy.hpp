#pragma once

#include <hive/protocol/config.hpp>
#include <hive/protocol/validation.hpp>

#include <fc/io/json.hpp>
#include <fc/variant_object.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace hive { namespace plugins { namespace p2p { namespace detail {

struct trust_record
{
  uint32_t matured_posts = 0;
  uint32_t big_posts = 0;
  double weighted_posts = 0.0;
  double prior_rate = 0.0;
  double trust_score = 0.0;
  int64_t updated_at = 0;
};

struct trail_account
{
  std::string account;
  int16_t weight = HIVE_100_PERCENT;
  bool enabled = true;
  double created_at = 0.0;
  double updated_at = 0.0;
};

struct downvote_job
{
  std::string voter;
  std::string author;
  std::string permlink;
  int64_t created_at = 0;
  int64_t due_at = 0;
  std::string status = "pending";
  std::string target_rshares;
  int16_t weight = 0;
  std::string transaction_id;
  std::string error;
  bool retryable = false;
  uint32_t attempts = 0;
  double next_attempt_at = 0.0;
  double broadcast_at = 0.0;
  int64_t confirmed_block_num = 0;
  double updated_at = 0.0;
};

struct command_receipt
{
  std::string account;
  int64_t history_sequence = -1;
  std::string transaction_id;
  int64_t block_num = 0;
  int64_t block_time = 0;
  std::string sender;
  std::string target;
  std::string action;
  std::string list;
  std::string status;
  std::string error;
  double created_at = 0.0;
};

struct payment_command
{
  std::string kind;
  std::string target;
  std::string action;
  std::string list;
  std::string note;
  std::string error;
};

struct root_vote_decision
{
  bool should_vote = false;
  bool schedule_downvote = false;
  int16_t weight = 0;
  int64_t mana_cost = 0;
  double trust_score = 0.0;
  double raw_trust_score = 0.0;
  std::string account_list;
  std::string reason;
};

inline payment_command parse_payment_command( const std::string& command )
{
  static const std::regex list_pattern( "^([a-z0-9.-]+) ([+-]) (bad-sheep|good-sheep|blacklist|downvote|og)$" );
  static const std::regex zero_pattern( "^([a-z0-9.-]+) zero(?: (\\{.*\\}))?$" );
  std::smatch match;
  payment_command result;
  if( std::regex_match( command, match, list_pattern ) )
  {
    result.kind = "list";
    result.target = match[1].str();
    result.action = match[2].str();
    result.list = match[3].str();
  }
  else if( std::regex_match( command, match, zero_pattern ) )
  {
    result.kind = "zero";
    result.target = match[1].str();
    if( match[2].matched )
    {
      try
      {
        const auto payload = fc::json::from_string( match[2].str(), fc::json::format_validation_mode::full,
          fc::json::strict_parser ).get_object();
        if( !payload.contains( "note" ) || !payload["note"].is_string() )
        {
          result.error = "invalid_zero_note";
          return result;
        }
        result.note = payload["note"].as_string();
        result.note.erase( std::remove_if( result.note.begin(), result.note.end(), []( char c )
        {
          return c == '<' || c == '>' || c == '\0' || ( static_cast<unsigned char>( c ) < 32 ) || c == 127;
        } ), result.note.end() );
        result.note = std::regex_replace( result.note, std::regex( "\\s+" ), " " );
        const auto first = result.note.find_first_not_of( ' ' );
        const auto last = result.note.find_last_not_of( ' ' );
        result.note = first == std::string::npos ? std::string() : result.note.substr( first, last - first + 1 );
      }
      catch( ... )
      {
        result.error = "invalid_zero_note";
        return result;
      }
    }
    if( result.note.size() > 280 )
      result.error = "zero_note_too_long";
  }
  return result;
}

class voter_policy
{
public:
  static constexpr int64_t downvote_delay_seconds = 432000;
  static constexpr int64_t dust_rshares = 50000;
  static constexpr double unseen_trust_score = 1.0;
  static constexpr double mana_min_percent = 70.0;
  static constexpr double mana_target_percent = 85.0;
  static constexpr double mana_max_boost = 6.0;
  static constexpr int16_t max_vote_weight = HIVE_100_PERCENT;

  double min_trust_score = 20.0;

  root_vote_decision root_vote( const std::string& voter, const std::string& author,
    int64_t current_mana, int64_t max_mana, uint32_t reserve_rate = 5,
    uint32_t regeneration_seconds = 576000 ) const
  {
    root_vote_decision decision;
    const auto stats = trust.find( author );
    if( stats != trust.end() && stats->second.matured_posts >= 5 )
      decision.raw_trust_score = std::max( unseen_trust_score, stats->second.trust_score );
    else
      decision.raw_trust_score = unseen_trust_score;
    decision.trust_score = decision.raw_trust_score;

    if( voter == author )
    {
      decision.reason = "self_vote";
      return decision;
    }
    if( has( "blacklist", author ) )
    {
      decision.account_list = "blacklist";
      decision.reason = "blacklisted";
      return decision;
    }
    if( has( "downvote", author ) )
    {
      decision.account_list = "downvote";
      decision.schedule_downvote = true;
      decision.reason = "downvote_scheduled";
      return decision;
    }
    if( has( "bad-sheep", author ) )
      decision.account_list = "bad-sheep";
    else if( has( "og", author ) )
    {
      decision.account_list = "og";
      decision.trust_score = 100.0;
    }
    else if( has( "good-sheep", author ) )
    {
      decision.account_list = "good-sheep";
      decision.trust_score = std::min( 100.0, decision.trust_score + 10.0 );
    }

    if( decision.trust_score < min_trust_score )
    {
      decision.reason = "trust_below_minimum";
      return decision;
    }

    if( max_mana <= 0 || current_mana < 0 )
    {
      decision.reason = "no_mana";
      return decision;
    }
    const double mana_percent = static_cast<double>( current_mana ) * 100.0 / max_mana;
    const double multiplier = mana_multiplier( mana_percent );
    int64_t requested = 50;
    if( decision.account_list != "bad-sheep" )
    {
      const auto base = std::max( 1L, std::lround( max_vote_weight * decision.trust_score / 100.0 ) );
      requested = std::clamp<int64_t>( std::lround( base * multiplier ), 0, max_vote_weight );
    }
    if( requested < 1 )
    {
      decision.reason = "curve_weight_below_minimum";
      return decision;
    }

    if( reserve_rate == 0 || regeneration_seconds == 0 )
    {
      decision.reason = "invalid_vote_power_parameters";
      return decision;
    }
    const __int128 denominator = static_cast<__int128>( reserve_rate ) * regeneration_seconds;
    const int64_t available = current_mana - static_cast<int64_t>( max_mana * mana_min_percent / 100.0 );
    if( available <= 0 )
    {
      decision.reason = "mana_floor";
      return decision;
    }
    requested = std::min<int64_t>( requested,
      static_cast<__int128>( available ) * HIVE_100_PERCENT * denominator / ( static_cast<__int128>( max_mana ) * 86400 ) );
    const int64_t minimum = std::max<int64_t>( 1,
      static_cast<int64_t>( ( static_cast<__int128>( dust_rshares + 1 ) * HIVE_100_PERCENT * denominator +
        static_cast<__int128>( max_mana ) * 86400 - 1 ) / ( static_cast<__int128>( max_mana ) * 86400 ) ) );
    if( requested < minimum )
    {
      decision.reason = "dust_vote";
      return decision;
    }
    const int64_t cost = vote_cost( max_mana, requested, reserve_rate, regeneration_seconds );
    if( cost <= dust_rshares )
    {
      decision.reason = "dust_vote";
      return decision;
    }
    decision.should_vote = true;
    decision.weight = static_cast<int16_t>( requested );
    decision.mana_cost = cost;
    decision.reason = "vote";
    return decision;
  }

  bool has( const std::string& list, const std::string& account ) const
  {
    const auto selected = account_lists.find( list );
    return selected != account_lists.end() && selected->second.count( account ) != 0;
  }

  std::vector<trail_account> active_trail_accounts() const
  {
    std::vector<trail_account> result;
    for( const auto& entry : trail_accounts )
      if( entry.second.enabled )
        result.push_back( entry.second );
    return result;
  }

  std::vector<downvote_job> due_downvotes( const std::string& voter, int64_t now ) const
  {
    std::vector<downvote_job> result;
    for( const auto& entry : downvote_jobs )
    {
      const auto& job = entry.second;
      const bool active = job.status == "pending" || ( job.status == "error" && job.retryable );
      if( job.voter == voter && active && job.due_at <= now &&
        ( job.next_attempt_at <= 0.0 || job.next_attempt_at <= now ) )
        result.push_back( job );
    }
    std::sort( result.begin(), result.end(), []( const downvote_job& left, const downvote_job& right )
    {
      return std::tie( left.due_at, left.author, left.permlink ) <
        std::tie( right.due_at, right.author, right.permlink );
    } );
    if( result.size() > 5 )
      result.resize( 5 );
    return result;
  }

  void schedule_downvote( const std::string& voter, const std::string& author,
    const std::string& permlink, int64_t created_at, double now )
  {
    auto& job = downvote_jobs[downvote_key( voter, author, permlink )];
    if( !job.voter.empty() && job.status != "cancelled" )
      return;
    job.voter = voter;
    job.author = author;
    job.permlink = permlink;
    job.created_at = created_at;
    job.due_at = created_at + downvote_delay_seconds;
    job.status = "pending";
    job.error.clear();
    job.retryable = false;
    job.next_attempt_at = 0.0;
    job.updated_at = now;
  }

  bool requeue_stale_downvotes( const std::string& voter, double now )
  {
    bool changed = false;
    for( auto& entry : downvote_jobs )
    {
      auto& job = entry.second;
      if( job.voter != voter || job.status != "broadcast" || job.broadcast_at <= 0.0 ||
        job.broadcast_at + 90.0 > now )
        continue;
      job.retryable = job.attempts < 3;
      job.status = job.retryable ? "pending" : "error";
      job.error = "downvote_not_confirmed";
      job.next_attempt_at = job.retryable ? now + 1.0 : 0.0;
      job.updated_at = now;
      changed = true;
    }
    return changed;
  }

  fc::optional<downvote_job> get_downvote( const std::string& voter, const std::string& author,
    const std::string& permlink ) const
  {
    const auto found = downvote_jobs.find( downvote_key( voter, author, permlink ) );
    if( found == downvote_jobs.end() )
      return {};
    return found->second;
  }

  void update_downvote( const downvote_job& job )
  {
    downvote_jobs[downvote_key( job.voter, job.author, job.permlink )] = job;
  }

  bool confirm_downvote( const std::string& voter, const std::string& author,
    const std::string& permlink, int64_t block_num, const std::string& transaction_id, double now )
  {
    const auto found = downvote_jobs.find( downvote_key( voter, author, permlink ) );
    if( found == downvote_jobs.end() )
      return false;
    const auto& status = found->second.status;
    if( status != "pending" && status != "error" && status != "broadcast" )
      return false;
    auto& job = found->second;
    job.status = "confirmed";
    job.error.clear();
    job.retryable = false;
    job.next_attempt_at = 0.0;
    job.confirmed_block_num = block_num;
    if( !transaction_id.empty() )
      job.transaction_id = transaction_id;
    job.updated_at = now;
    return true;
  }

  void remap_primary_voter( const std::string& previous, const std::string& current )
  {
    if( previous == current )
      return;
    std::map<std::string, downvote_job> remapped_jobs;
    for( auto& entry : downvote_jobs )
    {
      auto job = std::move( entry.second );
      if( job.voter == previous )
        job.voter = current;
      remapped_jobs[downvote_key( job.voter, job.author, job.permlink )] = std::move( job );
    }
    downvote_jobs = std::move( remapped_jobs );

    std::map<std::string, command_receipt> remapped_receipts;
    command_receipt_keys.clear();
    for( auto& entry : receipts )
    {
      auto receipt = std::move( entry.second );
      if( receipt.account == previous )
        receipt.account = current;
      const auto key = receipt.account + ":" + std::to_string( receipt.history_sequence ) + ":" + receipt.transaction_id;
      if( receipt.history_sequence >= 0 )
        command_receipt_keys.insert( receipt.account + ":" + std::to_string( receipt.history_sequence ) );
      remapped_receipts[key] = std::move( receipt );
    }
    receipts = std::move( remapped_receipts );
    const auto cursor = sync_state.find( "list_command_cursor_" + previous );
    if( cursor != sync_state.end() )
    {
      sync_state["list_command_cursor_" + current] = cursor->second;
      sync_state.erase( cursor );
    }
  }

  bool command_processed( const std::string& transaction_id ) const
  {
    return !transaction_id.empty() && command_transactions.count( transaction_id ) != 0;
  }

  void record_command( command_receipt receipt )
  {
    const std::string key = receipt.account + ":" + std::to_string( receipt.history_sequence ) + ":" + receipt.transaction_id;
    if( receipt.history_sequence >= 0 )
      command_receipt_keys.insert( receipt.account + ":" + std::to_string( receipt.history_sequence ) );
    if( !receipt.transaction_id.empty() )
      command_transactions.insert( receipt.transaction_id );
    receipts[key] = std::move( receipt );
  }

  bool apply_list_command( const payment_command& command, command_receipt receipt )
  {
    if( command.kind != "list" || command_processed( receipt.transaction_id ) )
      return false;
    const std::string receipt_key = receipt.account + ":" + std::to_string( receipt.history_sequence );
    if( receipt.history_sequence >= 0 && command_receipt_keys.count( receipt_key ) )
      return false;

    auto& accounts = account_lists[command.list];
    if( command.action == "+" )
      accounts.insert( command.target );
    else
      accounts.erase( command.target );
    if( command.list == "downvote" )
    {
      for( auto& entry : downvote_jobs )
      {
        auto& job = entry.second;
        if( job.author != command.target )
          continue;
        if( command.action == "-" && ( job.status == "pending" || job.status == "error" ) )
        {
          job.status = "cancelled";
          job.retryable = false;
          job.next_attempt_at = 0.0;
          job.error = "Account removed from downvote list";
          job.updated_at = receipt.created_at;
        }
        else if( command.action == "+" && job.status == "cancelled" )
        {
          job.status = "pending";
          job.error.clear();
          job.updated_at = receipt.created_at;
        }
      }
    }
    receipt.status = "applied";
    const auto account = receipt.account;
    const auto history_sequence = receipt.history_sequence;
    record_command( std::move( receipt ) );
    if( history_sequence >= 0 )
      sync_state["list_command_cursor_" + account] = std::to_string( history_sequence );
    return true;
  }

  void import_pvote( const fc::variant_object& data )
  {
    FC_ASSERT( data["format"].as_string() == "blockhit-pvote-export-v1", "Unsupported pvote export format" );
    for( const auto& value : data["account_lists"].get_array() )
    {
      const auto row = value.get_object();
      const auto account = row["account"].as_string();
      hive::protocol::validate_account_name( account );
      const auto list = row["list"].as_string();
      FC_ASSERT( supported_list( list ), "Unsupported pvote account list: ${list}", ( "list", list ) );
      account_lists[list].insert( account );
    }
    for( const auto& value : data["author_stats"].get_array() )
    {
      const auto row = value.get_object();
      trust_record record;
      record.matured_posts = row["matured_posts"].as_uint64();
      record.big_posts = row["big_posts"].as_uint64();
      record.weighted_posts = row["weighted_posts"].as_double();
      record.prior_rate = row["prior_rate"].as_double();
      record.trust_score = row["trust_score"].as_double();
      record.updated_at = row["updated_at"].as_int64();
      trust[row["author"].as_string()] = record;
    }
    for( const auto& value : data["vote_trail_accounts"].get_array() )
    {
      const auto row = value.get_object();
      trail_account account;
      account.account = row["account"].as_string();
      hive::protocol::validate_account_name( account.account );
      account.weight = checked_weight( row["weight"].as_int64(), true );
      account.enabled = row["enabled"].as_int64() != 0;
      account.created_at = row["created_at"].as_double();
      account.updated_at = row["updated_at"].as_double();
      trail_accounts[account.account] = account;
    }
    for( const auto& value : data["downvote_jobs"].get_array() )
    {
      const auto job = import_downvote( value.get_object() );
      downvote_jobs[downvote_key( job.voter, job.author, job.permlink )] = job;
    }
    for( const auto& value : data["list_command_receipts"].get_array() )
    {
      const auto row = value.get_object();
      command_receipt receipt;
      receipt.account = row["account"].as_string();
      receipt.history_sequence = row["history_sequence"].as_int64();
      receipt.transaction_id = optional_string( row, "transaction_id" );
      receipt.block_num = optional_int( row, "block_num" );
      receipt.block_time = optional_int( row, "block_time" );
      receipt.sender = optional_string( row, "sender" );
      receipt.target = optional_string( row, "target" );
      receipt.action = optional_string( row, "action" );
      receipt.list = optional_string( row, "list" );
      receipt.status = row["status"].as_string();
      receipt.error = optional_string( row, "error" );
      receipt.created_at = row["created_at"].as_double();
      const auto key = receipt.account + ":" + std::to_string( receipt.history_sequence );
      command_receipt_keys.insert( key );
      receipts[key] = receipt;
      if( !receipt.transaction_id.empty() )
        command_transactions.insert( receipt.transaction_id );
    }
    for( const auto& value : data["moderation_actions"].get_array() )
      moderation_actions.push_back( value.get_object() );
    for( const auto& value : data["sync_state"].get_array() )
    {
      const auto row = value.get_object();
      sync_state[row["key"].as_string()] = row["value"].as_string();
    }
  }

  fc::variant_object export_state() const
  {
    fc::mutable_variant_object data;
    data( "format", "blockhit-voter-state-v1" );
    fc::variants lists;
    for( const auto& list : account_lists )
      for( const auto& account : list.second )
      {
        fc::mutable_variant_object row;
        row( "account", account )( "list", list.first )( "source", "blockhit" )( "updated_at", 0.0 );
        lists.emplace_back( fc::variant_object( row ) );
      }
    data( "account_lists", lists );
    fc::variants trust_rows;
    for( const auto& entry : trust )
    {
      fc::mutable_variant_object row;
      row( "author", entry.first )( "matured_posts", entry.second.matured_posts )
        ( "big_posts", entry.second.big_posts )( "weighted_posts", entry.second.weighted_posts )
        ( "prior_rate", entry.second.prior_rate )( "trust_score", entry.second.trust_score )
        ( "updated_at", entry.second.updated_at );
      trust_rows.emplace_back( fc::variant_object( row ) );
    }
    data( "author_stats", trust_rows );
    fc::variants trails;
    for( const auto& entry : trail_accounts )
    {
      fc::mutable_variant_object row;
      row( "account", entry.first )( "weight", entry.second.weight )( "enabled", entry.second.enabled ? 1 : 0 )
        ( "created_at", entry.second.created_at )( "updated_at", entry.second.updated_at );
      trails.emplace_back( fc::variant_object( row ) );
    }
    data( "vote_trail_accounts", trails );
    fc::variants jobs;
    for( const auto& entry : downvote_jobs )
      jobs.emplace_back( export_downvote( entry.second ) );
    data( "downvote_jobs", jobs );
    fc::variants commands;
    for( const auto& entry : receipts )
      commands.emplace_back( export_receipt( entry.second ) );
    data( "list_command_receipts", commands );
    data( "moderation_actions", moderation_actions );
    fc::variants sync;
    for( const auto& entry : sync_state )
    {
      fc::mutable_variant_object row;
      row( "key", entry.first )( "value", entry.second );
      sync.emplace_back( fc::variant_object( row ) );
    }
    data( "sync_state", sync );
    return fc::variant_object( data );
  }

  void restore_state( const fc::variant_object& data )
  {
    FC_ASSERT( data["format"].as_string() == "blockhit-voter-state-v1", "Unsupported Blockhit voter state" );
    fc::mutable_variant_object copy( data );
    copy.set( "format", "blockhit-pvote-export-v1" );
    import_pvote( fc::variant_object( copy ) );
  }

  size_t account_count( const std::string& list ) const
  {
    const auto found = account_lists.find( list );
    return found == account_lists.end() ? 0 : found->second.size();
  }

  size_t downvote_count() const { return downvote_jobs.size(); }
  size_t trust_count() const { return trust.size(); }
  size_t trail_count() const { return trail_accounts.size(); }
  size_t command_count() const { return receipts.size(); }

private:
  static bool supported_list( const std::string& list )
  {
    static const std::set<std::string> supported = { "bad-sheep", "good-sheep", "blacklist", "downvote", "og" };
    return supported.count( list ) != 0;
  }

  static int16_t checked_weight( int64_t weight, bool positive = false )
  {
    FC_ASSERT( weight >= ( positive ? 1 : -HIVE_100_PERCENT ) && weight <= HIVE_100_PERCENT,
      "Vote weight is outside the supported range" );
    return static_cast<int16_t>( weight );
  }

  static std::string downvote_key( const std::string& voter, const std::string& author,
    const std::string& permlink )
  {
    return voter + '\n' + author + '\n' + permlink;
  }

  static std::string optional_string( const fc::variant_object& row, const char* key )
  {
    const auto found = row.find( key );
    return found == row.end() || found->value().is_null() ? std::string() : found->value().as_string();
  }

  static int64_t optional_int( const fc::variant_object& row, const char* key )
  {
    const auto found = row.find( key );
    return found == row.end() || found->value().is_null() ? 0 : found->value().as_int64();
  }

  static double optional_double( const fc::variant_object& row, const char* key )
  {
    const auto found = row.find( key );
    return found == row.end() || found->value().is_null() ? 0.0 : found->value().as_double();
  }

  static downvote_job import_downvote( const fc::variant_object& row )
  {
    downvote_job job;
    job.voter = row["voter"].as_string();
    job.author = row["author"].as_string();
    job.permlink = row["permlink"].as_string();
    job.created_at = row["created_at"].as_int64();
    job.due_at = row["due_at"].as_int64();
    job.status = row["status"].as_string();
    job.target_rshares = optional_string( row, "target_rshares" );
    job.weight = static_cast<int16_t>( optional_int( row, "weight" ) );
    job.transaction_id = optional_string( row, "transaction_id" );
    job.error = optional_string( row, "error" );
    job.retryable = optional_int( row, "retryable" ) != 0;
    job.attempts = optional_int( row, "attempts" );
    job.next_attempt_at = optional_double( row, "next_attempt_at" );
    job.broadcast_at = optional_double( row, "broadcast_at" );
    job.confirmed_block_num = optional_int( row, "confirmed_block_num" );
    job.updated_at = row["updated_at"].as_double();
    return job;
  }

  static fc::variant_object export_downvote( const downvote_job& job )
  {
    fc::mutable_variant_object row;
    row( "voter", job.voter )( "author", job.author )( "permlink", job.permlink )
      ( "created_at", job.created_at )( "due_at", job.due_at )( "status", job.status );
    if( !job.target_rshares.empty() ) row( "target_rshares", job.target_rshares ); else row( "target_rshares", fc::variant() );
    if( job.weight ) row( "weight", job.weight ); else row( "weight", fc::variant() );
    if( !job.transaction_id.empty() ) row( "transaction_id", job.transaction_id ); else row( "transaction_id", fc::variant() );
    if( !job.error.empty() ) row( "error", job.error ); else row( "error", fc::variant() );
    row( "retryable", job.retryable ? 1 : 0 )( "attempts", job.attempts );
    if( job.next_attempt_at > 0.0 ) row( "next_attempt_at", job.next_attempt_at ); else row( "next_attempt_at", fc::variant() );
    if( job.broadcast_at > 0.0 ) row( "broadcast_at", job.broadcast_at ); else row( "broadcast_at", fc::variant() );
    if( job.confirmed_block_num ) row( "confirmed_block_num", job.confirmed_block_num ); else row( "confirmed_block_num", fc::variant() );
    row( "updated_at", job.updated_at );
    return fc::variant_object( row );
  }

  static fc::variant_object export_receipt( const command_receipt& receipt )
  {
    fc::mutable_variant_object row;
    row( "account", receipt.account )( "history_sequence", receipt.history_sequence )
      ( "sender", receipt.sender )( "target", receipt.target )( "action", receipt.action )
      ( "list", receipt.list )( "status", receipt.status )( "created_at", receipt.created_at );
    if( !receipt.transaction_id.empty() ) row( "transaction_id", receipt.transaction_id ); else row( "transaction_id", fc::variant() );
    if( receipt.block_num ) row( "block_num", receipt.block_num ); else row( "block_num", fc::variant() );
    if( receipt.block_time ) row( "block_time", receipt.block_time ); else row( "block_time", fc::variant() );
    if( !receipt.error.empty() ) row( "error", receipt.error ); else row( "error", fc::variant() );
    return fc::variant_object( row );
  }

  static int64_t vote_cost( int64_t max_mana, int64_t weight, uint32_t reserve_rate, uint32_t regeneration_seconds )
  {
    const __int128 numerator = static_cast<__int128>( max_mana ) * weight * 86400;
    const __int128 denominator = static_cast<__int128>( HIVE_100_PERCENT ) * reserve_rate * regeneration_seconds;
    return static_cast<int64_t>( ( numerator + denominator - 1 ) / denominator );
  }

  static double mana_multiplier( double mana_percent )
  {
    if( mana_percent <= mana_min_percent )
      return 0.0;
    if( mana_percent < mana_target_percent )
    {
      const double ratio = ( mana_percent - mana_min_percent ) / ( mana_target_percent - mana_min_percent );
      return ratio * ratio;
    }
    const double above = std::min( 1.0, ( mana_percent - mana_target_percent ) / ( 100.0 - mana_target_percent ) );
    const double multiplier = 1.0 + ( mana_max_boost - 1.0 ) * above;
    return mana_percent > 99.0 ? multiplier * 2.0 : multiplier;
  }

  std::map<std::string, std::set<std::string>> account_lists;
  std::map<std::string, trust_record> trust;
  std::map<std::string, trail_account> trail_accounts;
  std::map<std::string, downvote_job> downvote_jobs;
  std::map<std::string, command_receipt> receipts;
  std::set<std::string> command_receipt_keys;
  std::set<std::string> command_transactions;
  std::map<std::string, std::string> sync_state;
  fc::variants moderation_actions;
};

} } } }
