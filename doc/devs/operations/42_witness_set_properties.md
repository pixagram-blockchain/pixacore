# witness\_set\_properties\_operation, // 42

## 1. Description

This is an operation for witnesses.

This is one of the two operations allowing to update witness properties (see witness\_update\_operation).

The whole list of properties is available here: [witness\_parameters.md](../../witness_parameters.md).

The property keys `hbd_interest_rate` and `hbd_exchange_rate` keep Hive's names: they are data inside the signed operation. The node reports the values under Pixa's names (`pxs_interest_rate` in the witness properties, `pxs_exchange_rate` in the witness object).

## 2. Parameters

| Parameter name | Description | Example |                                                                                                                              
| -------------- | -------------------------------------------------------------------------------------------------------------- | ------------ |
| owner          | witness                                                                                                                                                                                                                             |         |
| props          | There are the following properties available in the { props}: key (mandatory: the present block signing key; the transaction is signed with it), account\_creation\_fee, account\_subsidy\_budget, account\_subsidy\_decay, maximum\_block\_size, hbd\_interest\_rate. hbd\_exchange\_rate,  url and new\_signing\_key. From hardfork 32 also: transfer\_blacklist\_add, transfer\_blacklist\_remove, vote\_blacklist\_add, vote\_blacklist\_remove |         |
| extensions     |                                                                                                                                                                                                                                     |         |

## 3. Authority

Witness signature

## 4. Operation preconditions

You need:    

\- { owner } is a witness.   

\- enough Resource Credit (RC) to make an operation.


## 5. Impacted state

After the operation:    

\- the properties are updated. When the change of a list starts or ends the restriction of an account, the virtual operation account\_restriction\_changed\_operation (96) is generated. An account is restricted as soon as 17 counting witnesses name it on the same list, and stays so while 17 witnesses name it that count now or counted within the last 7 days.    

\- RC cost is paid by { owner }.
