#pragma once

#include <hive/chain/hive_fwd.hpp>

#include <hive/protocol/operations.hpp>

namespace hive { namespace chain {

class database;

/// Fails when one of the accounts that sign the operation is restricted by the witnesses and the operation is blocked
/// for it (HF32).
void check_restrictions( const database& db, const hive::protocol::operation& op,
  const fc::flat_set< hive::protocol::account_name_type >& signers );

} } // hive::chain
