# create\_proposal\_operation, // 44

## 1. Description

There is a Decentralized Hive Fund (DHF) on the PIXA. Users may submit proposals for funding and if the proposal receives enough votes, it will be funded.

In order to create a proposal user should create a post first and then marked it asas a proposal with the operation create\_proposal\_operation. User defines when the proposal starts and ends and how many funds need to realize it.

The creating proposal costs 10 PXS and additionally 1 PXS for each day over 60 days. The fee goes back to DHF.

Every hour all active proposals are processed and taking into consideration a current number of votes payments are done. Accounts can create/remove votes anytime.

## 2. Parameters

| Parameter name | Description | Example |                                                                                                                              
| -------------- | ----------------------------------------------------------------------------------------- | ------------ |
| creator        | An account that creates the proposal                                                         |         |
| receiver       | Account to be paid if given proposal has sufficient votes                                    |         |
| start\_date    | When the proposal starts                                                                     |         |
| end\_date      | When the proposal ends                                                                       |         |
| daily\_pay     | Amount of PXS to be daily paid to the { receiver} account.                                   |         |
| subject        |  Proposal subject                                                                            |         |
| permlink       | Given link shall be a valid permlink. Must be posted by the { creator } or the { receiver }. |         |
| extensions     |  Not currently used.                                                                         |         |

## 3. Authority

Active

## 4. Operation preconditions

You need:    

\- the post should be created by { creator } or { receiver }.    

\- enough  PXS to pay the fee.    

\- enough Resource Credit (RC) to make an operation.

## 5. Impacted state

After the operation:   

\- the fee 10 PXS is charged from { creator } - when the fee is charged, the virtual operation proposal\_fee\_operation is generated.   

\- if the proposal lasts more than 60 days, the 1 PXS is charged for each day.

\- the proposal is published.

\- if the proposal receives enough votes, the { receiver } receives { daily\_pay } PXS. The {daily\_pay/24} is transferred every hour, less of it above a debt ratio of 10% and nothing from 15% (from hardfork 32 on, see below) - when it is transferred, the virtual operation: proposal\_pay is generated.

\- if the proposal doesn’t receive enough votes or a treasury account hasn't enough PXS, the {receiver} may not receive any PXS or may be paid partially.

\- RC cost is paid by { creator }.

## From hardfork 32

Payments are cut by the same rate as the PXS of authors (pxs\_print\_rate): full up to a debt ratio of 10%, falling in a straight line, nothing from 15%. What is not paid stays in the treasury and is not paid later. The virtual operation proposal\_pay\_operation holds what was paid.

An account on the transfer blacklist of 17 witnesses can't create or change a proposal; it can remove its own.

See [hf32-conversions-and-witness-lists.md](../../hf32-conversions-and-witness-lists.md).
