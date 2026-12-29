#pragma once
#include <hive/plugins/database_api/database_api_objects.hpp>

#include <hive/protocol/types.hpp>
#include <hive/protocol/transaction.hpp>
#include <hive/protocol/block_header.hpp>

#include <hive/plugins/json_rpc/utility.hpp>

#define DATABASE_API_DEFAULT_QUERY_LIMIT 0
#define DATABASE_API_SINGLE_QUERY_LIMIT 1000
#define DATABASE_API_NFT_FIND_LIMIT 100 // NFT ids per find_nfts call
#define DATABASE_API_RESTRICTIONS_FIND_LIMIT 100 // accounts per find_account_restrictions call

namespace hive { namespace plugins { namespace database_api {

using protocol::account_name_type;
using protocol::signed_transaction;
using protocol::transaction_id_type;
using protocol::public_key_type;
using protocol::signature_type;
using plugins::json_rpc::void_type;

enum class withdraw_route_type
{
  incoming,
  outgoing,
  all
};

enum sort_order_type
{
  by_name,
  by_proxy,
  by_next_vesting_withdrawal,
  by_account,
  by_expiration,
  by_effective_date,
  by_vote_name,
  by_schedule_time,
  by_account_witness,
  by_witness_account,
  by_from_id,
  by_ratification_deadline,
  by_withdraw_route,
  by_destination,
  by_complete_from_id,
  by_to_complete,
  by_delegation,
  by_account_expiration,
  by_conversion_date,
  by_cashout_time,
  by_permlink,
  by_parent,
  by_comment_voter,
  by_voter_comment,
  by_price,
  by_symbol_contributor,
  by_symbol,
  by_control_account,
  by_symbol_time,
  by_creator,
  by_start_date,
  by_end_date,
  by_total_votes,
  by_voter_proposal,
  by_proposal_voter,
  by_contributor,
  by_symbol_id,
  not_set //< keep it as last (it would be better if it was first == 0, however people are using enums
    //not just with names, but with values as well and those would change if not_set was made first
};

enum order_direction_type
{
  ascending, ///< sort with ascending order
  descending ///< sort with descending order
};

struct list_object_args_type
{
  fc::variant                         start;
  uint32_t                            limit = DATABASE_API_DEFAULT_QUERY_LIMIT;
  fc::enum_type<int, sort_order_type> order = not_set;
};

/* get_config */

typedef void_type          get_config_args;
typedef fc::mutable_variant_object get_config_return;

/* get_version */
typedef void_type          get_version_args;

/// Returns set of keys: `blockchain_version`, `hive_revision`, `fc_revision`, `chain_id` and optional root project version i.e. `haf_revision` with string values
typedef fc::mutable_variant_object get_version_return;

/* Singletons */

/* get_dynamic_global_properties */

typedef void_type                            get_dynamic_global_properties_args;
typedef api_dynamic_global_property_object   get_dynamic_global_properties_return;


/* get_witness_schedule */

struct get_witness_schedule_args
{
  bool include_future = false;
};
typedef api_witness_schedule_object get_witness_schedule_return;


/* get_hardfork_properties */

typedef void_type                      get_hardfork_properties_args;
typedef api_hardfork_property_object   get_hardfork_properties_return;


/* get_reward_funds */

typedef void_type get_reward_funds_args;

struct get_reward_funds_return
{
  vector< api_reward_fund_object > funds;
};


/* get_current_price_feed */

typedef void_type get_current_price_feed_args;
typedef price     get_current_price_feed_return;


/* get_current_feed_history */

typedef void_type                get_feed_history_args;
typedef api_feed_history_object  get_feed_history_return;


/* Witnesses */

typedef list_object_args_type list_witnesses_args;

struct list_witnesses_return
{
  vector< api_witness_object > witnesses;
};


struct find_witnesses_args
{
  vector< account_name_type > owners;
};

typedef list_witnesses_return find_witnesses_return;


typedef list_object_args_type list_witness_votes_args;

struct list_witness_votes_return
{
  vector< api_witness_vote_object > votes;
};


struct get_active_witnesses_args
{
  bool include_future = false;
};

struct get_active_witnesses_return
{
  vector< account_name_type > witnesses;
  fc::optional< vector< account_name_type > > future_witnesses;
};


/* Account */

struct list_accounts_args
{
  fc::variant                         start;
  uint32_t                            limit = DATABASE_API_DEFAULT_QUERY_LIMIT;
  fc::enum_type<int, sort_order_type> order = not_set;
  bool                                delayed_votes_active = true;
};

struct list_accounts_return
{
  vector< api_account_object > accounts;
};


struct find_accounts_args
{
  vector< account_name_type > accounts;
  bool                        delayed_votes_active = true;
};

typedef list_accounts_return find_accounts_return;


/* Owner Auth History */

struct list_owner_histories_args
{
  fc::variant       start;
  uint32_t          limit = DATABASE_API_DEFAULT_QUERY_LIMIT;
};

struct list_owner_histories_return
{
  vector< api_owner_authority_history_object > owner_auths;
};


struct find_owner_histories_args
{
  account_name_type owner;
};

typedef list_owner_histories_return find_owner_histories_return;


/* Account Recovery Requests */

typedef list_object_args_type list_account_recovery_requests_args;

struct list_account_recovery_requests_return
{
  vector< api_account_recovery_request_object > requests;
};


struct find_account_recovery_requests_args
{
  vector< account_name_type > accounts;
};

typedef list_account_recovery_requests_return find_account_recovery_requests_return;


/* Change Recovery Account Requests */

typedef list_object_args_type list_change_recovery_account_requests_args;

struct list_change_recovery_account_requests_return
{
  vector< api_change_recovery_account_request_object > requests;
};


struct find_change_recovery_account_requests_args
{
  vector< account_name_type > accounts;
};

typedef list_change_recovery_account_requests_return find_change_recovery_account_requests_return;


/* Escrow */

typedef list_object_args_type list_escrows_args;

struct list_escrows_return
{
  vector< api_escrow_object > escrows;
};


struct find_escrows_args
{
  account_name_type from;
};

typedef list_escrows_return find_escrows_return;


/* Vesting Withdraw Routes */

typedef list_object_args_type list_withdraw_vesting_routes_args;

struct list_withdraw_vesting_routes_return
{
  vector< api_withdraw_vesting_route_object > routes;
};


struct find_withdraw_vesting_routes_args
{
  account_name_type                   account;
  fc::enum_type<int, sort_order_type> order = not_set;
};

typedef list_withdraw_vesting_routes_return find_withdraw_vesting_routes_return;


/* Savings Withdraw */

typedef list_object_args_type list_savings_withdrawals_args;

struct list_savings_withdrawals_return
{
  vector< api_savings_withdraw_object > withdrawals;
};


struct find_savings_withdrawals_args
{
  account_name_type account;
};

typedef list_savings_withdrawals_return find_savings_withdrawals_return;


/* Vesting Delegations */

typedef list_object_args_type list_vesting_delegations_args;

struct list_vesting_delegations_return
{
  vector< api_vesting_delegation_object > delegations;
};


struct find_vesting_delegations_args
{
  account_name_type account;
};

typedef list_vesting_delegations_return find_vesting_delegations_return;


/* Vesting Delegation Expirations */

typedef list_object_args_type list_vesting_delegation_expirations_args;

struct list_vesting_delegation_expirations_return
{
  vector< api_vesting_delegation_expiration_object > delegations;
};


struct find_vesting_delegation_expirations_args
{
  account_name_type account;
};

typedef list_vesting_delegation_expirations_return find_vesting_delegation_expirations_return;


/* PXS Converstions */

typedef list_object_args_type list_pxs_conversion_requests_args;

struct list_pxs_conversion_requests_return
{
  vector< api_convert_request_object > requests;
};


struct find_pxs_conversion_requests_args
{
  account_name_type account;
};

typedef list_pxs_conversion_requests_return find_pxs_conversion_requests_return;

// Hive's names of the two methods above (list_hbd_conversion_requests, find_hbd_conversion_requests),
// kept for clients written against them
typedef list_pxs_conversion_requests_args list_hbd_conversion_requests_args;
typedef list_pxs_conversion_requests_return list_hbd_conversion_requests_return;
typedef find_pxs_conversion_requests_args find_hbd_conversion_requests_args;
typedef find_pxs_conversion_requests_return find_hbd_conversion_requests_return;


/* Collateralized Converstions */

typedef list_object_args_type list_collateralized_conversion_requests_args;

struct list_collateralized_conversion_requests_return
{
  vector< api_collateralized_convert_request_object > requests;
};


struct find_collateralized_conversion_requests_args
{
  account_name_type account;
};

typedef list_collateralized_conversion_requests_return find_collateralized_conversion_requests_return;


/* Decline Voting Rights Requests */

typedef list_object_args_type list_decline_voting_rights_requests_args;

struct list_decline_voting_rights_requests_return
{
  vector< api_decline_voting_rights_request_object > requests;
};


struct find_decline_voting_rights_requests_args
{
  vector< account_name_type > accounts;
};

typedef list_decline_voting_rights_requests_return find_decline_voting_rights_requests_return;


/* Comments */

struct get_comment_pending_payouts_args
{
  vector< std::pair< account_name_type, string > > comments;
};

struct comment_pending_payout_info
{
  account_name_type author;
  string permlink;
  fc::optional< api_commment_cashout_info > cashout_info;
};

struct get_comment_pending_payouts_return
{
  vector< comment_pending_payout_info > cashout_infos;
};

/* Limit Orders */

typedef list_object_args_type list_limit_orders_args;

struct list_limit_orders_return
{
  vector< api_limit_order_object > orders;
};


struct find_limit_orders_args
{
  account_name_type account;
};

typedef list_limit_orders_return find_limit_orders_return;


/* Order Book */

struct get_order_book_args
{
  uint32_t limit = DATABASE_API_DEFAULT_QUERY_LIMIT;
};

typedef order_book get_order_book_return;


/* Proposals */

struct list_proposals_args
{
  // starting value for querying results
  fc::variant start;

