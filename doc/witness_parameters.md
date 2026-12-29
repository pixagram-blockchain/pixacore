# Witness Parameters

The role of a witness in the Hive blockchain network is to verify incoming transactions, produce blocks when scheduled, and partake in the Hive governance model by voting on several parameters.

These parameters control various aspects of the operation of the blockchain that are not easily defined in code at compile time. One example is the PIXA price feed that defines the conversion rate between PIXA and PXS.

Witnesses are able to use the `witness_set_properties_operation` to change witness specific properties and vote on paramters.

Unless otherwise noted, the median of the top 20 elected witnesses is used for all calculations needing the parameter.

This operation was added in Hive v0.20.0 to replace the `witness_update_operation` which was not easily extendable. While it is recommended to use `witness_set_properties_operation`, `witness_update_operation` will continue to work.

## Properties

### account_creation_fee

This is the fee in PIXA that must be paid to create an account. This field must be non-negative.

### account_subsidy_budget

The account subsidies to be added to the account subisidy per block. This is the maximum rate that accounts can be created via subsidization.
The value must be between `1` and `268435455` where `10000` is one account per block.

### account_subsidy_decay

The per block decay of the account subsidy pool. Must be between `64` and `4294967295 (2^32)` where `68719476736 (2^36)` is 100% decay per block.

Below are some example values:

| Half-Life | `account_subsidy_decay` |
|:----------|------------------------:|
| 12 Hours | 3307750 |
| 1 Day | 1653890 |
| 2 Days | 826952 |
| 3 Days | 551302 |
| 4 Days | 413477 |
| 5 Days | 330782 |
| 6 Days | 275652 |
| 1 Week | 236273 |
| 2 Weeks | 118137 |
| 3 Weeks | 78757 |
| 4 Weeks | 59068 |

A more detailed explanation of resource dynamics can be found [here](./devs/2018-08-20-resource-notes.md).

### maximum_block_size

The maximum size of a single block in bytes. The value must be not less than `65536`. The value must not be more than 2MB (`2097152`).

### hbd_interest_rate

The annual interest rate paid to PXS holders. PXS interest is compounded on balance changes, no more than once every 30 days. On Pixa the rate is fixed at 0.

The keys `hbd_interest_rate` and `hbd_exchange_rate` keep Hive's names: they are data inside the signed `witness_set_properties` operation, so renaming them would change what existing transactions mean. The node reports these values under Pixa's names (`pxs_interest_rate`, `pxs_exchange_rate`).

### hbd_exchange_rate

The exchange rate for PIXA/PXS to be used for printing PXS as rewards as well as PXS->PIXA conversions.
The actual price feed is the median of medians. Every round (21 blocks) the median exchange rate is pushed to a queue and the oldest is removed. The median value of the queue is used for any calculations.

### url

A witness published URL, usually to a public seed node they operate, or a post about their witness. The URL must not be longer than 2048 characters.

### new_signing_key

Sets the signing key for the witness, which is used to sign blocks.

### transfer_blacklist_add, transfer_blacklist_remove, vote_blacklist_add, vote_blacklist_remove

From hardfork 32 on. They add account names to, or take them off, the two lists of the witness. These are not medians: an
account is restricted while 17 of the 21 counting witnesses name it on the same list. On the transfer blacklist no value can
leave the account, on the vote blacklist it can't vote. See
[hf32-conversions-and-witness-lists.md](hf32-conversions-and-witness-lists.md).

- Like every `witness_set_properties`, the operation needs `key`, the present block signing key, and is signed with it.
- The value is a packed set of account names: the number of names as a varint, then each name as a string.
- One operation can hold 400 names per list, added and removed together. A witness can have 5,000 names on each list.
- Every name has to be an existing account. `pixa.omnibus`, `steem.dao`, `null`, `temp` and `miners` can't be added.
- A misspelt key is ignored without an error, and so are these four before hardfork 32. Read the list back with
  `database_api.list_witness_blacklist`.
