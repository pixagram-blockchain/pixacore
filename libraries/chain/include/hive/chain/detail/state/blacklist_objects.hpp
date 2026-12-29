#pragma once
#include <hive/chain/hive_fwd.hpp>
#include <hive/chain/hive_object_types.hpp>

#include <hive/protocol/config.hpp>
#include <hive/protocol/types.hpp>

#include <algorithm>

namespace hive { namespace chain {

/**
  * Blacklists of the witnesses (HF32, see database_blacklist.cpp).
  */
enum class blacklist_type : uint8_t
{
  transfer, //no value leaves the account
  vote      //the account can't vote
};

/// Name used in operations and in API ("transfer" / "vote").
const char* to_string( blacklist_type blacklist );

/**
  * One name on one blacklist of one witness, whether that witness counts at the moment or not.
  */
class blacklist_entry_object : public object< blacklist_entry_object_type, blacklist_entry_object >
{
  CHAINBASE_OBJECT( blacklist_entry_object );
public:
  template< typename Allocator >
  blacklist_entry_object( allocator< Allocator > a, uint64_t _id,
    const witness_id_type& _witness, blacklist_type _blacklist, const account_id_type& _account, bool _counts )
  : id( _id ), witness( _witness ), account( _account ), counted_until( _counts ? time_point_sec::maximum() : time_point_sec() ),
    blacklist( _blacklist )
  {}

  //witness that owns the list
  witness_id_type get_witness() const { return witness; }
  //account that the witness named
  account_id_type get_account() const { return account; }
  //which of the two lists it is
  blacklist_type get_blacklist() const { return blacklist; }

  //moment when the witness stopped to be one of the counting ones with this name on its list
  //(maximum while it is one of them, 0 when it never was)
  time_point_sec get_counted_until() const { return counted_until; }
  //tells if the name counts now
  bool counts() const { return counted_until == time_point_sec::maximum(); }

  void start_counting() { counted_until = time_point_sec::maximum(); }
  void stop_counting( const time_point_sec& now ) { counted_until = now; }

private:
  witness_id_type witness;
  account_id_type account;
  time_point_sec  counted_until;
  blacklist_type  blacklist = blacklist_type::transfer;

  CHAINBASE_UNPACK_CONSTRUCTOR( blacklist_entry_object );
};

/**
  * What the counting witnesses say about one account on one blacklist. The object exists while at least one
  * counting witness names the account, or while the account is restricted.
  */
class account_restriction_object : public object< account_restriction_object_type, account_restriction_object >
{
  CHAINBASE_OBJECT( account_restriction_object );
public:
  template< typename Allocator >
  account_restriction_object( allocator< Allocator > a, uint64_t _id,
    const account_id_type& _account, blacklist_type _blacklist )
  : id( _id ), account( _account ), blacklist( _blacklist )
  {}

  account_id_type get_account() const { return account; }
  blacklist_type get_blacklist() const { return blacklist; }

  //number of counting witnesses that name the account now
  uint8_t get_count() const { return count; }
  //tells if there are enough of them to restrict the account
  bool has_majority() const { return count >= PIXA_HF32_BLACKLIST_REQUIRED_WITNESSES; }
  //tells if the account is restricted (with majority or during grace period)
  bool is_restricted() const { return restricted; }

  //when there is no majority: end of the additional time the restriction lasts because the counting witnesses changed
  //(maximum when there is majority)
  time_point_sec get_grace_end() const { return grace_end; }

  void add_witness() { ++count; }
  void remove_witness()
  {
    FC_ASSERT( count > 0 && "account_restriction_count", "No counting witness names the account" );
    --count;
  }

  void start() { restricted = true; grace_end = time_point_sec::maximum(); }
  void end() { restricted = false; grace_end = time_point_sec::maximum(); }
  void set_grace_end( const time_point_sec& _grace_end ) { grace_end = _grace_end; }

private:
  account_id_type account;
  time_point_sec  grace_end = time_point_sec::maximum();
  blacklist_type  blacklist = blacklist_type::transfer;
  uint8_t         count = 0;
  bool            restricted = false;

  CHAINBASE_UNPACK_CONSTRUCTOR( account_restriction_object );
};

/**
  * The witnesses whose blacklists count, ordered by votes. Read once per round (single object, created with HF32).
  */
class blacklist_witnesses_object : public object< blacklist_witnesses_object_type, blacklist_witnesses_object >
{
  CHAINBASE_OBJECT( blacklist_witnesses_object );
public:
  CHAINBASE_DEFAULT_CONSTRUCTOR( blacklist_witnesses_object )

  bool contains( const account_name_type& witness ) const
  {
    return std::find( witnesses.begin(), witnesses.begin() + size, witness ) != witnesses.begin() + size;
  }

  fc::array< account_name_type, PIXA_HF32_BLACKLIST_COUNTING_WITNESSES > witnesses;
  uint8_t size = 0;
};

} } // hive::chain

FC_REFLECT_ENUM( hive::chain::blacklist_type, (transfer)(vote) )
FC_REFLECT( hive::chain::blacklist_entry_object, (id)(witness)(account)(counted_until)(blacklist) )
FC_REFLECT( hive::chain::account_restriction_object, (id)(account)(grace_end)(blacklist)(count)(restricted) )
FC_REFLECT( hive::chain::blacklist_witnesses_object, (id)(witnesses)(size) )
