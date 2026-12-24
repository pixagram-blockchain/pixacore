#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace hive { namespace plugins { namespace p2p { namespace detail {

constexpr size_t ROUTE_HISTORY_LIMIT = 5000;
constexpr size_t ROUTE_DECISION_LIMIT = 100;
constexpr double GLOBAL_ROUTE_PRIOR_STRENGTH = 10.0;
constexpr double PRODUCER_ROUTE_PRIOR_STRENGTH = 5.0;

struct route_stats
{
  std::deque<bool> history;
  std::deque<bool> recent_history;
  uint32_t wins = 0;
  uint32_t recent_wins = 0;

  void add( bool win )
  {
    if( history.size() == ROUTE_HISTORY_LIMIT )
    {
      if( history.front() )
        --wins;
      history.pop_front();
    }
    history.push_back( win );
    if( win )
      ++wins;

    if( recent_history.size() == ROUTE_DECISION_LIMIT )
    {
      if( recent_history.front() )
        --recent_wins;
      recent_history.pop_front();
    }
    recent_history.push_back( win );
    if( win )
      ++recent_wins;
  }

  size_t samples() const { return history.size(); }
  double win_rate() const { return history.empty() ? 0.0 : static_cast<double>( wins ) / history.size(); }
  size_t decision_samples() const { return recent_history.size(); }
  double confidence() const
  {
    return static_cast<double>( decision_samples() ) / ( decision_samples() + GLOBAL_ROUTE_PRIOR_STRENGTH );
  }
  double decision_win_rate() const
  {
    return recent_history.empty() ? 0.0 : static_cast<double>( recent_wins ) / recent_history.size();
  }
  bool hard_locked() const { return decision_samples() >= 20 && decision_win_rate() >= 0.90; }
  bool soft_locked() const { return decision_samples() >= 20 && decision_win_rate() > 0.60 && !hard_locked(); }
};

struct route_decision
{
  std::string route;
  std::string state = "learning";
  bool exploration = false;
  double score = 0.0;
};

class route_controller
{
public:
  route_decision choose( const std::vector<std::string>& candidates, const std::string& producer,
    const std::vector<std::string>& producer_targets = {} )
  {
    route_decision decision;
    if( candidates.empty() )
      return decision;

    const uint64_t selection_count = ++producer_selection_counts[producer];
    const route_stats* hard_route = nullptr;
    const route_stats* soft_route = nullptr;
    std::string hard_candidate;
    std::string soft_candidate;
    double hard_score = -1.0;
    double soft_score = -1.0;

    for( const auto& candidate : candidates )
    {
      const auto route = producer_routes.find( producer_route_key( producer, candidate ) );
      if( route == producer_routes.end() || route->second.decision_samples() < 20 )
        continue;
      const double score = score_for( candidate, producer );
      if( route->second.hard_locked() && score > hard_score )
      {
        hard_route = &route->second;
        hard_candidate = candidate;
        hard_score = score;
      }
      if( route->second.soft_locked() && score > soft_score )
      {
        soft_route = &route->second;
        soft_candidate = candidate;
        soft_score = score;
      }
    }

    if( hard_route )
    {
      decision.route = hard_candidate;
      decision.state = "hard_locked";
      decision.score = hard_score;
      return decision;
    }

    const bool exploration_due = selection_count % 10 == 0;
    if( soft_route && exploration_due )
    {
      decision.route = exploration_candidate( candidates, producer, soft_candidate );
      decision.state = "soft_locked";
      decision.exploration = decision.route != soft_candidate;
      decision.score = score_for( decision.route, producer );
      return decision;
    }

    const auto retry = producer_retries.find( producer );
    if( retry != producer_retries.end() &&
      std::find( candidates.begin(), candidates.end(), retry->second ) != candidates.end() )
    {
      decision.route = retry->second;
      decision.state = soft_route ? "soft_locked" : "retry_winner";
      decision.score = score_for( decision.route, producer );
      producer_retries.erase( retry );
      return decision;
    }

    if( soft_route )
    {
      decision.route = soft_candidate;
      decision.state = "soft_locked";
      decision.score = soft_score;
      return decision;
    }

    for( const auto& target : producer_targets )
    {
      if( target == producer )
        continue;
      const auto retry = producer_retries.find( target );
      if( retry != producer_retries.end() &&
        std::find( candidates.begin(), candidates.end(), retry->second ) != candidates.end() )
      {
        decision.route = retry->second;
        decision.state = "retry_winner_backup";
        decision.score = score_for( decision.route, target );
        producer_retries.erase( retry );
        return decision;
      }
    }

    if( selection_count % 2 == 0 )
    {
      decision.route = exploration_candidate( candidates, producer, std::string() );
      decision.exploration = true;
    }
    else
      decision.route = best_candidate( candidates, producer );
    decision.score = score_for( decision.route, producer );
    return decision;
  }

