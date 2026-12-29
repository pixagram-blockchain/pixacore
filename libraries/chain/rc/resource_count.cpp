
#include <hive/chain/rc/resource_count.hpp>
#include <hive/chain/rc/resource_sizes.hpp>
#include <hive/chain/rc/rc_objects_multiindex.hpp>
#include <hive/chain/rc/rc_utility.hpp>

#include <hive/protocol/hive_custom_operations.hpp>

#include <hive/chain/detail/state/account_object_multiindex.hpp>
#include <hive/chain/database.hpp>
#include <hive/chain/detail/state/witness_objects_multiindex.hpp>
#include <hive/chain/detail/state/nft_object_multiindex.hpp>

namespace hive { namespace chain {

using namespace hive::protocol;

struct count_differential_operation_visitor
{
  typedef bool result_type; //returns if differential usage applies for given operation

  mutable int64_t state_bytes_count = 0;

  const state_object_size_info& _w;
  const database& _db;

  count_differential_operation_visitor( const state_object_size_info& w, const database& db )
    : _w( w ), _db( db )
  {}

  int64_t get_authority_dynamic_size( const shared_authority& auth )const
  {
    int64_t size = _w.authority_account_member_size * auth.account_auths.size()
      + _w.authority_key_member_size * auth.key_auths.size();
    return size;
  }

  bool operator()( const witness_update_operation& op )const
  {
    const auto* witness_ptr = _db.find< witness_object, by_name >( op.owner );
    if( witness_ptr == nullptr )
      return false;

    state_bytes_count +=
        _w.witness_update_base_size
      + _w.witness_update_url_char_size * witness_ptr->url.size();
    return true;
  }

  bool operator()( const account_update_operation& op )const
  {
    const auto* auth_ptr = _db.find< account_authority_object, by_account >( op.account );
    if( auth_ptr == nullptr )
      return false;

    int64_t usage = 0;
    if( op.owner )
      usage += get_authority_dynamic_size( auth_ptr->get_owner() );
    if( op.active )
      usage += get_authority_dynamic_size( auth_ptr->get_active() );
    if( op.posting )
      usage += get_authority_dynamic_size( auth_ptr->get_posting() );

    //metadata not handled by differential usage because it could be a source of RC differences
    //on different nodes, since its existence depends on if metadata plugin is attached
    state_bytes_count += usage;
    return usage != 0;
  }

  bool operator()( const account_update2_operation& op )const
  {
    const auto* auth_ptr = _db.find< account_authority_object, by_account >( op.account );
    if( auth_ptr == nullptr )
      return false;

    int64_t usage = 0;
    if( op.owner )
      usage += get_authority_dynamic_size( auth_ptr->get_owner() );
    if( op.active )
      usage += get_authority_dynamic_size( auth_ptr->get_active() );
    if( op.posting )
      usage += get_authority_dynamic_size( auth_ptr->get_posting() );

    //metadata not handled by differential usage because it could be a source of RC differences
    //on different nodes, since its existence depends on if metadata plugin is attached
    state_bytes_count += usage;
    return usage != 0;
  }

  bool operator()( const recover_account_operation& op ) const
  {
    const auto* auth_ptr = _db.find< account_authority_object, by_account >( op.account_to_recover );
    if( auth_ptr == nullptr )
      return false;

    //if transaction qualifies for subsidy old state usage will be ignored
    state_bytes_count += get_authority_dynamic_size( auth_ptr->get_owner() );
    return true;
  }

  bool operator()( const delegate_rc_operation& op ) const
  {
    if( op.max_rc == 0 )
      return false;
    //we could still calculate differential cost and subsidize other operations in the same tx,
    //but the mechanism was not specifically meant for such purpose - since operation itself will
    //not use state in case of max_rc == 0, we don't collect differential usage (at least for now,
    //might be changed later)

    const auto* from_ptr = _db.find_account( op.from );
    if( from_ptr == nullptr )
      return false;

    int64_t usage = 0;
    for( const auto& to : op.delegatees )
    {
      const auto* to_ptr = _db.find_account( to );
      if( to_ptr == nullptr )
        return false;

      const auto* delegation_ptr = _db.find< rc_direct_delegation_object, by_from_to >(
        boost::make_tuple( from_ptr->get_id(), to_ptr->get_id() ) );
      if( delegation_ptr != nullptr )
        usage += _w.delegate_rc_base_size;
    }

    state_bytes_count += usage;
    return usage != 0;
  }