  // query limit
  uint32_t limit = DATABASE_API_DEFAULT_QUERY_LIMIT;

  // name of the field by which results will be sorted.
  fc::enum_type<int, sort_order_type> order = not_set;

  // sorting order (ascending or descending) of the result vector. Default is ascending
  fc::enum_type<int, order_direction_type> order_direction;

  // result will contain only data with status flag set to this value. Default is all
  fc::enum_type<int, proposal_status> status;

  // result will contain only data from given index, start value will be ignored
  fc::optional<uint64_t> last_id = fc::optional<uint64_t>();
};

struct list_proposals_return
{
  vector< api_proposal_object > proposals;
};


struct find_proposals_args
{
  vector< int64_t > proposal_ids;
};

typedef list_proposals_return find_proposals_return;


/* Proposal Votes */

typedef list_proposals_args list_proposal_votes_args;

struct list_proposal_votes_return
{
  vector< api_proposal_vote_object > proposal_votes;
};

/* Recurrent transfers */

struct find_recurrent_transfers_args
{
  account_name_type from;
};

struct find_recurrent_transfers_return
{
  vector< api_recurrent_transfer_object > recurrent_transfers;
};


/* NFTs (HF31) */

typedef void_type get_nft_params_args;

/// What nft_operation is checked against right now.
struct get_nft_params_return
{
  asset             mint_fee_per_edition; //nft_mint carries this times its number of copies in its fee field
  uint16_t          max_editions = 0; //copies per NFT
  uint16_t          max_royalty = 0; //basis points
  uint32_t          max_license_length = 0; //bytes of license text
  vector< asset_symbol_type > price_symbols; //the assets an offer can be made in
};

struct find_nfts_args
{
  /**
    * At most DATABASE_API_NFT_FIND_LIMIT ids. "@author/permlink/0" asks for the NFT, with its reserve,
    * "@author/permlink/N" for the NFT with its copy N (list_nft_editions pages through all the copies
    * of an NFT). An id that names nothing is left out of the result, so the call also tells which posts
    * are minted.
    */
  vector< string > nfts;
};

struct find_nfts_return
{
  vector< api_nft_object >         nfts; //each NFT once, in the order first asked
  vector< api_nft_edition_object > editions; //each copy asked for once, in the order asked
};

/// order by_creator, start [author, permlink]
typedef list_object_args_type list_nfts_args;

struct list_nfts_return
{
  vector< api_nft_object > nfts;
};

/**
  * order by_permlink: the copies of one NFT in number order, from start "@author/permlink/N" (N >= 1),
  * each copy once whether or not it was ever offered or moved.
  * order by_account: copies by owner, start [owner, "@author/permlink/N"], that copy included (the last
  * copy of the previous page), or [owner, ""] for the first page. Only copies with an object are
  * listed: the others are in the reserve of their creator (api_nft_object::reserve, see list_nfts).
  */
typedef list_object_args_type list_nft_editions_args;

struct list_nft_editions_return
{
  vector< api_nft_edition_object > editions;
};


/* Blacklists of the witnesses (HF32). The name of a blacklist is always "transfer" or "vote". */

typedef void_type get_blacklist_witnesses_args;

struct get_blacklist_witnesses_return
{
  vector< account_name_type > witnesses; //the witnesses whose lists count in this round, by votes
  uint16_t                    required = 0; //number of them that have to name an account to restrict it
};

struct list_witness_blacklist_args
{
  account_name_type witness;
  string            blacklist;
  account_name_type start; //last account of the previous page (it is returned again) or empty
  uint32_t          limit = 0;
};

struct list_witness_blacklist_return
{
  vector< account_name_type > accounts; //in order of creation of the accounts
};

struct find_account_restrictions_args
{
  vector< account_name_type > accounts; //at most DATABASE_API_RESTRICTIONS_FIND_LIMIT
};

struct find_account_restrictions_return
{
  vector< api_account_restriction_object > restrictions; //none for an account that no counting witness names
};

/// All accounts that are restricted or that at least one counting witness names.
struct list_account_restrictions_args
{
  string            blacklist;
  account_name_type start; //last account of the previous page (it is returned again) or empty
  uint32_t          limit = 0;
};

typedef find_account_restrictions_return list_account_restrictions_return;


/* Transactions */

struct get_transaction_hex_args
{
  signed_transaction trx;
};

struct get_transaction_hex_return
{
  std::string hex;
};


struct get_required_signatures_args
{
  signed_transaction          trx;
  flat_set< public_key_type > available_keys;
};

struct get_required_signatures_return
{
  set< public_key_type > keys;
};


struct get_potential_signatures_args
{
  signed_transaction trx;
};

typedef get_required_signatures_return get_potential_signatures_return;


struct verify_authority_args
{
  signed_transaction trx;
  hive::protocol::pack_type pack = hive::protocol::pack_type::legacy;
};

struct verify_authority_return
{
  bool valid;
};

enum class authority_level
{
  active,
  owner,
  posting
};

struct verify_account_authority_args
{
  account_name_type                   account;
  flat_set< public_key_type >         signers;
  fc::enum_type<int, authority_level> level = authority_level::active;
};

typedef verify_authority_return verify_account_authority_return;

struct verify_signatures_args
{
  fc::sha256                    hash;
  vector< signature_type >      signatures;
  vector< account_name_type >   required_owner;
  vector< account_name_type >   required_active;
  vector< account_name_type >   required_posting;
  vector< account_name_type >   required_witness;
  vector< authority >           required_other;

