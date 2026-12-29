#include <hive/chain/util/dhf_processor.hpp>
#include <hive/chain/database_virtual_operations.hpp>
#include <hive/chain/notifications.hpp>
#include <hive/chain/detail/state/global_property_object_multiindex.hpp>
#include <hive/chain/detail/state/feed_history_object.hpp>
#include <hive/chain/detail/state/blacklist_objects.hpp>

namespace hive { namespace chain {

using hive::protocol::dhf_conversion_operation;
using hive::protocol::dhf_funding_operation;
using hive::protocol::operation;

using hive::chain::proposal_object;
using hive::chain::by_start_date;
using hive::chain::by_end_date;
using hive::chain::proposal_index;
using hive::chain::proposal_id_type;
using hive::chain::proposal_vote_index;
using hive::chain::by_proposal_voter;
using hive::protocol::proposal_pay_operation;
using hive::chain::dhf_helper;
using hive::chain::dynamic_global_property_object;
using hive::chain::block_notification;

const std::string dhf_processor::removing_name = "dhf_processor_remove";
const std::string dhf_processor::calculating_name = "dhf_processor_calculate";

bool dhf_processor::is_maintenance_period( const time_point_sec& head_time ) const
{
  auto due_time = db.get_dynamic_global_properties().get_next_maintenance_time();
  return due_time <= head_time;
}

bool dhf_processor::is_daily_maintenance_period( const time_point_sec& head_time ) const
{
  /// No DHF conversion until HF24 !
  if( !db.has_hardfork( HIVE_HARDFORK_1_24 ) )
    return false;
  auto due_time = db.get_dynamic_global_properties().get_next_daily_maintenance_time();
  return due_time <= head_time;
}

void dhf_processor::remove_proposals( const time_point_sec& head_time )
{
  auto& byEndDateIdx = db.get_index< proposal_index, by_end_date >();
  auto& byVoterIdx = db.get_index< proposal_vote_index, by_proposal_voter >();

  auto end = byEndDateIdx.upper_bound( head_time );
  auto itr = byEndDateIdx.begin();

  remove_guard obj_perf( db.get_remove_threshold() );

  while( itr != end )
  {
    const auto& proposal = *itr;
    ++itr;
    /*
      It was decided that automatic removing of old proposals is to be blocked in order to allow looking for
      expired proposals (by API call `list_proposals` with `expired` flag). Maybe in the future removing will be re-enabled.
      For now proposals can be removed only by explicit call of `remove_proposal_operation` - that operation removes some
      data and if threshold is reached, remaining proposals are marked as `removed` and are removed in regular per-block
      cycles here.
    */
    if( proposal.removed )
      dhf_helper::remove_proposal( proposal, byVoterIdx, db, obj_perf );
    if( obj_perf.done() )
      break;
  }
}

void dhf_processor::find_proposals( const time_point_sec& head_time, t_proposals& active_proposals, t_proposals& no_active_yet_proposals )
{
  const auto& pidx = db.get_index< proposal_index >().indices().get< by_start_date >();

  FC_TODO("avoid scanning all proposals by use of end_date index, don't list future proposals - use index directly");
  std::for_each( pidx.begin(), pidx.upper_bound( head_time ), [&]( auto& proposal )
  {
    if( head_time >= proposal.start_date && head_time <= proposal.end_date )
      active_proposals.emplace_back( proposal );
  } );

  std::for_each( pidx.upper_bound( head_time ), pidx.end(), [&]( auto& proposal )
  {
    no_active_yet_proposals.emplace_back( proposal );
  } );
}

uint64_t dhf_processor::calculate_votes( uint32_t pid )
{
  uint64_t ret = 0;

  const auto& pvidx = db.get_index< proposal_vote_index >().indices().get< by_proposal_voter >();
  auto found = pvidx.find( pid );

  while( found != pvidx.end() && found->proposal_id == pid )
  {
    const auto& _voter = db.get_account( found->voter );

    //If _voter has set proxy, then his votes aren't taken into consideration; the same applies to votes (own and
    //proxied ones) of an account that is on the vote blacklist of the witnesses
    if( !_voter.has_proxy() && !db.is_restricted( _voter, blacklist_type::vote ) )
    {
      auto sum = _voter.get_governance_vote_power();
      ret += sum.value;
    }

    ++found;
  }

  return ret;
}

void dhf_processor::calculate_votes( const t_proposals& proposals )
{
  for( auto& item : proposals )
  {
    const proposal_object& _item = item;
    auto total_votes = calculate_votes( _item.proposal_id );

    db.modify( _item, [&]( auto& proposal )
    {
      proposal.total_votes = total_votes;
    } );
  }
}

void dhf_processor::sort_by_votes( t_proposals& proposals )
{
  std::sort( proposals.begin(), proposals.end(), []( const proposal_object& a, const proposal_object& b )
  {
    if (a.total_votes == b.total_votes)
    {
      return a.proposal_id < b.proposal_id;
    }
    return a.total_votes > b.total_votes;
  } );
}

const PXS_asset& dhf_processor::get_treasury_fund() const
{
  auto& treasury_account = db.get_treasury();

  return treasury_account.get_pxs_balance();
}

PXS_asset dhf_processor::calculate_maintenance_budget( const time_point_sec& head_time )
{
  //Get funds from 'treasury' account ( treasury_fund )
  PXS_asset treasury_fund = get_treasury_fund();

  //Calculate budget for given maintenance period
  uint32_t passed_time_seconds = ( head_time - db.get_dynamic_global_properties().get_last_budget_time() ).to_seconds();

  //Calculate daily_budget_limit
  int64_t daily_budget_limit = treasury_fund.amount.value / total_amount_divider;

  daily_budget_limit = fc::uint128_to_uint64( ( uint128_t( passed_time_seconds ) * daily_budget_limit ) / daily_seconds );

  return PXS_asset( daily_budget_limit );
}

void dhf_processor::transfer_payments( const time_point_sec& head_time, PXS_asset& maintenance_budget_limit, const t_proposals& proposals )
{
  if( maintenance_budget_limit.amount.value == 0 )
    return;

  const auto& treasury_account = db.get_treasury();

  uint32_t passed_time_seconds = ( head_time - db.get_dynamic_global_properties().get_last_budget_time() ).to_seconds();

  auto processing = [this, &treasury_account]( const proposal_object& _item, const PXS_asset& payment )
  {
    const auto& receiver_account = db.get_account( _item.receiver );

    operation vop = proposal_pay_operation( _item.proposal_id, _item.receiver, db.get_treasury_name(), payment );
    /// Push vop to be recorded by other parts (like AH plugin etc.)
    push_virtual_operation( db, vop);
    /// Virtual ops have no evaluators, so operation must be immediately "evaluated"
    temp_PXS_balance transfer;
    db.adjust_balance( treasury_account, transfer, -payment );
    db.adjust_balance( receiver_account, transfer, payment );
  };

  //HF32: every payment is cut like PXS paid to authors, in full up to PIXA_PXS_START_PERCENT_HF32 of debt ratio and
  //nothing from PIXA_PXS_STOP_PERCENT_HF32. The part that is not paid stays in the treasury and is not paid later.
  const bool reduce_payments = db.has_hardfork( HIVE_HARDFORK_1_32_CONVERSION_LIMITS );
  const uint16_t payment_rate = reduce_payments ? db.get_dynamic_global_properties().get_pxs_print_rate() : HIVE_100_PERCENT;
  auto pay = [&]( const proposal_object& _item, const PXS_asset& payment )
  {
    if( !reduce_payments )
    {
      processing( _item, payment );
      return;
    }
    const PXS_asset reduced( fc::uint128_to_int64( ( uint128_t( payment.amount.value ) * payment_rate ) / HIVE_100_PERCENT ) );
    if( reduced.amount.value > 0 )
      processing( _item, reduced );
  };

  for( auto& item : proposals )
  {
    const proposal_object& _item = item;

    //Proposals without any votes shouldn't be treated as active
    if( _item.total_votes == 0 )
      break;

    PXS_asset period_pay;
    if( db.has_hardfork(HIVE_HARDFORK_1_30_PROPOSAL_PAY) )
    {
      // Each maintenance period used to pay floor( elapsed * daily_pay / 86400 ) on its own, so the
      // part below 0.001 PXS was discarded every hour. A proposal paying less than 0.024 PXS a day
      // therefore received exactly nothing, for ever. Pay the difference of two running totals
      // measured from the proposal's start instead: the remainder carries across periods and the
      // receiver gets the exact amount due. Both totals derive only from chain state
      // (start_date, daily_pay, last_budget_time, head_time), so every node computes the same value
      // on replay and across forks.
      const uint128_t rate = uint128_t( uint64_t( _item.daily_pay.amount.value ) );
      const time_point_sec from = std::max( db.get_dynamic_global_properties().get_last_budget_time(), _item.start_date );
      const uint64_t elapsed_now = head_time > _item.start_date ? uint64_t( ( head_time - _item.start_date ).to_seconds() ) : 0;
      const uint64_t elapsed_prev = from > _item.start_date ? uint64_t( ( from - _item.start_date ).to_seconds() ) : 0;
      const uint64_t paid_now = fc::uint128_to_uint64( ( uint128_t( elapsed_now ) * rate ) / uint64_t( daily_seconds ) );
      const uint64_t paid_prev = fc::uint128_to_uint64( ( uint128_t( elapsed_prev ) * rate ) / uint64_t( daily_seconds ) );
      period_pay = PXS_asset( paid_now > paid_prev ? int64_t( paid_now - paid_prev ) : 0 );
    }
    else if( db.has_hardfork(HIVE_HARDFORK_1_25) )
    {
      period_pay = passed_time_seconds * _item.daily_pay / daily_seconds;
    }
    else
    {
      uint128_t ratio = ( passed_time_seconds * HIVE_100_PERCENT ) / daily_seconds;
      period_pay = PXS_asset( fc::uint128_to_int64( ratio * _item.daily_pay.amount.value ) / HIVE_100_PERCENT );
    }

    if( period_pay >= maintenance_budget_limit )
    {
      pay( _item, maintenance_budget_limit );
      break;
    }
    else
    {
      pay( _item, period_pay );
      maintenance_budget_limit -= period_pay;
    }
  }
}

void dhf_processor::update_settings( const time_point_sec& head_time )
{
  db.modify( db.get_dynamic_global_properties(), [&]( dynamic_global_property_object& _dgpo )
  {
    //shifting from current time instead of proper maintenance time causes drift
    //when maintenance block was missed, but the fix is problematic - see MR!168 for details
    _dgpo.set_next_maintenance_time( head_time, HIVE_PROPOSAL_MAINTENANCE_PERIOD );
  } );
}

void dhf_processor::remove_old_proposals( const block_notification& note )
{
  auto head_time = note.get_block_timestamp();

  if( db.get_benchmark_dumper().is_enabled() )
    db.get_benchmark_dumper().begin();

  remove_proposals( head_time );

  if( db.get_benchmark_dumper().is_enabled() ) //we can't count it per proposal so it belongs to block context measurements
    db.get_benchmark_dumper().end( "block", dhf_processor::removing_name );
}

void dhf_processor::make_payments( const block_notification& note )
{
  auto head_time = note.get_block_timestamp();

  //Check maintenance period
  if( !is_maintenance_period( head_time ) )
    return;

  if( db.get_benchmark_dumper().is_enabled() )
    db.get_benchmark_dumper().begin();

  t_proposals active_proposals;
  t_proposals no_active_yet_proposals;

  //Find all active proposals, where actual_time >= start_date and actual_time <= end_date
  find_proposals( head_time, active_proposals, no_active_yet_proposals );
  if( active_proposals.empty() )
  {
    calculate_votes( no_active_yet_proposals );

    //Set `new maintenance time` and `last budget time`
    update_settings( head_time );

    if( db.get_benchmark_dumper().is_enabled() ) //we can't count it per proposal so it belongs to block context measurements
      db.get_benchmark_dumper().end( "block", dhf_processor::calculating_name );
    return;
  }

  //Calculate total_votes for every active proposal
  calculate_votes( active_proposals );

  //Calculate total_votes for every proposal that isn't active yet. It's only for presentation/statistics
  calculate_votes( no_active_yet_proposals );

  //Sort all active proposals by total_votes
  sort_by_votes( active_proposals );

  //Calculate budget for given maintenance period
  PXS_asset maintenance_budget_limit = calculate_maintenance_budget( head_time );

  //Execute transfer for every active proposal
  transfer_payments( head_time, maintenance_budget_limit, active_proposals );

  //Set `new maintenance time` and `last budget time`
  update_settings( head_time );

  if( db.get_benchmark_dumper().is_enabled() ) //we can't count it per proposal so it belongs to block context measurements
    db.get_benchmark_dumper().end( "block", dhf_processor::calculating_name );
}

const std::string& dhf_processor::get_removing_name()
{
  return removing_name;
}

const std::string& dhf_processor::get_calculating_name()
{
  return calculating_name;
}

void dhf_processor::run( const block_notification& note )
{
  remove_old_proposals( note );
  record_funding( note );
  convert_funds( note );
  make_payments( note );
}

void dhf_processor::record_funding( const block_notification& note )
{
  if( !is_maintenance_period( note.get_block_timestamp() ) )
    return;

  const auto& props = db.get_dynamic_global_properties();

  if( props.get_dhf_interval_ledger().amount.value <= 0 )
    return;

  operation vop = dhf_funding_operation( db.get_treasury_name(), props.get_dhf_interval_ledger() );
  push_virtual_operation( db, vop );

  db.modify( props, []( dynamic_global_property_object& dgpo )
  {
    dgpo.clear_dhf_interval_ledger();
  } );
}

void dhf_processor::convert_funds( const block_notification& note )
{
  auto block_ts = note.get_block_timestamp();
  if( !is_daily_maintenance_period( block_ts ))
    return;

  const auto& dgpo = db.get_dynamic_global_properties();
  db.modify( dgpo, [&]( dynamic_global_property_object& _dgpo )
  {
    //shifting from current time instead of proper maintenance time causes drift
    //when maintenance block was missed, but the fix is problematic - see MR!168 for details
    _dgpo.set_next_daily_maintenance_time( block_ts, HIVE_DAILY_PROPOSAL_MAINTENANCE_PERIOD );
  } );

  const auto& treasury_account = db.get_treasury();
  if( treasury_account.get_pixa_balance().amount == 0 )
    return;

  const auto to_convert = HIVE_PROPOSAL_CONVERSION_RATE * treasury_account.get_pixa_balance() / HIVE_100_PERCENT;

  const auto& exchange_rate = db.get_pxs_price();
  FC_ASSERT( not exchange_rate.is_null() ); //current_median_history was null only until block 933600

  auto converted_pxs = to_convert * exchange_rate;
  // Don't convert if the conversion would result in an amount lower than the dust threshold
  if( converted_pxs < HIVE_MIN_PAYOUT_PXS )
    return;

  temp_PIXA_balance to_convert_balance;
  temp_PXS_balance converted_pxs_balance;
  db.adjust_balance( treasury_account, to_convert_balance, -to_convert );
  db.modify( dgpo, [&]( dynamic_global_property_object& _dgpo )
  {
    converted_pxs_balance = _dgpo.convert_PIXA_to_PXS( to_convert_balance, exchange_rate );
  } );
  db.adjust_balance( treasury_account, converted_pxs_balance, converted_pxs_balance.as_asset() );

  operation vop = dhf_conversion_operation( treasury_account.get_name(), to_convert, converted_pxs );
  push_virtual_operation( db, vop );
}

} } // namespace hive::chain