  bool operator()( const nft_operation& op ) const
  {
    // nft_list and nft_transfer are charged for creating the object of the copy; a copy that has
    // one already (it was offered or moved before) adds no state. The reserve, copy 0, never has one,
    // and its offer is not charged for one.
    const account_name_type* author = nullptr;
    const std::string* permlink = nullptr;
    uint16_t edition = 0;
    if( op.action.which() == nft_action::tag< nft_list >::value )
    {
      const auto& a = op.action.get< nft_list >();
      author = &a.author; permlink = &a.permlink; edition = a.edition;
    }
    else if( op.action.which() == nft_action::tag< nft_transfer >::value )
    {
      const auto& a = op.action.get< nft_transfer >();
      author = &a.author; permlink = &a.permlink; edition = a.edition;
    }
    else
    {
      return false;
    }

    const nft_object* nft = _db.find_nft( *author, *permlink );
    if( nft == nullptr || _db.find_nft_edition( *nft, edition ) == nullptr )
      return false;

    state_bytes_count += _w.nft_edition_size;
    return true;
  }

  // All other operations that don't need differential usage calculation
  bool operator()( const base_operation& ) const { return false; }
};

template< typename OpType >
void resource_credits::handle_operation_discount( const OpType& op )
{
  //call before each operation is applied to state to compute resource usage prior to change;
  //the idea is that RC usage for some operations can't be properly evaluated from the operation alone,
  //f.e. when account_update_operation changes some authority we can only calculate full state usage of
  //new authority from operation, but that makes it exceptionally expensive since that state is
  //persistent; that cost is unreasonable since in most cases users just swap one key for another
  //which does not actually allocate more state; therefore in such cases we first calculate how much
  //state that is going to change is used before operation and pass such value as negative initial
  //usage, so when new usage is calculated, it actually calculates differential usage;
  //there needs to be a safety check to prevent final usage from becoming negative, however it is
  //ok when usage for one operation goes negative and it "subsidizes" another operation (f.e. when
  //account_update_operation reduces state usage into negative and as a result vest delegation
  //in the same transaction has its state usage for free);
  //important notice: differential usage is per transaction (compared to pending usage that is per block)
  //therefore it needs to be reset in pre-apply transaction, however it needs to be called in pre-apply
  //operation, not pre-apply transaction, because there can be some interactions between operations inside
  //single valid transaction that make calculation of differential usage possible, f.e.: transaction
  //first creates account, then sets up complex authorization for it with account update - if we tried
  //differential usage before whole transaction, the affected account would not even exist yet, but
  //when we do it just before each operation then account update will already see correct state
  //ABW: ok, actually above would not be valid tx (due to authorization object not existing during
  //signature verification), but we can have two witness updates in the same tx or who knows what future
  //operations will support differential usage - we are better prepared that way

  static const state_object_size_info size_info;
  count_differential_operation_visitor vtor( size_info, db );
  if( op.visit( vtor ) )
    tx_info.usage[ resource_state_bytes ] -= vtor.state_bytes_count;
}
template
void resource_credits::handle_operation_discount< operation >( const operation& op );
template
void resource_credits::handle_operation_discount< hive::protocol::rc_custom_operation >( const hive::protocol::rc_custom_operation& op );

struct count_operation_visitor
{
  typedef void result_type;

  mutable int32_t  market_op_count = 0;
  mutable int32_t  new_account_op_count = 0;
  mutable int64_t  state_bytes_count = 0;
  mutable int64_t  execution_time_count = 0;
  mutable bool     subsidized_op = false;
  mutable uint32_t subsidized_signatures = 0;

  const state_object_size_info& _w;
  const operation_exec_info& _e;
  const fc::time_point_sec _now;
  const bool _price_custom_data_by_length;
  const int64_t _delegation_return_hours;
  const bool _price_blacklist_names;