  void get_required_owner_authorities( flat_set< account_name_type >& a )const
  {
    a.insert( required_owner.begin(), required_owner.end() );
  }

  void get_required_active_authorities( flat_set< account_name_type >& a )const
  {
    a.insert( required_active.begin(), required_active.end() );
  }

  void get_required_posting_authorities( flat_set< account_name_type >& a )const
  {
    a.insert( required_posting.begin(), required_posting.end() );
  }

  void get_required_witness_signatures( flat_set< account_name_type >& a )const
  {
    a.insert( required_witness.begin(), required_witness.end() );
  }

  void get_required_authorities( vector< authority >& a )const
  {
    a.insert( a.end(), required_other.begin(), required_other.end() );
  }
};

struct verify_signatures_return
{
  bool valid;
};

struct is_known_transaction_args
{
  transaction_id_type id;
};

struct is_known_transaction_return
{
  bool is_known = false;
};

} } } // hive::database_api

FC_REFLECT_ENUM( hive::plugins::database_api::withdraw_route_type, (incoming)(outgoing)(all) )

FC_REFLECT_ENUM( hive::plugins::database_api::sort_order_type,
  (by_name)
  (by_proxy)
  (by_next_vesting_withdrawal)
  (by_account)
  (by_expiration)
  (by_effective_date)
  (by_vote_name)
  (by_schedule_time)
  (by_account_witness)
  (by_witness_account)
  (by_from_id)
  (by_ratification_deadline)
  (by_withdraw_route)
  (by_destination)
  (by_complete_from_id)
  (by_to_complete)
  (by_delegation)
  (by_account_expiration)
  (by_conversion_date)
  (by_cashout_time)
  (by_permlink)
  (by_parent)
  (by_comment_voter)
  (by_voter_comment)
  (by_price)
  (by_symbol_contributor)
  (by_symbol)
  (by_control_account)
  (by_symbol_time)
  (by_creator)
  (by_start_date)
  (by_end_date)
  (by_total_votes)
  (by_voter_proposal)
  (by_proposal_voter)
  (by_contributor)
  (by_symbol_id)
  (not_set) )

