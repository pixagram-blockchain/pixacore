#pragma once

#include <string>

namespace hive { namespace plugins { namespace p2p { namespace detail {

struct vote_outcome_result
{
  bool win = false;
  std::string first_voter;
  std::string reason;
};

inline void observe_race_vote( bool& beaten, std::string& first_competing_voter,
  const std::string& pending_voter, const std::string& observed_voter )
{
  if( !beaten && pending_voter != observed_voter )
  {
    beaten = true;
    first_competing_voter = observed_voter;
  }
}

inline vote_outcome_result included_vote_outcome( bool beaten, const std::string& voter,
  const std::string& first_competing_voter )
{
  vote_outcome_result result;
  result.win = !beaten;
  result.first_voter = beaten ? first_competing_voter : voter;
  result.reason = beaten ? "included_late" : "first";
  return result;
}

inline vote_outcome_result timeout_vote_outcome( bool beaten, const std::string& first_competing_voter )
{
  vote_outcome_result result;
  result.win = false;
  result.first_voter = first_competing_voter;
  result.reason = beaten ? "outpaced" : "timeout";
  return result;
}

} } } }