  count_operation_visitor( const state_object_size_info& w, const operation_exec_info& e, const fc::time_point_sec now,
    bool price_custom_data_by_length = false, uint32_t delegation_return_period = HIVE_DELEGATION_RETURN_PERIOD_HF20,
    bool price_blacklist_names = false )
    : _w(w), _e(e), _now(now), _price_custom_data_by_length(price_custom_data_by_length),
      _delegation_return_hours( ( int64_t( delegation_return_period ) + 3600 - 1 ) / 3600 ), //rounded up to full hours
      _price_blacklist_names( price_blacklist_names ) {}

  int64_t get_authority_dynamic_size( const authority& auth )const
  {
    //NOTE: similar code with shared_authority in count_differential_operation_visitor
    int64_t size = _w.authority_account_member_size * auth.account_auths.size()
      + _w.authority_key_member_size * auth.key_auths.size();
    return size;
  }

  void operator()( const account_create_operation& op )const
  {
    state_bytes_count +=
        _w.account_create_base_size
      //+ _w.account_json_metadata_char_size * op.json_metadata.size()
      + get_authority_dynamic_size( op.owner )
      + get_authority_dynamic_size( op.active )
      + get_authority_dynamic_size( op.posting );
    //note: initial delegation from fee was only active before RC - compare with account_create_with_delegation_operation
    //note2: not charging for metadata because its existence is optional (plugin `metadata` has to be enabled for it to be used)
    //API nodes should use it and only until we move it to HAF), which means it is not possible to
    //handle it with differential usage counter, which finally leads to massive overcharge
    execution_time_count += _e.account_create_time;
  }

  void operator()( const account_create_with_delegation_operation& op )const
  {
    state_bytes_count +=
        _w.account_create_base_size
      //+ _w.account_json_metadata_char_size * op.json_metadata.size()
      + get_authority_dynamic_size( op.owner )
      + get_authority_dynamic_size( op.active )
      + get_authority_dynamic_size( op.posting );
    //compare with account_create_operation and delegate_vesting_shares_operation
    //also see note2 there
    state_bytes_count += _w.vesting_delegation_object_size;
    execution_time_count += _e.account_create_with_delegation_time;
  }

  void operator()( const account_witness_vote_operation& op )const
  {
    if( op.approve )
      state_bytes_count += _w.account_witness_vote_size;
    execution_time_count += _e.account_witness_vote_time;
  }

  void operator()( const comment_operation& op )const
  {
    state_bytes_count +=
        _w.comment_base_size
      + _w.comment_permlink_char_size * op.permlink.size();
    execution_time_count += _e.comment_time;
  }

  void operator()( const comment_payout_beneficiaries& bens )const
  {
    state_bytes_count += _w.comment_beneficiaries_member_size * bens.beneficiaries.size();
  }

  void operator()( const comment_options_operation& op )const
  {
    for( const comment_options_extension& e : op.extensions )
    {
      e.visit( *this );
    }
    execution_time_count += _e.comment_options_time;
  }

  void operator()( const convert_operation& op ) const
  {
    state_bytes_count += _w.convert_size;
    execution_time_count += _e.convert_time;
  }

  void operator()( const collateralized_convert_operation& op ) const
  {
    state_bytes_count += _w.collateralized_convert_size;
    execution_time_count += _e.collateralized_convert_time;
  }

  void operator()( const create_claimed_account_operation& op )const
  {
    state_bytes_count +=
        _w.account_create_base_size
      //+ _w.account_json_metadata_char_size * op.json_metadata.size()
      + get_authority_dynamic_size( op.owner )
      + get_authority_dynamic_size( op.active )
      + get_authority_dynamic_size( op.posting );
    //basically the same as account_create_operation
    //also see note2 there
    execution_time_count += _e.create_claimed_account_time;
  }

  void operator()( const decline_voting_rights_operation& op )const
  {
    if( op.decline )
      state_bytes_count += _w.decline_voting_rights_size;
    execution_time_count += _e.decline_voting_rights_time;
  }

  void operator()( const delegate_vesting_shares_operation& op )const
  {
    if( op.vesting_shares.amount > 0 )
      state_bytes_count += _w.delegate_vesting_shares_size;
    else //the removed delegation is held for the return period: 5 days until HF31, 7 days after
      state_bytes_count += _w.vesting_delegation_expiration_hourly_size * _delegation_return_hours;
    execution_time_count += _e.delegate_vesting_shares_time;
  }