  void record( const std::string& route, const std::string& producer, bool win )
  {
    if( route.empty() || producer.empty() )
      return;

    routes[route].add( win );
    overall.add( win );
    producer_routes[producer_route_key( producer, route )].add( win );
    if( win )
      producer_retries[producer] = route;
    else
    {
      const auto retry = producer_retries.find( producer );
      if( retry != producer_retries.end() && retry->second == route )
        producer_retries.erase( retry );
    }
  }

  const route_stats* find_route( const std::string& route ) const
  {
    const auto iter = routes.find( route );
    return iter == routes.end() ? nullptr : &iter->second;
  }

private:
  static std::string producer_route_key( const std::string& producer, const std::string& route )
  {
    return producer + '\n' + route;
  }

  double overall_win_rate() const
  {
    return static_cast<double>( overall.recent_wins + 1 ) / ( overall.decision_samples() + 2 );
  }

  double global_score_for( const std::string& route ) const
  {
    const auto global = routes.find( route );
    if( global == routes.end() )
      return overall_win_rate();
    return ( global->second.recent_wins + GLOBAL_ROUTE_PRIOR_STRENGTH * overall_win_rate() ) /
      ( global->second.decision_samples() + GLOBAL_ROUTE_PRIOR_STRENGTH );
  }

  double score_for( const std::string& route, const std::string& producer ) const
  {
    const double global_score = global_score_for( route );
    const auto specific = producer_routes.find( producer_route_key( producer, route ) );
    if( specific == producer_routes.end() )
      return global_score;
    return ( specific->second.recent_wins + PRODUCER_ROUTE_PRIOR_STRENGTH * global_score ) /
      ( specific->second.decision_samples() + PRODUCER_ROUTE_PRIOR_STRENGTH );
  }

  std::string best_candidate( const std::vector<std::string>& candidates, const std::string& producer ) const
  {
    std::string best = candidates.front();
    double best_score = -1.0;
    for( const auto& candidate : candidates )
    {
      const double score = score_for( candidate, producer );
      if( score > best_score )
      {
        best = candidate;
        best_score = score;
      }
    }
    return best;
  }

  std::string exploration_candidate( const std::vector<std::string>& candidates, const std::string& producer,
    const std::string& excluded )
  {
    size_t fewest_samples = static_cast<size_t>( -1 );
    size_t fewest_global_samples = static_cast<size_t>( -1 );
    std::vector<std::string> eligible;
    for( const auto& candidate : candidates )
    {
      if( candidate == excluded )
        continue;

      const auto specific = producer_routes.find( producer_route_key( producer, candidate ) );
      const size_t samples = specific == producer_routes.end() ? 0 : specific->second.decision_samples();
      const auto global = routes.find( candidate );
      const size_t global_samples = global == routes.end() ? 0 : global->second.decision_samples();
      if( samples < fewest_samples ||
        ( samples == fewest_samples && global_samples < fewest_global_samples ) )
      {
        fewest_samples = samples;
        fewest_global_samples = global_samples;
        eligible.clear();
      }
      if( samples == fewest_samples && global_samples == fewest_global_samples )
        eligible.push_back( candidate );
    }
    if( eligible.empty() )
      return excluded.empty() ? candidates.front() : excluded;
    return eligible[exploration_cursor++ % eligible.size()];
  }

  route_stats overall;
  std::map<std::string, route_stats> routes;
  std::map<std::string, route_stats> producer_routes;
  std::map<std::string, std::string> producer_retries;
  std::map<std::string, uint64_t> producer_selection_counts;
  uint64_t exploration_cursor = 0;
};

} } } }