FC_REFLECT_ENUM( hive::plugins::database_api::order_direction_type,
  (ascending)
  (descending) )

FC_REFLECT( hive::plugins::database_api::list_object_args_type,
  (start)(limit)(order) )

FC_REFLECT( hive::plugins::database_api::list_accounts_args,
  (start)(limit)(order)(delayed_votes_active) )

FC_REFLECT( hive::plugins::database_api::get_witness_schedule_args,
  (include_future) )

FC_REFLECT( hive::plugins::database_api::get_reward_funds_return,
  (funds) )

FC_REFLECT( hive::plugins::database_api::list_witnesses_return,
  (witnesses) )

FC_REFLECT( hive::plugins::database_api::find_witnesses_args,
  (owners) )

FC_REFLECT( hive::plugins::database_api::list_witness_votes_return,
  (votes) )

FC_REFLECT( hive::plugins::database_api::get_active_witnesses_args,
  (include_future) )

FC_REFLECT( hive::plugins::database_api::get_active_witnesses_return,
  (witnesses)(future_witnesses) )

FC_REFLECT( hive::plugins::database_api::list_accounts_return,
  (accounts) )

FC_REFLECT( hive::plugins::database_api::find_accounts_args,
  (accounts)(delayed_votes_active) )

FC_REFLECT( hive::plugins::database_api::list_owner_histories_args,
  (start)(limit) )