  void operator()( const escrow_transfer_operation& op )const
  {
    state_bytes_count += _w.escrow_transfer_size;
    execution_time_count += _e.escrow_transfer_time;
  }

  void operator()( const limit_order_create_operation& op )const
  {
    if( !op.fill_or_kill )
      state_bytes_count += _w.limit_order_create_size;
    execution_time_count += _e.limit_order_create_time;
    market_op_count++;
  }

  void operator()( const limit_order_create2_operation& op )const
  {
    if( !op.fill_or_kill )
      state_bytes_count += _w.limit_order_create_size;
    execution_time_count += _e.limit_order_create2_time;
    market_op_count++;
  }

  void operator()( const request_account_recovery_operation& op )const
  {
    if( op.new_owner_authority.weight_threshold != 0 )
      state_bytes_count += _w.request_account_recovery_size;
    execution_time_count += _e.request_account_recovery_time;
  }

  void operator()( const set_withdraw_vesting_route_operation& op )const
  {
    if( op.percent != 0 )
      state_bytes_count += _w.set_withdraw_vesting_route_size;
    execution_time_count += _e.set_withdraw_vesting_route_time;
  }

  void operator()( const vote_operation& op )const
  {
    state_bytes_count += _w.vote_size;
    execution_time_count += _e.vote_time;
  }

  void operator()( const witness_update_operation& op )const
  {
    //NOTE: differential usage (see count_differential_operation_visitor)
    state_bytes_count +=
        _w.witness_update_base_size
      + _w.witness_update_url_char_size * op.url.size();
    execution_time_count += _e.witness_update_time;
  }

  void operator()( const transfer_operation& )const
  {
    execution_time_count += _e.transfer_time;
    market_op_count++;
  }

  void operator()( const transfer_to_vesting_operation& )const
  {
    state_bytes_count += _w.transfer_to_vesting_size;
    execution_time_count += _e.transfer_to_vesting_time;
    market_op_count++;
  }

  void operator()( const transfer_to_savings_operation& )const
  {
    execution_time_count += _e.transfer_to_savings_time;
  }

  void operator()( const transfer_from_savings_operation& )const
  {
    state_bytes_count += _w.transfer_from_savings_size;
    execution_time_count += _e.transfer_from_savings_time;
  }

  void operator()( const claim_reward_balance_operation& op )const
  {
    execution_time_count += _e.claim_reward_balance_time;
  }

  void operator()( const withdraw_vesting_operation& op )const
  {
    execution_time_count += _e.withdraw_vesting_time;
  }

  void operator()( const account_update_operation& op )const
  {
    //NOTE: differential usage (see count_differential_operation_visitor)
    if( op.owner )
      state_bytes_count += get_authority_dynamic_size( *op.owner ) + _w.owner_authority_history_object_size;
    if( op.active )
      state_bytes_count += get_authority_dynamic_size( *op.active );
    if( op.posting )
      state_bytes_count += get_authority_dynamic_size( *op.posting );
    //state_bytes_count += _w.account_json_metadata_char_size * op.json_metadata.size();
    //see note2 in routine for account_create_operation
    execution_time_count += _e.account_update_time;
  }

  void operator()( const account_update2_operation& op )const
  {
    //NOTE: differential usage (see count_differential_operation_visitor)
    if( op.owner )
      state_bytes_count += get_authority_dynamic_size( *op.owner ) + _w.owner_authority_history_object_size;
    if( op.active )
      state_bytes_count += get_authority_dynamic_size( *op.active );
    if( op.posting )
      state_bytes_count += get_authority_dynamic_size( *op.posting );
    //state_bytes_count += _w.account_json_metadata_char_size
    //  * ( op.json_metadata.size() + op.posting_json_metadata.size() );
    //see note2 in routine for account_create_operation
    execution_time_count += _e.account_update2_time;
  }

  void operator()( const account_witness_proxy_operation& )const
  {
    execution_time_count += _e.account_witness_proxy_time;
  }

  void operator()( const cancel_transfer_from_savings_operation& )const
  {
    execution_time_count += _e.cancel_transfer_from_savings_time;
  }

  void operator()( const change_recovery_account_operation& )const
  {
    state_bytes_count += _w.change_recovery_account_size;
    execution_time_count += _e.change_recovery_account_time;
  }

