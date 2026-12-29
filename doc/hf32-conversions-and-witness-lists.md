# HF32: conversion limits and the witnesses' lists

Hardfork 32 (release 1.32.1) limits conversions between PIXA and PXS by the Pixa Power (PXP) of an account, ends the
creation of PXS at a lower debt ratio, and lets 17 witnesses together restrict an account. Its mainnet time is
2026-12-31 12:00 UTC (`HIVE_HARDFORK_1_32_TIME`, `libraries/protocol/hardfork.d/1_32.hf`); it is applied at the first block
at or after that time for which 17 of the 21 scheduled witnesses run 1.32 and vote for it. A node on 1.31.1 stops there.

The hardfork has the version 1.32.0; `hardfork_version_vote`, `next_hardfork` and `current_hardfork_version` use that number.
The release is 1.32.1: a node reports it as `blockchain_version`, a witness as `running_version`. There is no release 1.32.0.

Texts from before 10 December 2026 that say "hardfork 32" mean a draft that became part of hardfork 31.

## Conversions

Each account has a weekly conversion power: 10% (`PIXA_HF32_CONVERSION_POWER_PERCENT`) of the value of the PXP it can
use, in PIXA. That is own PXP, less leased out, plus borrowed, less the next step of a power down.

| | `convert_operation` (PXS to PIXA) | `collateralized_convert_operation` (PIXA to PXS) |
|---|---|---|
| Power used | twice the value of the PXS (`PIXA_HF32_CONVERSION_OUT_COST`) | the value of the new PXS |
| At most in seven days | 5% of the PXP value | 10% of the PXP value |
| Other conditions | none | the account's own PXP (leased out included, borrowed not) stay worth more than the PXS it holds, the new ones included; the debt ratio is under 15% and stays there |
| Pays | after 3.5 days, at the median price, never more PIXA than were measured at the request; PXS that are not needed come back | PXS at once, the rest as before |

There is no bar that fills up. `conversion_power_object` keeps what was used on each of the last 8 days, and the limit is
calculated from the present PXP each time: new PXP count at once, and used power returns after 7 to 8 days. With a lease the
same share of the used power moves to the borrower. Code: `libraries/chain/database_conversion_power.cpp`.

`convert_operation` requests that still wait at the hardfork are not paid. Their PXS stay locked until the normal date of
each request, 3.5 days after it was made, and then come back whole (`convert_request_returned_operation`). If the account is
on the transfer blacklist by then, they come back and are restricted like everything else it has. Collateralized requests
from before the hardfork finish as they began.

## New PXS and proposal payments

`pxs_start_percent` and `pxs_stop_percent` go from 20% and 20% to 10% and 15%. `pxs_print_rate` falls in a straight line
between them. It cuts the PXS part of author rewards, which are then paid in PIXA, and from this hardfork on the payments of
proposals as well; what is not paid stays in the treasury. The haircut stays at 30%.

## The two lists

A witness names accounts on a transfer blacklist and on a vote blacklist, with four new keys of
[`witness_set_properties_operation`](witness_parameters.md#transfer_blacklist_add-transfer_blacklist_remove-vote_blacklist_add-vote_blacklist_remove).

The 21 witnesses that count are those with the most votes among all that have an active signing key and at least 1% of all
PXP in votes, read once per round. An account is restricted as soon as 17 of them
(`PIXA_HF32_BLACKLIST_REQUIRED_WITNESSES`, a fixed number) name it on the same list. It stays restricted while 17 witnesses
name it that count now or counted within the last 7 days. So a witness that takes the name off ends a restriction at once
if fewer than 17 are left, and a change among the 21 ends it only after 7 days.

While exactly 17 name an account, each of them alone can free it, even for the length of one transaction. With 18 names it
takes two. To check a list, ask another node than the one that took it: a node shows a list as soon as it has received it, and
one that has lost its connections keeps it to itself.

**Transfer blacklist: no value leaves the account.** `libraries/chain/blacklist_guard.cpp` lists what stays possible;
everything else is refused, operations of later hardforks included. Possible: posting without beneficiaries, voting,
custom operations, key changes and recovery, the work of a witness, claiming rewards, own staking, power down to itself,
own savings, making a lease smaller, cancelling (orders, recurrent transfers, proposals, NFT offers), and escrows
that others opened. These things, when they had begun before the restriction,
end without paying anybody else:

| Begun before | Ends as |
|---|---|
| Withdrawal from savings to someone else | back to the sender (`fill_transfer_from_savings_operation`, `to` is the sender) |
| Open order | cancelled when another order meets it (`limit_order_cancelled_operation`); the other order goes on to the next ones in the book. A fill-or-kill order fails only if those can't fill it; then nothing happens and the restricted order stays |
| Recurrent transfer | each due payment fails (`failed_recurrent_transfer_operation`); deleted after 10 failures in a row |
| Power down with routes to others | everything goes to the account |
| PXS to PIXA conversion | when its 3.5 days are over the PXS come back whole (`convert_request_returned_operation`) |
| Escrow it opened | can't be approved any more and comes back when it is rejected or its approval deadline passes; one that both had approved can only be released back to the account |
| NFT offer, also of the reserve | stays listed, but nobody can buy it while the restriction lasts |

Not affected: beneficiaries of posts published before are still paid from the reward, and a proposal created before goes on
paying its receiver from the treasury.

**Vote blacklist: the account can't vote** on posts, witnesses or proposals, set a proxy, or lease more PXP. When the
restriction starts, its witness votes and its proxy are removed. Its proposal votes stay stored and count zero.

## New virtual operations

| Id | Operation | Fields | Note |
|---|---|---|---|
| 95 | `convert_request_returned_operation` | `owner`, `requestid`, `amount` | adds `amount` PXS to `owner`. When a conversion used only a part, it follows `fill_convert_request_operation`, whose `amount_in` is that part |
| 96 | `account_restriction_changed_operation` | `account`, `blacklist` (`transfer` or `vote`), `restricted` | moves no balance. Witness votes that end with a vote restriction have no operation of their own |

## API

`database_api` only:

- Accounts: `conversion_power_limit`, `conversion_power_used`, `conversion_power_returns`, `transfer_restricted`,
  `vote_restricted`. Witnesses: `transfer_blacklist_size`, `vote_blacklist_size`. PXS conversion requests: `max_payout`
  (missing in a request from before the hardfork).
- `get_blacklist_witnesses`, `list_witness_blacklist`, `find_account_restrictions`, `list_account_restrictions`.

A node on 1.32.1 has these fields and methods before the hardfork too. Until then nothing is limited or restricted, although
`conversion_power_limit` already has a value.

`cli_wallet`: `update_witness_blacklist`. The node it talks to needs the plugin `wallet_bridge_api`. Before the hardfork the
wallet refuses it, because the node would ignore the names.

## Upgrading a node

Every node needs release 1.32.1 before the hardfork. The release adds state objects, so a node replays its block log once
(`--force-replay`) or loads a snapshot made by the new version. The blocks before the hardfork replay as before. A node that
stopped on 1.31.1 comes back the same way. Going back to 1.31.1 is possible until the hardfork, with another replay, and not
after it. Everything that reads operations by name or number (PAF, PAFAH, Pixamind, wallets, explorers) has to know 95 and
96 before the hardfork.

## Tests

`tests/unit/tests/hf32_tests.cpp`.
