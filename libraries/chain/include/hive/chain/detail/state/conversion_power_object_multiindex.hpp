#pragma once
#include <hive/chain/detail/state/conversion_power_object.hpp>

namespace hive { namespace chain {

  struct by_account;
  struct by_last_day {};

  typedef multi_index_container<
    conversion_power_object,
    indexed_by<
      ordered_unique< tag< by_id >,
        const_mem_fun< conversion_power_object, conversion_power_object::id_type, &conversion_power_object::get_id > >,
      ordered_unique< tag< by_account >,
        const_mem_fun< conversion_power_object, account_id_type, &conversion_power_object::get_account > >,
      ordered_unique< tag< by_last_day >,
        composite_key< conversion_power_object,
          const_mem_fun< conversion_power_object, uint32_t, &conversion_power_object::get_last_day >,
          const_mem_fun< conversion_power_object, conversion_power_object::id_type, &conversion_power_object::get_id >
        >
      >
    >,
    multi_index_allocator< conversion_power_object >
  > conversion_power_index;

} } // hive::chain

CHAINBASE_SET_INDEX_TYPE( hive::chain::conversion_power_object, hive::chain::conversion_power_index )