  void operator()( const claim_account_operation& o )const
  {
    execution_time_count += _e.claim_account_time;
    if( o.fee.amount == 0 )
      new_account_op_count++;
  }

  void operator()( const custom_operation& o )const
  {
    execution_time_count += _e.custom_time;
    // HF30: see PIXA_CUSTOM_OP_BASELINE_LENGTH - the flat cost above does not scale with payload
    // size, so a 64 KiB payload used to cost the same as a tiny one despite the extra work.
    if( _price_custom_data_by_length )
      execution_time_count += ( int64_t( o.data.size() ) * _e.custom_time ) / PIXA_CUSTOM_OP_BASELINE_LENGTH;
  }

  void operator()( const custom_json_operation& op )const
  {
    execution_time_count += _e.custom_json_time;
    if( _price_custom_data_by_length )
      execution_time_count += ( int64_t( op.json.size() ) * _e.custom_json_time ) / PIXA_CUSTOM_OP_BASELINE_LENGTH;
    //note: extra cost for delegate_rc_operation and (future) similar ops was already collected during
    //on_post_apply_custom_operation signal handling
  }

  void operator()( const custom_binary_operation& o )const
  {
    //this operation is (temporarily) obsolete
    execution_time_count += _e.custom_binary_time;
  }

  void operator()( const delete_comment_operation& )const
  {
    execution_time_count += _e.delete_comment_time;
  }

  void operator()( const escrow_approve_operation& )const
  {
    //while approval prolongs escrow_object's life it should be already paid by person that initiated transfer
    execution_time_count += _e.escrow_approve_time;
  }

  void operator()( const escrow_dispute_operation& )const
  {
    execution_time_count += _e.escrow_dispute_time;
  }

  void operator()( const escrow_release_operation& )const
  {
    execution_time_count += _e.escrow_release_time;
  }

  void operator()( const feed_publish_operation& )const
  {
    execution_time_count += _e.feed_publish_time;
  }

  void operator()( const limit_order_cancel_operation& )const
  {
    execution_time_count += _e.limit_order_cancel_time;
  }

  // Number of names in a property that holds a packed set of account names. The evaluator has already checked it.
  int64_t get_number_of_names( const witness_set_properties_operation& op, const char* property )const
  {
    auto itr = op.props.find( property );
    if( itr == op.props.end() )
      return 0;
    try
    {
      fc::unsigned_int count;
      fc::raw::unpack_from_vector( itr->second, count );
      return count.value;
    }
    catch( const fc::exception& )
    {
      return 0;
    }
  }

  void operator()( const witness_set_properties_operation& op )const
  {
    execution_time_count += _e.witness_set_properties_time;
    if( _price_blacklist_names )
    {
      const int64_t added = get_number_of_names( op, "transfer_blacklist_add" ) + get_number_of_names( op, "vote_blacklist_add" );
      const int64_t removed = get_number_of_names( op, "transfer_blacklist_remove" ) + get_number_of_names( op, "vote_blacklist_remove" );
      state_bytes_count += _w.witness_blacklist_name_size * added;
      execution_time_count += _e.witness_blacklist_name_time * ( added + removed );
    }
  }

  void operator()( const create_proposal_operation& op ) const
  {
    FC_ASSERT( op.end_date > _now );
    uint32_t lifetime = ( op.end_date.sec_since_epoch() - _now.sec_since_epoch() + 3600 - 1 ) / 3600; //round up to full hours
    int64_t proposal_size =
        _w.create_proposal_base_size
      + _w.create_proposal_subject_permlink_char_size * ( op.subject.size() + op.permlink.size() );
    state_bytes_count += proposal_size * lifetime;
    execution_time_count += _e.create_proposal_time;
  }

  void operator()( const update_proposal_operation& op ) const
  {
    //state bytes were pretty much paid during creation (since extending end date is forbidden)
    execution_time_count += _e.update_proposal_time;
  }

  void operator()( const update_proposal_votes_operation& op ) const
  {
    //NOTE: we could compute differential usage (by collecting usage for votes that already exist)
    //but not doing so promotes better practice of not reapproving existing votes (since it is no-op)
    if( op.approve )
      state_bytes_count += _w.update_proposal_votes_member_size * op.proposal_ids.size();
    execution_time_count += _e.update_proposal_votes_time;
  }