FC_REFLECT( hive::plugins::database_api::list_owner_histories_return,
  (owner_auths) )

FC_REFLECT( hive::plugins::database_api::find_owner_histories_args,
  (owner) )

FC_REFLECT( hive::plugins::database_api::list_account_recovery_requests_return,
  (requests) )

FC_REFLECT( hive::plugins::database_api::find_account_recovery_requests_args,
  (accounts) )

FC_REFLECT(
  hive::plugins::database_api::list_change_recovery_account_requests_return,
  (requests) )

FC_REFLECT( hive::plugins::database_api::find_change_recovery_account_requests_args,
  (accounts) )

FC_REFLECT( hive::plugins::database_api::list_escrows_return,
  (escrows) )

FC_REFLECT( hive::plugins::database_api::find_escrows_args,
  (from) )

FC_REFLECT( hive::plugins::database_api::list_withdraw_vesting_routes_return,
  (routes) )

FC_REFLECT( hive::plugins::database_api::find_withdraw_vesting_routes_args,
  (account)(order) )

FC_REFLECT( hive::plugins::database_api::list_savings_withdrawals_return,
  (withdrawals) )

FC_REFLECT( hive::plugins::database_api::find_savings_withdrawals_args,
  (account) )

FC_REFLECT( hive::plugins::database_api::list_vesting_delegations_return,
  (delegations) )

FC_REFLECT( hive::plugins::database_api::find_vesting_delegations_args,
  (account) )

FC_REFLECT( hive::plugins::database_api::list_vesting_delegation_expirations_return,
  (delegations) )

FC_REFLECT( hive::plugins::database_api::find_vesting_delegation_expirations_args,
  (account) )

FC_REFLECT( hive::plugins::database_api::list_pxs_conversion_requests_return,
  (requests) )

FC_REFLECT( hive::plugins::database_api::find_pxs_conversion_requests_args,
  (account) )

FC_REFLECT( hive::plugins::database_api::list_collateralized_conversion_requests_return,
  (requests) )

FC_REFLECT( hive::plugins::database_api::find_collateralized_conversion_requests_args,
  (account) )

