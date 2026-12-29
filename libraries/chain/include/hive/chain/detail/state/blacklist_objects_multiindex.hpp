#pragma once
#include <hive/chain/detail/state/blacklist_objects.hpp>

namespace hive { namespace chain {

  struct by_witness_blacklist_account {};
  struct by_account_blacklist_counted {};

  typedef multi_index_container<
    blacklist_entry_object,
    indexed_by<
      ordered_unique< tag< by_id >,
        const_mem_fun< blacklist_entry_object, blacklist_entry_object::id_type, &blacklist_entry_object::get_id > >,
      ordered_unique< tag< by_witness_blacklist_account >,
        composite_key< blacklist_entry_object,
          const_mem_fun< blacklist_entry_object, witness_id_type, &blacklist_entry_object::get_witness >,
          const_mem_fun< blacklist_entry_object, blacklist_type, &blacklist_entry_object::get_blacklist >,
          const_mem_fun< blacklist_entry_object, account_id_type, &blacklist_entry_object::get_account >
        >
      >,
      ordered_unique< tag< by_account_blacklist_counted >,
        composite_key< blacklist_entry_object,
          const_mem_fun< blacklist_entry_object, account_id_type, &blacklist_entry_object::get_account >,
          const_mem_fun< blacklist_entry_object, blacklist_type, &blacklist_entry_object::get_blacklist >,
          const_mem_fun< blacklist_entry_object, time_point_sec, &blacklist_entry_object::get_counted_until >, // those that count now first
          const_mem_fun< blacklist_entry_object, witness_id_type, &blacklist_entry_object::get_witness >
        >,
        composite_key_compare< std::less< account_id_type >, std::less< blacklist_type >, std::greater< time_point_sec >, std::less< witness_id_type > >
      >
    >,
    multi_index_allocator< blacklist_entry_object >
  > blacklist_entry_index;

  struct by_blacklist_account {};
  struct by_grace_end {};

  typedef multi_index_container<
    account_restriction_object,
    indexed_by<
      ordered_unique< tag< by_id >,
        const_mem_fun< account_restriction_object, account_restriction_object::id_type, &account_restriction_object::get_id > >,
      ordered_unique< tag< by_blacklist_account >,
        composite_key< account_restriction_object,
          const_mem_fun< account_restriction_object, blacklist_type, &account_restriction_object::get_blacklist >,
          const_mem_fun< account_restriction_object, account_id_type, &account_restriction_object::get_account >
        >
      >,
      ordered_unique< tag< by_grace_end >,
        composite_key< account_restriction_object,
          const_mem_fun< account_restriction_object, time_point_sec, &account_restriction_object::get_grace_end >,
          const_mem_fun< account_restriction_object, account_restriction_object::id_type, &account_restriction_object::get_id >
        >
      >
    >,
    multi_index_allocator< account_restriction_object >
  > account_restriction_index;

  typedef multi_index_container<
    blacklist_witnesses_object,
    indexed_by<
      ordered_unique< tag< by_id >,
        const_mem_fun< blacklist_witnesses_object, blacklist_witnesses_object::id_type, &blacklist_witnesses_object::get_id > >
    >,
    multi_index_allocator< blacklist_witnesses_object >
  > blacklist_witnesses_index;

} } // hive::chain

CHAINBASE_SET_INDEX_TYPE( hive::chain::blacklist_entry_object, hive::chain::blacklist_entry_index )
CHAINBASE_SET_INDEX_TYPE( hive::chain::account_restriction_object, hive::chain::account_restriction_index )
CHAINBASE_SET_INDEX_TYPE( hive::chain::blacklist_witnesses_object, hive::chain::blacklist_witnesses_index )