  void operator()(const remove_proposal_operation&) const
  {
    execution_time_count += _e.remove_proposal_time;
  }

  void operator()( const recurrent_transfer_operation& op )const
  {
    if( op.amount.amount > 0 )
    {
      uint32_t lifetime = op.recurrence * op.executions; //since recurrence is in hours, so is lifetime
      state_bytes_count += ( _w.recurrent_transfer_base_size + _w.recurrent_transfer_memo_char_size * op.memo.size() ) * lifetime;
    }
    execution_time_count += _e.recurrent_transfer_base_time
      + _e.recurrent_transfer_processing_time * op.executions;
    market_op_count++;
  }

  void operator()( const witness_block_approve_operation& op )const
  {
  }

  struct nft_action_count_visitor
  {
    typedef void result_type;

    const count_operation_visitor& _op;

    void operator()( const nft_mint& a )const
    {
      // the NFT stays forever; its copies get no object here, and the license is kept as a hash,
      // so the state does not depend on the number of copies or on the length of the license
      _op.state_bytes_count += _op._w.nft_mint_base_size
        + _op._w.nft_mint_char_size * int64_t( a.permlink.size() );
      _op.execution_time_count += _op._e.nft_mint_time
        + _op._e.nft_mint_license_byte_time * int64_t( a.license.size() );
    }
    void operator()( const nft_list& a )const
    {
      // the first offer of a copy creates its object; when it exists already, the differential
      // usage (count_differential_operation_visitor) takes that state back. The offer of the
      // reserve (copy 0) only changes fields of the NFT.
      if( a.edition != 0 )
        _op.state_bytes_count += _op._w.nft_edition_size;
      _op.execution_time_count += _op._e.nft_list_time;
    }
    void operator()( const nft_unlist& )const
    {
      _op.execution_time_count += _op._e.nft_unlist_time;
    }
    void operator()( const nft_buy& a )const
    {
      // moves liquid funds between accounts like a transfer does; a sale from the reserve (copy 0)
      // also creates the object of the copy it gives
      if( a.edition == 0 )
        _op.state_bytes_count += _op._w.nft_edition_size;
      _op.execution_time_count += _op._e.nft_buy_time;
      _op.market_op_count++;
    }
    void operator()( const nft_transfer& )const
    {
      // like nft_list: the first move of a copy creates its object
      _op.state_bytes_count += _op._w.nft_edition_size;
      _op.execution_time_count += _op._e.nft_transfer_time;
    }
  };

  void operator()( const nft_operation& op )const
  {
    op.action.visit( nft_action_count_visitor{ *this } );
  }

  // Time critical or simply operations that were outdated when RC was started in HF20 - no extra cost
  void operator()( const recover_account_operation& op) const
  {
    subsidized_op = 1 == ( op.new_owner_authority.account_auths.size() + op.new_owner_authority.key_auths.size() );
    subsidized_signatures = 2; //needs recent and new signature
    //note: multisig stolen accounts are not subsidized, circumventing cost of setting up
    //new multisig is also not allowed, in other words only replacing single stolen key
    //with new single key or account authority is subsidized

    //cost still calculated for case when it is not subsidized
    //NOTE: differential usage (see count_differential_operation_visitor)
    state_bytes_count += get_authority_dynamic_size( op.new_owner_authority ) + _w.owner_authority_history_object_size;
    execution_time_count += _e.recover_account_time;
  }

  void operator()( const delegate_rc_operation& op ) const
  {
    if( op.max_rc != 0 )
      state_bytes_count += _w.delegate_rc_base_size * op.delegatees.size();
    execution_time_count += _e.delegate_rc_time;
  }

  // Time critical or simply operations that were outdated when RC was started in HF20 - no extra cost
  void operator()( const pow_operation& ) const {}
  void operator()( const pow2_operation& ) const {}
  void operator()( const set_reset_account_operation& ) const {}

  // Virtual Ops (their costs, be it hived or HM, should be added to operations that spawn them)
  void operator()( const virtual_operation& ) const {}