FC_REFLECT( hive::plugins::database_api::list_decline_voting_rights_requests_return,
  (requests) )

FC_REFLECT( hive::plugins::database_api::find_decline_voting_rights_requests_args,
  (accounts) )

FC_REFLECT(hive::plugins::database_api::get_comment_pending_payouts_args,
  (comments)
)

FC_REFLECT(hive::plugins::database_api::comment_pending_payout_info,
  (author)
  (permlink)
  (cashout_info)
)

FC_REFLECT(hive::plugins::database_api::get_comment_pending_payouts_return,
  (cashout_infos)
)

FC_REFLECT( hive::plugins::database_api::list_limit_orders_return,
  (orders) )

FC_REFLECT( hive::plugins::database_api::find_limit_orders_args,
  (account) )

FC_REFLECT( hive::plugins::database_api::get_order_book_args,
  (limit) )

FC_REFLECT( hive::plugins::database_api::list_proposals_args,
  (start)(limit)(order)(order_direction)(status)(last_id) )

FC_REFLECT( hive::plugins::database_api::list_proposals_return,
  (proposals) )

FC_REFLECT( hive::plugins::database_api::find_proposals_args,
  (proposal_ids) )

FC_REFLECT( hive::plugins::database_api::list_proposal_votes_return,
  (proposal_votes) )

FC_REFLECT( hive::plugins::database_api::find_recurrent_transfers_return,
  (recurrent_transfers) )

FC_REFLECT( hive::plugins::database_api::find_recurrent_transfers_args,
  (from) )

FC_REFLECT( hive::plugins::database_api::get_nft_params_return,
  (mint_fee_per_edition)(max_editions)(max_royalty)(max_license_length)(price_symbols) )

FC_REFLECT( hive::plugins::database_api::find_nfts_args,
  (nfts) )

FC_REFLECT( hive::plugins::database_api::find_nfts_return,
  (nfts)(editions) )

FC_REFLECT( hive::plugins::database_api::list_nfts_return,
  (nfts) )

FC_REFLECT( hive::plugins::database_api::list_nft_editions_return,
  (editions) )

FC_REFLECT( hive::plugins::database_api::get_blacklist_witnesses_return,
  (witnesses)(required) )

FC_REFLECT( hive::plugins::database_api::list_witness_blacklist_args,
  (witness)(blacklist)(start)(limit) )

FC_REFLECT( hive::plugins::database_api::list_witness_blacklist_return,
  (accounts) )

FC_REFLECT( hive::plugins::database_api::find_account_restrictions_args,
  (accounts) )

FC_REFLECT( hive::plugins::database_api::find_account_restrictions_return,
  (restrictions) )

FC_REFLECT( hive::plugins::database_api::list_account_restrictions_args,
  (blacklist)(start)(limit) )

FC_REFLECT( hive::plugins::database_api::get_transaction_hex_args,
  (trx) )

FC_REFLECT( hive::plugins::database_api::get_transaction_hex_return,
  (hex) )

FC_REFLECT( hive::plugins::database_api::get_required_signatures_args,
  (trx)
  (available_keys) )

FC_REFLECT( hive::plugins::database_api::get_required_signatures_return,
  (keys) )

FC_REFLECT( hive::plugins::database_api::get_potential_signatures_args,
  (trx) )

FC_REFLECT( hive::plugins::database_api::verify_authority_args,
  (trx)(pack) )

FC_REFLECT( hive::plugins::database_api::verify_authority_return,
  (valid) )

FC_REFLECT_ENUM( hive::plugins::database_api::authority_level,
  (active)
  (owner)
  (posting) )

FC_REFLECT( hive::plugins::database_api::verify_account_authority_args,
  (account)
  (signers)
  (level) )

FC_REFLECT( hive::plugins::database_api::verify_signatures_args,
  (hash)
  (signatures)
  (required_owner)
  (required_active)
  (required_posting)
  (required_witness)
  (required_other) )

FC_REFLECT( hive::plugins::database_api::verify_signatures_return,
  (valid) )

FC_REFLECT( hive::plugins::database_api::is_known_transaction_args,
  (id) )

FC_REFLECT( hive::plugins::database_api::is_known_transaction_return,
  (is_known) )
