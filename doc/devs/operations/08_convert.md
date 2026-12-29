# Convert - convert\_operation, // 8

## 1. Description

This operation instructs the blockchain to start a conversion of PXS to PIXA. The funds are deposited after 3.5 days.   

The global parameters:

- HIVE\_CONVERSION\_DELAY, default mainnet value: 3.5 days


## 2. Parameters

| Parameter name | Description | Example |                                                                                                                              
| -------------- | ----------------------------------------------------------- | ------- |
| owner          | account\_name\_type                                         |         |
| requestid = 0; | The number is given by a user. Should be unique for a user. |         |
| amount         | Amount > 0, have to be in PXS                               |         |


## 3. Authority

Active


## 4. Operation preconditions

You need:

\- your balance in PXS is equal or higher than the operation amount.

\- enough free conversion power (from hardfork 32 on, see below).

\- enough Resource Credit (RC)  to make an operation.


## 5. Impacted state

After the operation:

\- immediately after the operation, {owner} account balance in PXS is reduced by the operation amount.

\- 3.5 days after the operation, the  {owner} account balance in PIXA is increased by the operation amount exchanged on the median feed price from that moment, but never by more PIXA than were measured at the request (from hardfork 32 on, see below). Median feed price is the median of the median prices provided by the witnesses during those 3.5 days.

\- when the balance is increased, the virtual operation: fill\_convert\_request\_operation is generated. 

\- RC cost is paid by account {owner}.

## From hardfork 32

- The PXS must be worth no more than half of the free weekly conversion power of the account, so at most 5% of the value of its PXP in seven days.
- The payment is never more PIXA than were measured at the request. PXS that are not needed come back with the virtual operation convert\_request\_returned\_operation (95); amount\_in of fill\_convert\_request\_operation is then only the part that was used.
- An account on the transfer blacklist can't start a conversion. One that is waiting returns its PXS whole when its 3.5 days are over, if the account is still restricted then; otherwise it pays as usual.
- A request that still waits when hardfork 32 starts is not paid. Its PXS stay locked until its 3.5 days are over and then come back whole.

See [hf32-conversions-and-witness-lists.md](../../hf32-conversions-and-witness-lists.md).