  // TODO:
  // Should following ops be market ops?
  // withdraw_vesting, convert, collateralized_convert, set_withdraw_vesting_route, limit_order_create2
  // escrow_transfer, escrow_dispute, escrow_release, escrow_approve,
  // transfer_to_savings, transfer_from_savings, cancel_transfer_from_savings,
  // claim_reward_balance, delegate_vesting_shares
};

void count_resources(
  const signed_transaction& tx,
  const size_t size,
  count_resources_result& result,
  const fc::time_point_sec now,
  bool price_custom_data_by_length,
  uint32_t delegation_return_period,
  bool price_blacklist_names
)
{
  resource_credits::count_resources( tx, size, result, now, price_custom_data_by_length, delegation_return_period, price_blacklist_names );
}

void resource_credits::count_resources(
  const signed_transaction& tx,
  const size_t size,
  count_resources_result& result,
  const fc::time_point_sec now,
  bool price_custom_data_by_length,
  uint32_t delegation_return_period,
  bool price_blacklist_names
  )
{
  static const state_object_size_info size_info;
  static const operation_exec_info exec_info;
  const int64_t tx_size = int64_t( size );
  count_operation_visitor vtor( size_info, exec_info, now, price_custom_data_by_length, delegation_return_period, price_blacklist_names );

  for( const operation& op : tx.operations )
  {
    op.visit( vtor );
  }

  auto prevent_negative = []( count_resources_result& result )
  {
    for( auto& usage : result )
      if( usage < 0 )
        usage = 0;
  };

  if( vtor.subsidized_op && tx.operations.size() == 1 && tx.signatures.size() <= vtor.subsidized_signatures )
  {
    // transactions with single subsidized operation with normal amount of signatures are free
    // (for now just account recovery operation, but we might have more in the future)
    prevent_negative( result );
    return;
  }
  
  result[ resource_history_bytes ] += tx_size;

  result[ resource_new_accounts ] += vtor.new_account_op_count;

  if( vtor.market_op_count > 0 )
    result[ resource_market_bytes ] += tx_size;

  uint32_t expiration_hours = ( tx.expiration.sec_since_epoch() - now.sec_since_epoch() + 3600 - 1 ) / 3600;
  result[ resource_state_bytes ] += vtor.state_bytes_count
    + size_info.transaction_base_size * expiration_hours;
  //we could also charge for data stored in full_transaction, but its lifetime is not that long and
  //it is not state data

  result[ resource_execution_time ] += vtor.execution_time_count
    + exec_info.transaction_time + exec_info.verify_authority_time * tx.signatures.size();

  prevent_negative( result );
}

template< typename OpType >
void count_resources(
  const OpType& op,
  count_resources_result& result,
  const fc::time_point_sec now )
{
  resource_credits::count_resources( op, result, now );
}

template< typename OpType >
void resource_credits::count_resources(
  const OpType& op,
  count_resources_result& result,
  const fc::time_point_sec now
)
{
  //this version is to be called for custom operations on top of (actually before) count_resources
  //for signed_transaction, where general cost of custom operation is collected (along with cost of
  //transaction etc.); here we supplement that cost for concrete custom operations that are handled
  //inside hived plugin(s);
  static const state_object_size_info size_info;
  static const operation_exec_info exec_info;
  count_operation_visitor vtor( size_info, exec_info, now );

  op.visit( vtor );

  result[ resource_new_accounts ] += vtor.new_account_op_count;
  FC_ASSERT( vtor.market_op_count == 0 );
    //in case some custom operation is tagged as market, we'd probably have to mark all custom ops like that
  result[ resource_state_bytes ] += vtor.state_bytes_count;
  result[ resource_execution_time ] += vtor.execution_time_count;
}

template
void count_resources< hive::protocol::rc_custom_operation >( const hive::protocol::rc_custom_operation& op, count_resources_result& result, const fc::time_point_sec now );

template
void resource_credits::count_resources< hive::protocol::rc_custom_operation >( const hive::protocol::rc_custom_operation& op, count_resources_result& result, const fc::time_point_sec now );

void resource_credits::handle_custom_op_usage( const hive::protocol::rc_custom_operation& op, const fc::time_point_sec now )
{
  count_resources_result extra_usage;
  resource_credits::count_resources( op, extra_usage, now );
  for( int i = 0; i < HIVE_RC_NUM_RESOURCE_TYPES; ++i )
    tx_info.usage[i] += extra_usage[i];
}

} } // hive::chain
