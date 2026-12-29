#include <hive/chain/blacklist_guard.hpp>

#include <hive/chain/database.hpp>
#include <hive/chain/detail/state/account_object_multiindex.hpp>
#include <hive/chain/detail/state/blacklist_objects_multiindex.hpp>

#include <hive/protocol/hive_operations.hpp>
#include <hive/protocol/hive_specialised_exceptions.hpp>

/**
  * What an account restricted by the witnesses can and can't do (HF32, see database_blacklist.cpp).
  *
  * It is checked once per operation, before its evaluator, for every account that has to sign the operation. What
  * was already under way when the account was restricted (conversions, orders, offers, savings withdrawals, recurrent
  * transfers, escrows, power downs) is handled where it is executed; look for is_restricted().
  */

namespace hive { namespace chain {

using namespace hive::protocol;

namespace
{

/// Tells if the operation makes a new lease of PXP or a larger one.
bool is_larger_delegation( const database& db, const delegate_vesting_shares_operation& op )
{
  const auto* delegator = db.find_account( op.delegator );
  const auto* delegatee = db.find_account( op.delegatee );
  if( delegator == nullptr || delegatee == nullptr )
    return true; // the evaluator is going to reject it anyway
  const auto* delegation = db.find< vesting_delegation_object, by_delegation >(
    boost::make_tuple( delegator->get_id(), delegatee->get_id() ) );
  return delegation == nullptr || op.get_vesting_shares() > delegation->get_vesting();
}

/**
  * Transfer blacklist: no value leaves the account. This is a list of what remains possible; every operation that is
  * not here is blocked, also the ones that will be added in the future.
  */
struct allowed_on_transfer_blacklist_visitor
{
  typedef bool result_type;

  const database&           db;
  const account_name_type&  who; //restricted account that signs the operation

  template< typename T >
  bool operator()( const T& ) const { return false; }

  // posting, voting, custom operations
  bool operator()( const comment_operation& ) const { return true; }
  bool operator()( const delete_comment_operation& ) const { return true; }
  bool operator()( const comment_options_operation& op ) const
  {
    for( const auto& extension : op.extensions )
    {
      if( extension.which() == comment_options_extension::tag< comment_payout_beneficiaries >::value
        && !extension.get< comment_payout_beneficiaries >().beneficiaries.empty() )
        return false; // the reward would go to someone else
    }
    return true;
  }
  bool operator()( const vote_operation& ) const { return true; }
  bool operator()( const account_witness_vote_operation& ) const { return true; }
  bool operator()( const account_witness_proxy_operation& ) const { return true; }
  bool operator()( const update_proposal_votes_operation& ) const { return true; }
  bool operator()( const custom_operation& ) const { return true; }
  bool operator()( const custom_json_operation& ) const { return true; }
  bool operator()( const custom_binary_operation& ) const { return true; }

  // keys, profile, account recovery
  bool operator()( const account_update_operation& ) const { return true; }
  bool operator()( const account_update2_operation& ) const { return true; }
  bool operator()( const request_account_recovery_operation& ) const { return true; }
  bool operator()( const recover_account_operation& ) const { return true; }
  bool operator()( const change_recovery_account_operation& ) const { return true; }

  // operations of a witness and of the price feed
  bool operator()( const witness_update_operation& ) const { return true; }
  bool operator()( const witness_set_properties_operation& ) const { return true; }
  bool operator()( const witness_block_approve_operation& ) const { return true; }
  bool operator()( const feed_publish_operation& ) const { return true; }

  // claiming rewards, own stake and own savings
  bool operator()( const claim_reward_balance_operation& ) const { return true; }
  bool operator()( const transfer_to_vesting_operation& op ) const { return op.to == op.from || op.to == account_name_type(); }
  bool operator()( const withdraw_vesting_operation& ) const { return true; }
  bool operator()( const set_withdraw_vesting_route_operation& op ) const { return op.to_account == op.from_account; }
  bool operator()( const delegate_vesting_shares_operation& op ) const { return !is_larger_delegation( db, op ); }
  bool operator()( const transfer_to_savings_operation& op ) const { return op.to == op.from; }
  bool operator()( const transfer_from_savings_operation& op ) const { return op.to == op.from; }
  bool operator()( const cancel_transfer_from_savings_operation& ) const { return true; }

  // cancelling
  bool operator()( const limit_order_cancel_operation& ) const { return true; }
  bool operator()( const remove_proposal_operation& ) const { return true; }
  bool operator()( const recurrent_transfer_operation& op ) const { return op.amount.amount == 0; }
  bool operator()( const nft_operation& op ) const { return op.action.which() == nft_action::tag< nft_unlist >::value; }

  // escrows opened by someone else; its own can only come back to it (also checked by the evaluators, for everyone)
  bool operator()( const escrow_approve_operation& op ) const { return op.from != who; }
  bool operator()( const escrow_dispute_operation& op ) const { return op.from != who; }
  bool operator()( const escrow_release_operation& op ) const { return op.from != who || op.receiver == who; }
};

/**
  * Vote blacklist: the account can't vote, directly or through someone else. Everything else remains possible.
  */
struct blocked_on_vote_blacklist_visitor
{
  typedef bool result_type;

  const database& db;

  template< typename T >
  bool operator()( const T& ) const { return false; }

  bool operator()( const vote_operation& ) const { return true; }
  bool operator()( const account_witness_vote_operation& ) const { return true; }
  bool operator()( const account_witness_proxy_operation& ) const { return true; }
  bool operator()( const update_proposal_votes_operation& ) const { return true; }
  // the borrower could vote with leased PXP at once
  bool operator()( const delegate_vesting_shares_operation& op ) const { return is_larger_delegation( db, op ); }
};

} // anonymous

void check_restrictions( const database& db, const operation& op, const flat_set< account_name_type >& signers )
{
  for( const auto& name : signers )
  {
    const auto* account = db.find_account( name );
    if( account == nullptr )
      continue;

    if( db.is_restricted( *account, blacklist_type::transfer ) )
    {
      const bool allowed_on_transfer_blacklist = op.visit( allowed_on_transfer_blacklist_visitor{ db, name } );
      HIVE_CHAIN_PERMISSION_ASSERT( allowed_on_transfer_blacklist, name,
        "Account ${subject} is on the transfer blacklist of the witnesses: no value can leave it." );
    }
    if( db.is_restricted( *account, blacklist_type::vote ) )
    {
      const bool blocked_on_vote_blacklist = op.visit( blocked_on_vote_blacklist_visitor{ db } );
      HIVE_CHAIN_PERMISSION_ASSERT( !blocked_on_vote_blacklist, name,
        "Account ${subject} is on the vote blacklist of the witnesses: it can't vote, set a proxy or lease more PXP." );
    }
  }
}

} } // hive::chain
