/*
 * Copyright (c) 2020-2026 Hive blockchain community contributors.
 * Hive is a decentralized, open-source blockchain project maintained by its community.
 *
 * Copyright (c) 2016 Steemit, Inc., and contributors.
 */
#pragma once
#include <hive/protocol/types.hpp>
#include <hive/protocol/hardfork.hpp>
#include <hive/protocol/testnet_blockchain_configuration.hpp>

#include <algorithm>
#include <limits>

// WARNING!
// Every symbol defined here needs to be handled appropriately in get_config.cpp
// This is checked by get_config_check.sh called from Dockerfile

#define __HIVE_START_PROTOCOL_DEFINITIONS__

#define HIVE_DEFAULT_HF_9_COMPROMISED_ACCOUNTS_PUBLIC_KEY_STR "PIX7sw22HqsXbz7D2CmJfmMwt9rimtk518dRzsR1f8Cgw52dQR1pR"

#ifdef USE_ALTERNATE_CHAIN_ID

using namespace hive::protocol::testnet_blockchain_configuration;

/// Testnet or mirror net
#define HIVE_INIT_PRIVATE_KEY                 (configuration_data.get_initminer_private_key())
#define HIVE_INIT_PUBLIC_KEY_STR              (std::string(configuration_data.get_initminer_public_key()))

#define HIVE_HF_9_COMPROMISED_ACCOUNTS_PUBLIC_KEY_STR (configuration_data.get_HF9_compromised_accounts_key())

#define HIVE_MIN_ROOT_COMMENT_INTERVAL        (configuration_data.min_root_comment_interval) // 5 minutes
#define HIVE_MIN_REPLY_INTERVAL               (configuration_data.min_reply_interval) // 3 seconds
#define HIVE_MIN_COMMENT_EDIT_INTERVAL        (configuration_data.min_comment_edit_interval) // 3 seconds

#define HIVE_INIT_SUPPLY                      (configuration_data.get_init_pixa_supply().get_amount())
#define HIVE_PXS_INIT_SUPPLY                  (configuration_data.get_init_pxs_supply().get_amount())
#define HIVE_INITIAL_VESTING                  (configuration_data.get_initial_vesting().get_amount())
#define HIVE_INITIAL_VESTING_PRICE            (configuration_data.get_initial_vesting_price())

#else

/// Mainnet
#define HIVE_INIT_PUBLIC_KEY_STR              "PIX7J9nSaLkdSgcXufXmdn8Gm686rhbt9P8nJDzpePykUHSqZmw7Y"
#define HIVE_HF_9_COMPROMISED_ACCOUNTS_PUBLIC_KEY_STR HIVE_DEFAULT_HF_9_COMPROMISED_ACCOUNTS_PUBLIC_KEY_STR

#define HIVE_MIN_ROOT_COMMENT_INTERVAL        (fc::seconds(60*5)) // 5 minutes
#define HIVE_MIN_REPLY_INTERVAL               (fc::seconds(3)) // 3 seconds
#define HIVE_MIN_COMMENT_EDIT_INTERVAL        (fc::seconds(3)) // 3 seconds

#define HIVE_INIT_SUPPLY                      int64_t(0)
#define HIVE_PXS_INIT_SUPPLY                  int64_t(0)
// 1:1 in display units: VEST_asset(1000) raw = 0.001000 VESTS, PIXA_asset(1) raw = 0.001 PIXA.
// Multiplication: amount_VESTS * 1 / 1000 yields raw PIXA = display PIXA = display VESTS.
#define HIVE_INITIAL_VESTING_PRICE            (hive::protocol::VEST_price( 1000, 1 ))

#endif /// USE_ALTERNATE_CHAIN_ID

#define HIVE_INIT_PUBLIC_KEY (hive::protocol::public_key_type(HIVE_INIT_PUBLIC_KEY_STR))

#define HIVE_BLOCK_INTERVAL                   3
#define HIVE_BLOCKS_PER_YEAR                  (365*24*60*60/HIVE_BLOCK_INTERVAL)
#define HIVE_BLOCKS_PER_DAY                   (24*60*60/HIVE_BLOCK_INTERVAL)
#define HIVE_BLOCKS_PER_HOUR                  (60*60/HIVE_BLOCK_INTERVAL)
#define HIVE_START_VESTING_BLOCK              (HIVE_BLOCKS_PER_DAY * 7)

#define HIVE_MAX_WITNESSES                    21

#ifdef IS_TEST_NET

#define HIVE_BLOCKCHAIN_VERSION             ( version(1, 32, 1) )

#define OLD_CHAIN_ID                          (fc::sha256::hash("testnet"))
#define HIVE_CHAIN_ID                         (fc::sha256::hash("testnet"))

#define HIVE_GENESIS_TIME                     (fc::time_point_sec(configuration_data.get_hf_time(0, 1451606400)))
#define HIVE_MINING_TIME                      (fc::time_point_sec(1451606400)) // Friday, January 1, 2016 12:00:00 AM UTC
#define HIVE_CASHOUT_WINDOW_SECONDS           (configuration_data.get_hive_cashout_window_seconds())
#define HIVE_CASHOUT_WINDOW_SECONDS_PRE_HF12  (HIVE_CASHOUT_WINDOW_SECONDS)
#define HIVE_CASHOUT_WINDOW_SECONDS_PRE_HF17  (HIVE_CASHOUT_WINDOW_SECONDS)
#define HIVE_SECOND_CASHOUT_WINDOW            (60*60*24*3) /// 3 days
#define HIVE_MAX_CASHOUT_WINDOW_SECONDS       (60*60*24) /// 1 day
#define HIVE_UPVOTE_LOCKOUT_HF7               (fc::minutes(1))
#define HIVE_UPVOTE_LOCKOUT_SECONDS           (configuration_data.get_hive_upvote_lockout_seconds())
#define HIVE_UPVOTE_LOCKOUT_HF17              (fc::minutes(5))

#define HIVE_OWNER_AUTH_RECOVERY_PERIOD                   fc::seconds(60)
#define HIVE_ACCOUNT_RECOVERY_REQUEST_EXPIRATION_PERIOD   fc::seconds(12)
#define HIVE_OWNER_UPDATE_LIMIT                           fc::seconds(configuration_data.get_hive_owner_update_limit())
#define HIVE_OWNER_AUTH_HISTORY_TRACKING_START_BLOCK_NUM  (configuration_data.get_owner_auth_history_tracking_start_block())

#define HIVE_PROPOSAL_MAINTENANCE_PERIOD          (configuration_data.get_hive_proposal_maintenance_period())
#define HIVE_PROPOSAL_MAINTENANCE_CLEANUP         (60*60*24*1) // 1 day
#define HIVE_DAILY_PROPOSAL_MAINTENANCE_PERIOD    (60*60) /// 1 hour
#define HIVE_GOVERNANCE_VOTE_EXPIRATION_PERIOD    (fc::seconds(configuration_data.get_hive_governance_vote_expiration_period()))
#define HIVE_WITNESS_SHUTDOWN_THRESHOLD           (configuration_data.get_witness_shutdown_threshold())

#define HIVE_GLOBAL_REMOVE_THRESHOLD          20

#define HIVE_START_MINER_VOTING_BLOCK         30

#define HIVE_DELAYED_VOTING_TOTAL_INTERVAL_SECONDS (configuration_data.get_hive_delayed_voting_total_interval_seconds())
#define HIVE_DELAYED_VOTING_INTERVAL_SECONDS       (configuration_data.get_hive_delayed_voting_interval_seconds())  /// We want to have at most 30 entries in the account's delayed voting collection (similary to mainnet)

#define HIVE_REVERSE_AUCTION_WINDOW_SECONDS_HF25 (configuration_data.get_hive_reverse_auction_window_seconds())
#define HIVE_EARLY_VOTING_SECONDS_HF25           (configuration_data.get_hive_early_voting_seconds())
#define HIVE_MID_VOTING_SECONDS_HF25             (configuration_data.get_hive_mid_voting_seconds())

#define HIVE_FEED_INTERVAL_BLOCKS             (configuration_data.get_hive_feed_interval_blocks())
#define HIVE_FEED_HISTORY_WINDOW_PRE_HF_16    (24*7) /// expressed in number of intervals
#define HIVE_FEED_HISTORY_WINDOW              (12*7) /// expressed in number of intervals
#define HIVE_MAX_FEED_AGE_SECONDS             (configuration_data.get_hive_max_feed_age_seconds())
#define HIVE_MIN_FEEDS                        (HIVE_MAX_WITNESSES/3) /// protects the network from conversions before price has been established

#define HIVE_CONVERSION_DELAY_PRE_HF_16       (fc::seconds(2 * HIVE_FEED_HISTORY_WINDOW * HIVE_FEED_INTERVAL_BLOCKS * HIVE_BLOCK_INTERVAL)) //7 days conversion
#define HIVE_CONVERSION_DELAY                 (fc::seconds(HIVE_FEED_HISTORY_WINDOW * HIVE_FEED_INTERVAL_BLOCKS * HIVE_BLOCK_INTERVAL)) //3.5 day conversion
#define HIVE_COLLATERALIZED_CONVERSION_DELAY  HIVE_CONVERSION_DELAY
#define HIVE_CONVERSION_COLLATERAL_RATIO      (2 * HIVE_100_PERCENT) //has to be at least 100%
#define HIVE_COLLATERALIZED_CONVERSION_FEE    (5 * HIVE_1_PERCENT) //has to be positive

#define HIVE_SAVINGS_WITHDRAW_TIME            (fc::seconds(configuration_data.get_hive_savings_withdraw_time()))
#define HIVE_SAVINGS_WITHDRAW_REQUEST_LIMIT   100

#define HIVE_MAX_RECURRENT_TRANSFER_END_DATE   730 /// 2 years in days
#define HIVE_MAX_RECURRENT_TRANSFERS_PER_BLOCK 1000
#define HIVE_MIN_RECURRENT_TRANSFERS_RECURRENCE (configuration_data.get_hive_min_recurrent_transfers_recurrence())

#else // IS LIVE HIVE NETWORK

///////////////////////////////////////////////////////////////////////////////////////////////////
///                               LIVE HIVE NETWORK (MainNet)                                   ///
///////////////////////////////////////////////////////////////////////////////////////////////////

#ifdef USE_ALTERNATE_CHAIN_ID
  /// Mirrornet
  #define HIVE_BLOCKCHAIN_VERSION               ( version(1, 32, 1) )
  #define OLD_CHAIN_ID                          fc::sha256()
  #define HIVE_CHAIN_ID                         fc::sha256("4200000000000000000000000000000000000000000000000000000000000000")
#else
  /// Hive mainnet
  #define HIVE_BLOCKCHAIN_VERSION               ( version(1, 32, 1) )
  #define OLD_CHAIN_ID                          fc::sha256()
  #define HIVE_CHAIN_ID                         fc::sha256("706978616772616d000000000000000000000000000000000000000000000000")
#endif

#ifndef HIVE_INIT_PUBLIC_KEY_STR
# define HIVE_INIT_PUBLIC_KEY_STR              "PIX7J9nSaLkdSgcXufXmdn8Gm686rhbt9P8nJDzpePykUHSqZmw7Y"
#endif

#ifdef USE_ALTERNATE_CHAIN_ID
#define HIVE_GENESIS_TIME                     (fc::time_point_sec(configuration_data.get_hf_time(0, 1788523200)))
#else
#define HIVE_GENESIS_TIME                     (fc::time_point_sec(1788523200)) // Friday, September 4, 2026 12:00:00 PM UTC
#endif
#define HIVE_MINING_TIME                      (fc::time_point_sec(1788523200)) // Friday, September 4, 2026 12:00:00 PM UTC (same as genesis - this constant is never read by consensus code, only echoed by get_config)
#define HIVE_CASHOUT_WINDOW_SECONDS_PRE_HF12  (60*60*24)    /// 1 day
#define HIVE_CASHOUT_WINDOW_SECONDS_PRE_HF17  (60*60*12)    /// 12 hours
#define HIVE_CASHOUT_WINDOW_SECONDS           (60*60*24*7)  /// 7 days
#define HIVE_SECOND_CASHOUT_WINDOW            (60*60*24*30) /// 30 days
#define HIVE_MAX_CASHOUT_WINDOW_SECONDS       (60*60*24*14) /// 2 weeks
#define HIVE_UPVOTE_LOCKOUT_HF7               (fc::minutes(1))
#define HIVE_UPVOTE_LOCKOUT_SECONDS           (60*60*12)    /// 12 hours
#define HIVE_UPVOTE_LOCKOUT_HF17              (fc::hours(12))

#define HIVE_OWNER_AUTH_RECOVERY_PERIOD                   fc::days(30)
#define HIVE_ACCOUNT_RECOVERY_REQUEST_EXPIRATION_PERIOD   fc::days(1)
#define HIVE_OWNER_UPDATE_LIMIT                           fc::minutes(60)
#define HIVE_OWNER_AUTH_HISTORY_TRACKING_START_BLOCK_NUM  3186477

#define HIVE_PROPOSAL_MAINTENANCE_PERIOD           3600
#define HIVE_PROPOSAL_MAINTENANCE_CLEANUP          (60*60*24*1) /// 1 day
#define HIVE_DAILY_PROPOSAL_MAINTENANCE_PERIOD     HIVE_ONE_DAY_SECONDS
#define HIVE_GOVERNANCE_VOTE_EXPIRATION_PERIOD     (fc::days(365))
#define HIVE_WITNESS_SHUTDOWN_THRESHOLD            HIVE_BLOCKS_PER_DAY

#define HIVE_GLOBAL_REMOVE_THRESHOLD          200

#define HIVE_START_MINER_VOTING_BLOCK         (HIVE_BLOCKS_PER_DAY * 30)

#define HIVE_DELAYED_VOTING_TOTAL_INTERVAL_SECONDS (60*60*24*30) // 30 days
#define HIVE_DELAYED_VOTING_INTERVAL_SECONDS       (60*60*24*1)  // 1 day

#define HIVE_REVERSE_AUCTION_WINDOW_SECONDS_HF25 0              /// disabled
#define HIVE_EARLY_VOTING_SECONDS_HF25           (24 * 60 * 60) /// 24 hours
#define HIVE_MID_VOTING_SECONDS_HF25             (48 * 60 * 60) /// 48 hours

#define HIVE_FEED_INTERVAL_BLOCKS             (HIVE_BLOCKS_PER_HOUR)
#define HIVE_FEED_HISTORY_WINDOW_PRE_HF_16    (24*7) /// 7 days * 24 hours per day
#define HIVE_FEED_HISTORY_WINDOW              (12*7) // 3.5 days
#define HIVE_MAX_FEED_AGE_SECONDS             (60*60*24*7) // 7 days
#define HIVE_MIN_FEEDS                        (HIVE_MAX_WITNESSES/3) /// protects the network from conversions before price has been established

#define HIVE_CONVERSION_DELAY_PRE_HF_16       (fc::seconds(2 * HIVE_FEED_HISTORY_WINDOW * HIVE_FEED_INTERVAL_BLOCKS * HIVE_BLOCK_INTERVAL)) //7 days conversion
#define HIVE_CONVERSION_DELAY                 (fc::seconds(HIVE_FEED_HISTORY_WINDOW * HIVE_FEED_INTERVAL_BLOCKS * HIVE_BLOCK_INTERVAL)) //3.5 day conversion
#define HIVE_COLLATERALIZED_CONVERSION_DELAY  HIVE_CONVERSION_DELAY
#define HIVE_CONVERSION_COLLATERAL_RATIO      (2 * HIVE_100_PERCENT) //has to be at least 100%
#define HIVE_COLLATERALIZED_CONVERSION_FEE    (5 * HIVE_1_PERCENT) //has to be positive

#define HIVE_SAVINGS_WITHDRAW_TIME            (fc::days(3))
#define HIVE_SAVINGS_WITHDRAW_REQUEST_LIMIT   100

#define HIVE_MAX_RECURRENT_TRANSFER_END_DATE   730 /// 2 years in days
#define HIVE_MAX_RECURRENT_TRANSFERS_PER_BLOCK 1000
#define HIVE_MIN_RECURRENT_TRANSFERS_RECURRENCE 24

#endif

#define HIVE_BLOCKCHAIN_HARDFORK_VERSION      ( hardfork_version( HIVE_BLOCKCHAIN_VERSION ) )

#define HIVE_ADDRESS_PREFIX                   "PIX"


#define HIVE_100_PERCENT                      10000
#define HIVE_1_PERCENT                        (HIVE_100_PERCENT/100)
#define HIVE_1_BASIS_POINT                    (HIVE_100_PERCENT/10000) // 0.01%

#define HIVE_INIT_MINER_NAME                  "initminer"
#define HIVE_NUM_INIT_MINERS                  1
#define HIVE_INIT_TIME                        (fc::time_point_sec())

#define HIVE_MAX_VOTED_WITNESSES_HF0          19
#define HIVE_MAX_MINER_WITNESSES_HF0          1
#define HIVE_MAX_RUNNER_WITNESSES_HF0         1

#define HIVE_MAX_VOTED_WITNESSES_HF17         20
#define HIVE_MAX_MINER_WITNESSES_HF17         0
#define HIVE_MAX_RUNNER_WITNESSES_HF17        1

#define HIVE_HARDFORK_REQUIRED_WITNESSES      17 // 17 of the 21 dpos witnesses (20 elected and 1 virtual time) required for hardfork. This guarantees 75% participation on all subsequent rounds.
#define HIVE_MAX_TIME_UNTIL_EXPIRATION        (60*60) // seconds,  aka: 1 hour
#define HIVE_MAX_TIME_UNTIL_SIGNATURE_EXPIRATION (24*60*60) // seconds,  aka: 1 day
#define HIVE_MAX_MEMO_SIZE                    2048
#define HIVE_MAX_PROXY_RECURSION_DEPTH        4
#define HIVE_VESTING_WITHDRAW_INTERVALS_PRE_HF_16 104
#define HIVE_VESTING_WITHDRAW_INTERVALS       13
#define HIVE_VESTING_WITHDRAW_INTERVAL_SECONDS (HIVE_CASHOUT_WINDOW_SECONDS) // These intervals should last the same (1 week by default)
#define HIVE_MAX_WITHDRAW_ROUTES              10
#define HIVE_MAX_PENDING_TRANSFERS            255
#define HIVE_MAX_OPEN_RECURRENT_TRANSFERS     255
#define HIVE_MAX_CONSECUTIVE_RECURRENT_TRANSFER_FAILURES     10
#define HIVE_VOTING_MANA_REGENERATION_SECONDS (5*60*60*24) // 5 day
#define HIVE_REVERSE_AUCTION_WINDOW_SECONDS_HF6 (60*30) /// 30 minutes
#define HIVE_REVERSE_AUCTION_WINDOW_SECONDS_HF20 (60*15) /// 15 minutes
#define HIVE_REVERSE_AUCTION_WINDOW_SECONDS_HF21 (60*5) /// 5 minutes
#define HIVE_VOTE_DUST_THRESHOLD              (50000000)
/**
 * Pixagram HF30: the rshares every vote loses from HF30 on.
 *
 * A full-strength vote spends 2% of the voter's mana, so the inherited 50,000,000 floor needs
 * 2,500 VESTS before a vote counts at all. On Hive that is about 1.4 HP, because one HP is worth
 * ~1,800 VESTS; on Pixagram one VESTS is one PIXA, so the same floor is 2,500 PIXA and wipes out
 * the votes of every new account. 50,000 keeps Hive's economic floor in PIXA terms rounded up:
 * a full vote counts from 2.5 VESTS. Resource credits, not this floor, limit vote spam.
 */
#define PIXA_HF30_VOTE_DUST_THRESHOLD         (50000)

/**
 * Pixagram HF31: the voting bar. A full vote costs 3% of the bar (2% before) and the bar refills
 * 15% a day (20% before); the smallest vote, the dust deduction and the downvote pool do not change.
 * Hardfork 31 writes these three values into the global properties; the regeneration time of the
 * voting bar becomes a global property there (voting_mana_regeneration_seconds), while
 * HIVE_VOTING_MANA_REGENERATION_SECONDS keeps the 5 days that replayed blocks and resource credits use.
 *
 * The cost of a vote is bar * weight * 86400 / ( 10000 * rate * refill seconds ). The rate is a whole
 * number, so 3% sets the refill to 86400 / ( 5 * 3% ) = 576,000 s, 6 days 16 hours. Returned delegations
 * arrive with a full bar, so the return period has to be at least the refill time, or lending,
 * draining and recalling stake would refill a bar faster than the bar refills itself.
 */
#define PIXA_HF31_VOTING_MANA_REGENERATION_SECONDS (576000)       // 6 days 16 hours = 15% a day
#define PIXA_HF31_VOTE_POWER_RATE                  (5)            // 86400 / ( 5 * 576000 ) = 3% per full vote
#define PIXA_HF31_DELEGATION_RETURN_PERIOD         (7*24*60*60)   // 7 days, never shorter than the refill time

/**
 * Pixagram HF32: limits of conversions between PXS and PIXA (chain/database_conversion_power.cpp).
 *
 * In any seven days in a row an account converts at most PIXA_HF32_CONVERSION_POWER_PERCENT of the value of
 * its PXP into PXS. Converting PXS to PIXA uses the same weekly power PIXA_HF32_CONVERSION_OUT_COST times as
 * fast, so at most 5% can leave PXS that way. The power that was used is kept in PIXA, one bucket per day:
 * what was used on one day comes back when that day is PIXA_HF32_CONVERSION_POWER_DAYS days old, that is,
 * after seven to eight days.
 */
#define PIXA_HF32_CONVERSION_POWER_PERCENT    (10 * HIVE_1_PERCENT)
#define PIXA_HF32_CONVERSION_OUT_COST         (2)
#define PIXA_HF32_CONVERSION_POWER_DAYS       (8)
#define PIXA_HF32_CONVERSION_POWER_BUCKET_SECONDS (60*60*24)
#define PIXA_HF32_CONVERSION_POWER_CLEANUP_LIMIT (100) // outdated records removed from state per block

/**
 * Pixagram HF32: blacklists of the witnesses (chain/database_blacklist.cpp).
 *
 * Every witness can name accounts on two blacklists of its own. An account is restricted while
 * PIXA_HF32_BLACKLIST_REQUIRED_WITNESSES of the PIXA_HF32_BLACKLIST_COUNTING_WITNESSES counting witnesses
 * name it on the same blacklist. The counting witnesses are the ones with the most votes that have an
 * active signing key and votes of at least PIXA_HF32_BLACKLIST_MIN_VOTES_PERCENT of all PXP; they are read
 * once per round. When a restriction loses its majority only because the counting witnesses changed, it
 * lasts for another PIXA_HF32_BLACKLIST_GRACE_PERIOD, so an account can't free itself by voting a witness out.
 */
#define PIXA_HF32_BLACKLIST_COUNTING_WITNESSES  (21)
#define PIXA_HF32_BLACKLIST_REQUIRED_WITNESSES  (17)
#define PIXA_HF32_BLACKLIST_MIN_VOTES_PERCENT   (1 * HIVE_1_PERCENT)
#define PIXA_HF32_BLACKLIST_GRACE_PERIOD        (fc::days(7))
#define PIXA_HF32_BLACKLIST_MAX_NAMES_PER_OP    (400)  // added and removed names together, for each blacklist
#define PIXA_HF32_BLACKLIST_MAX_NAMES           (5000) // names one witness can hold on each blacklist

/**
 * Pixagram HF31: the author reward curve, curve_id::capped_quadratic (chain/util/reward.cpp,
 * chain/util/reward_ceiling.hpp, doc/hf31-reward-curve.md).
 *
 * It is the first curve Steem had, claim = r * ( r + 2s ), with a ceiling: a vote is worth more the
 * more votes its post has, from PIXA_REWARD_FLOOR of the ceiling on the smallest post up to the
 * ceiling, and no more than that however many votes a post gets. Curation keeps its curve and
 * HIVE_CONTENT_CONSTANT_HF21.
 *
 * The ceiling follows the chain. The level is the size of a post (net rshares) above which
 * PIXA_REWARD_ANCHOR_SHARE of the votes of the last 15 days sit, a single post counting for at most
 * PIXA_REWARD_ANCHOR_POST_LIMIT levels; the ceiling is PIXA_REWARD_CEILING of the level. The votes
 * are kept as a histogram by the logarithm of the size of their post, which fades like
 * recent_claims: PIXA_REWARD_POSITION_UNIT positions per doubling of rshares and
 * PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH positions per bucket.
 */
#define PIXA_REWARD_FLOOR                     (30 * HIVE_1_PERCENT)    // of the ceiling: a vote on the smallest post
#define PIXA_REWARD_CEILING                   (290 * HIVE_1_PERCENT)   // of the level
#define PIXA_REWARD_ANCHOR_SHARE              (50 * HIVE_1_PERCENT)    // of the recent votes are on posts above the level
#define PIXA_REWARD_ANCHOR_POST_LIMIT         (4)                      // levels one post counts for at most
#define PIXA_REWARD_POSITION_UNIT             (1024)                   // positions per doubling of rshares
#define PIXA_REWARD_HISTOGRAM_BUCKETS         (256)
#define PIXA_REWARD_HISTOGRAM_BUCKET_WIDTH    (256)

/**
 * Pixagram HF30: the payload length the flat custom_json / custom resource-credit cost was
 * calibrated for upstream (Hive's HIVE_CUSTOM_OP_DATA_MAX_LENGTH). Pixagram raised the cap to
 * 64 KiB but kept charging the same flat cost, so a maximum-size payload cost no more than a tiny
 * one while taking eight times the UTF-8 validation and JSON parsing. From HF30 the cost is
 * charged in proportion to this baseline, restoring upstream's cost per byte.
 */
#define PIXA_CUSTOM_OP_BASELINE_LENGTH        (8192)

/**
 * Pixagram: the most signatures a transaction may carry on the pending-transaction path.
 *
 * Verifying a signature costs a full elliptic-curve recovery; producing one that merely survives to
 * that stage is far cheaper, and a transaction that fails verification is charged no resource
 * credits, so an unbounded list is free work for an attacker with no account or stake. Upstream Hive
 * is limited only incidentally by its ~64 KiB transaction size, to roughly a thousand signatures;
 * Pixagram's 2 MiB transactions would otherwise allow about 32,000. This restores that margin while
 * leaving room far above any real transaction - a transfer from several 3-of-3 multisig accounts
 * needs on the order of ten.
 */
#define PIXA_MAX_TRANSACTION_SIGNATURES       (1000)

/**
 * Pixagram HF31: native NFTs (nft_operation).
 *
 * A minted post has 1 to 10,000 copies (editions), numbered from 1. "@author/permlink/0" names the NFT
 * itself and "@author/permlink/N" its copy N. A copy gets a state object only when it is first offered
 * or first leaves its creator; until then it is the creator's, unoffered. So a mint stores the same few
 * bytes whatever the number of copies, and the read APIs page through the copies of an NFT.
 *
 * PIXA_NFT_EDITIONS_LIMIT, PIXA_NFT_MAX_LICENSE_LENGTH and 100% as the royalty ceiling are limits of
 * the operation format: nft_operation::validate() enforces them at every hardfork. What consensus
 * accepts is answered by the database (see database_nft.cpp): at most PIXA_NFT_MAX_EDITIONS copies,
 * a royalty of at most PIXA_NFT_MAX_ROYALTY, a price in PXS, and a mint fee of
 * PIXA_NFT_MINT_FEE_PER_EDITION per copy. Narrowing one of them in a later hardfork changes that file
 * only. Allowing more than PIXA_NFT_EDITIONS_LIMIT copies also raises that limit (a looser format check
 * replays safely); copy numbers are 16 bits in the operation, so 65,535 is the most it can carry.
 *
 * The license is the full text of the terms, UTF-8, at most 72 KiB, which fits a transaction
 * (HIVE_MAX_TRANSACTION_SIZE is 128 KiB). The text is kept by the mint operation in the block log;
 * the state keeps its SHA-256 and its length, so every node holds the same 36 bytes whatever the text.
 */
#define PIXA_NFT_EDITIONS_LIMIT               (10000)
#define PIXA_NFT_MAX_EDITIONS                 (10000)
#define PIXA_NFT_MAX_ROYALTY                  (25 * HIVE_1_PERCENT)
#define PIXA_NFT_MAX_LICENSE_LENGTH           (72 * 1024)
/**
 * Pixagram HF31: the mint fee per copy, in the smallest unit of PXS: 1.000 PXS. A mint of N copies
 * pays N times this amount, and the fee is burned: it goes to null, which is cleared at the end of
 * the block, so the PXS supply shrinks by the fee.
 */
#define PIXA_NFT_MINT_FEE_PER_EDITION         (1000)
#define HIVE_DOWNVOTE_POOL_PERCENT_HF21       (25*HIVE_1_PERCENT)

#define HIVE_POST_AVERAGE_WINDOW              (60*60*24u) // 1 day
#define HIVE_POST_WEIGHT_CONSTANT             (uint64_t(4*HIVE_100_PERCENT) * (4*HIVE_100_PERCENT))// (4*HIVE_100_PERCENT) -> 2 posts per 1 days, average 1 every 12 hours

#define HIVE_MAX_ACCOUNT_WITNESS_VOTES        30

#define HIVE_DEFAULT_PXS_INTEREST_RATE        0

#define HIVE_INFLATION_RATE_START_PERCENT     (978) // Fixes block 7,000,000 to 9.5%
#define HIVE_INFLATION_RATE_STOP_PERCENT      (95) // 0.95%
#define HIVE_INFLATION_NARROWING_PERIOD       (250000) // Narrow 0.01% every 250k blocks
#define HIVE_CONTENT_REWARD_PERCENT_HF16      (75*HIVE_1_PERCENT) //75% of inflation, 7.125% inflation
#define HIVE_VESTING_FUND_PERCENT_HF16        (15*HIVE_1_PERCENT) //15% of inflation, 1.425% inflation
#define HIVE_PROPOSAL_FUND_PERCENT_HF0        (0)

#define HIVE_CONTENT_REWARD_PERCENT_HF21      (70*HIVE_1_PERCENT)
#define HIVE_PROPOSAL_FUND_PERCENT_HF21       (15*HIVE_1_PERCENT)

#define HIVE_HF21_CONVERGENT_LINEAR_RECENT_CLAIMS (fc::to_uint128(0,503600561838938636ull))
#define HIVE_CONTENT_CONSTANT_HF21            (fc::to_uint128(0,2500ull))

/**
 * Pixagram HF29: the value the post reward fund's `recent_claims` denominator is reset to.
 *
 * HF17, HF19 and HF21 each seed `recent_claims` with a snapshot taken from Steem/Hive mainnet,
 * and all three ran at block 1 on this chain, so the fund started life with a denominator
 * 5.036e17 - roughly 1.2 million times the scale of the claims Pixagram actually produces.
 * Every author payout therefore came out below HIVE_MIN_PAYOUT_PXS and was zeroed outright by
 * `util::get_rshare_reward()`, consuming the rshares for nothing.
 *
 * The reset value is
 *
 *     max( HIVE_RECENT_RSHARES_DECAY_TIME_HF19 * D , 99 * C_top )
 *
 * measured over the pending cashout window on 2026-09-13:
 *   D     = 7.1e11 claims/day  -> 15 d * D = 1.06e13
 *   C_top = 2.78e11 (largest single pending claim) -> 99 * C_top = 2.75e13
 *
 * The second term binds in that snapshot and calibrates the reset near a 1% share for the
 * largest then-pending claim. It is not a protocol-enforced payout cap: claims, decay and votes
 * continue to change the denominator and each post's eventual share. Rounded to 2.75e13.
 */
#define PIXA_HF29_RECENT_CLAIMS               (fc::to_uint128(0,27500000000000ull))

#define HIVE_MINER_PAY_PERCENT                (HIVE_1_PERCENT) // 1%
#define HIVE_MAX_RATION_DECAY_RATE            (1000000)

#define HIVE_MAX_COMMENT_DEPTH_PRE_HF17       6
#define HIVE_MAX_COMMENT_DEPTH                0xffff // 64k
#define HIVE_SOFT_MAX_COMMENT_DEPTH           0xff // 255
#define HIVE_MAX_COMMENT_BENEFICIARIES        8

#define HIVE_MIN_ACCOUNT_CREATION_FEE         1
#define HIVE_MAX_ACCOUNT_CREATION_FEE         int64_t(1000000000)

#define HIVE_CREATE_ACCOUNT_WITH_PIXA_MODIFIER   30
#define HIVE_CREATE_ACCOUNT_DELEGATION_RATIO     5
#define HIVE_CREATE_ACCOUNT_DELEGATION_TIME      fc::days(30)

#define HIVE_MINING_REWARD                    PIXA_asset( 1000 )
#define HIVE_EQUIHASH_N                       140
#define HIVE_EQUIHASH_K                       6

#define HIVE_LIQUIDITY_TIMEOUT_SEC            (fc::seconds(60*60*24*7)) // After one week volume is set to 0
#define HIVE_MIN_LIQUIDITY_REWARD_PERIOD_SEC  (fc::seconds(60)) // 1 minute required on books to receive volume
#define HIVE_LIQUIDITY_REWARD_PERIOD_SEC      (60*60)
#define HIVE_LIQUIDITY_REWARD_BLOCKS          (HIVE_LIQUIDITY_REWARD_PERIOD_SEC/HIVE_BLOCK_INTERVAL)
#define HIVE_MIN_LIQUIDITY_REWARD             PIXA_asset( 1000*HIVE_LIQUIDITY_REWARD_BLOCKS ) // Minumum reward to be paid out to liquidity providers
#define HIVE_MIN_CONTENT_REWARD               HIVE_MINING_REWARD
#define HIVE_MIN_CURATE_REWARD                HIVE_MINING_REWARD
#define HIVE_MIN_PRODUCER_REWARD              HIVE_MINING_REWARD
#define HIVE_MIN_POW_REWARD                   HIVE_MINING_REWARD

#define HIVE_POST_REWARD_FUND_NAME            ("post")
#define HIVE_RECENT_RSHARES_DECAY_TIME_HF17   (fc::days(30))
#define HIVE_RECENT_RSHARES_DECAY_TIME_HF19   (fc::days(15))
#define HIVE_CONTENT_CONSTANT_HF0             (uint128_t(2000000000000ll))
// note, if redefining these constants make sure calculate_claims doesn't overflow

// 5ccc e802 de5f
// int(expm1( log1p( 1 ) / BLOCKS_PER_YEAR ) * 2**HIVE_APR_PERCENT_SHIFT_PER_BLOCK / 100000 + 0.5)
// we use 100000 here instead of 10000 because we end up creating an additional 9x for vesting
#define HIVE_APR_PERCENT_MULTIPLY_PER_BLOCK   ( (uint64_t( 0x5ccc ) << 0x20) \
                                              | (uint64_t( 0xe802 ) << 0x10) \
                                              | (uint64_t( 0xde5f )        ) \
                                              )
// chosen to be the maximal value such that HIVE_APR_PERCENT_MULTIPLY_PER_BLOCK * 2**64 * 100000 < 2**128
#define HIVE_APR_PERCENT_SHIFT_PER_BLOCK      87

#define HIVE_APR_PERCENT_MULTIPLY_PER_ROUND   ( (uint64_t( 0x79cc ) << 0x20 ) \
                                              | (uint64_t( 0xf5c7 ) << 0x10 ) \
                                              | (uint64_t( 0x3480 )         ) \
                                              )

#define HIVE_APR_PERCENT_SHIFT_PER_ROUND      83

// We have different constants for hourly rewards
// i.e. hex(int(math.expm1( math.log1p( 1 ) / HOURS_PER_YEAR ) * 2**HIVE_APR_PERCENT_SHIFT_PER_HOUR / 100000 + 0.5))
#define HIVE_APR_PERCENT_MULTIPLY_PER_HOUR    ( (uint64_t( 0x6cc1 ) << 0x20) \
                                              | (uint64_t( 0x39a1 ) << 0x10) \
                                              | (uint64_t( 0x5cbd )        ) \
                                              )

// chosen to be the maximal value such that HIVE_APR_PERCENT_MULTIPLY_PER_HOUR * 2**64 * 100000 < 2**128
#define HIVE_APR_PERCENT_SHIFT_PER_HOUR       77

// These constants add up to GRAPHENE_100_PERCENT.  Each GRAPHENE_1_PERCENT is equivalent to 1% per year APY
// *including the corresponding 9x vesting rewards*
#define HIVE_CURATE_APR_PERCENT               3875
#define HIVE_CONTENT_APR_PERCENT              3875
#define HIVE_LIQUIDITY_APR_PERCENT            750
#define HIVE_PRODUCER_APR_PERCENT             750
#define HIVE_POW_APR_PERCENT                  750

#define HIVE_MIN_PAYOUT_PXS                   PXS_asset( 20 )

#define HIVE_PXS_START_PERCENT_HF14           (2*HIVE_1_PERCENT) // Start reducing printing of PXS at 2% Market Cap
#define HIVE_PXS_STOP_PERCENT_HF14            (5*HIVE_1_PERCENT) // Stop printing PXS at 5% Market Cap
#define HIVE_PXS_START_PERCENT_HF20           (9*HIVE_1_PERCENT) // Start reducing printing of PXS at 9% Market Cap
#define HIVE_PXS_STOP_PERCENT_HF20            (10*HIVE_1_PERCENT) // Stop printing PXS at 10% Market Cap
#define HIVE_PXS_START_PERCENT_HF26           (20*HIVE_1_PERCENT) // Start reducing printing of PXS at 20% Market Cap
#define HIVE_PXS_STOP_PERCENT_HF26            (20*HIVE_1_PERCENT) // Stop printing PXS at 20% Market Cap
#define PIXA_PXS_START_PERCENT_HF32           (10*HIVE_1_PERCENT) // Start reducing printing of PXS (and DPF payments) at 10% Market Cap
#define PIXA_PXS_STOP_PERCENT_HF32            (15*HIVE_1_PERCENT) // Stop printing PXS (and DPF payments) at 15% Market Cap
#define HIVE_PXS_HARD_LIMIT_PRE_HF26          (10*HIVE_1_PERCENT) // Artificial PXS price kicks in at 10% Market Cap
#define HIVE_PXS_HARD_LIMIT                   (30*HIVE_1_PERCENT) // Artificial PXS price kicks in at 30% Market Cap

#define HIVE_MIN_ACCOUNT_NAME_LENGTH          3
#define HIVE_MAX_ACCOUNT_NAME_LENGTH          16

#define HIVE_MIN_PERMLINK_LENGTH              0
#define HIVE_MAX_PERMLINK_LENGTH              256
#define HIVE_MAX_WITNESS_URL_LENGTH           2048

#define HIVE_MAX_SHARE_SUPPLY                 int64_t(1000000000000000ll)
#define HIVE_MAX_SATOSHIS                     int64_t(4611686018427387903ll)
#define HIVE_MAX_SIG_CHECK_DEPTH              2
#define HIVE_MAX_SIG_CHECK_ACCOUNTS           125

#define HIVE_MIN_TRANSACTION_SIZE_LIMIT       1024
#define HIVE_SECONDS_PER_YEAR                 (uint64_t(60*60*24*365ll))

#define HIVE_PXS_INTEREST_COMPOUND_INTERVAL_SEC (60*60*24*30)
#define HIVE_MAX_TRANSACTION_SIZE             (1024*128)
#define HIVE_MIN_BLOCK_SIZE_LIMIT             (HIVE_MAX_TRANSACTION_SIZE)
#define HIVE_MAX_BLOCK_SIZE                   (2*1024*1024)
#define HIVE_MIN_BLOCK_SIZE                   115

#define HIVE_MAX_UNDO_HISTORY                 10000

#define HIVE_BLOCKCHAIN_PRECISION             uint64_t( 1000 )  // actually PXS precision

/** NOTE: making this a power of 2 (say 2^15) would greatly accelerate fee calcs */
#ifndef HIVE_CONVERTER_BUILD
#  define HIVE_MAX_AUTHORITY_MEMBERSHIP       40
#else
#  define HIVE_MAX_AUTHORITY_MEMBERSHIP       41 /* 40 + second auth */
#endif
#define HIVE_MAX_URL_LENGTH                   127

#define HIVE_IRREVERSIBLE_THRESHOLD           (75 * HIVE_1_PERCENT)

#define HIVE_VIRTUAL_SCHEDULE_LAP_LENGTH      ( fc::to_uint128(0, uint64_t(-1)) )
#define HIVE_VIRTUAL_SCHEDULE_LAP_LENGTH2     ( fc::uint128_max_value() )

#define HIVE_INITIAL_VOTE_POWER_RATE          (40)
#define HIVE_REDUCED_VOTE_POWER_RATE          (10)

#define HIVE_MAX_LIMIT_ORDER_EXPIRATION       (60*60*24*28) // 28 days
#define HIVE_DELEGATION_RETURN_PERIOD_HF0     (HIVE_CASHOUT_WINDOW_SECONDS)
#define HIVE_DELEGATION_RETURN_PERIOD_HF20    (HIVE_VOTING_MANA_REGENERATION_SECONDS)

#define HIVE_RD_MIN_DECAY_BITS                6
#define HIVE_RD_MAX_DECAY_BITS                32
#define HIVE_RD_DECAY_DENOM_SHIFT             36
#define HIVE_RD_MAX_POOL_BITS                 64
#define HIVE_RD_MAX_BUDGET_1                  ((uint64_t(1) << (HIVE_RD_MAX_POOL_BITS + HIVE_RD_MIN_DECAY_BITS - HIVE_RD_DECAY_DENOM_SHIFT))-1)
#define HIVE_RD_MAX_BUDGET_2                  ((uint64_t(1) << (64-HIVE_RD_DECAY_DENOM_SHIFT))-1)
#define HIVE_RD_MAX_BUDGET_3                  (uint64_t( std::numeric_limits<int32_t>::max() ))
#define HIVE_RD_MAX_BUDGET                    (int32_t( std::min( { HIVE_RD_MAX_BUDGET_1, HIVE_RD_MAX_BUDGET_2, HIVE_RD_MAX_BUDGET_3 } )) )
#define HIVE_RD_MIN_DECAY                     (uint32_t(1) << HIVE_RD_MIN_DECAY_BITS)
#define HIVE_RD_MIN_BUDGET                    1
#define HIVE_RD_MAX_DECAY                     (uint32_t(0xFFFFFFFF))

#define HIVE_ACCOUNT_SUBSIDY_PRECISION        (HIVE_100_PERCENT)

// We want the global subsidy to run out first in normal (Poisson)
// conditions, so we boost the per-witness subsidy a little.
#define HIVE_WITNESS_SUBSIDY_BUDGET_PERCENT   (125 * HIVE_1_PERCENT)

// Since witness decay only procs once per round, multiplying the decay
// constant by the number of witnesses means the per-witness pools have
// the same effective decay rate in real-time terms.
#define HIVE_WITNESS_SUBSIDY_DECAY_PERCENT    (HIVE_MAX_WITNESSES * HIVE_100_PERCENT)

// 347321 corresponds to a 5-day halflife
#define HIVE_DEFAULT_ACCOUNT_SUBSIDY_DECAY    (347321)
// Default rate is 0.5 accounts per block
#define HIVE_DEFAULT_ACCOUNT_SUBSIDY_BUDGET   (797)
#define HIVE_DECAY_BACKSTOP_PERCENT           (90 * HIVE_1_PERCENT)

#define HIVE_BLOCK_GENERATION_POSTPONED_TX_LIMIT 5
#define HIVE_PENDING_TRANSACTION_EXECUTION_LIMIT fc::milliseconds(200)

#define HIVE_CUSTOM_OP_ID_MAX_LENGTH          (32)
#define HIVE_CUSTOM_OP_DATA_MAX_LENGTH        (65536)
#define HIVE_BENEFICIARY_LIMIT                (128)
#define HIVE_COMMENT_TITLE_LIMIT              (256)

#define HIVE_ONE_DAY_SECONDS                  (60*60*24) // One day in seconds

// How close to current time the block has to be to be considered for fast-confirm transactions,
// automatic generation of block-stat reports and application of pending transactions
#define HIVE_UP_TO_DATE_MARGIN__FAST_CONFIRM  (fc::seconds(60))
#define HIVE_UP_TO_DATE_MARGIN__BLOCK_STATS   (fc::seconds(20))
#define HIVE_UP_TO_DATE_MARGIN__PENDING_TXS   (fc::seconds(20))

/**
 *  Reserved Account IDs with special meaning
 */
///@{
/// Represents the current witnesses
#define HIVE_MINER_ACCOUNT                    "miners"
/// Represents the canonical account with NO authority (nobody can access funds in null account)
#define HIVE_NULL_ACCOUNT                     "null"
/// Represents the canonical account with WILDCARD authority (anybody can access funds in temp account)
#define HIVE_TEMP_ACCOUNT                     "temp"
/// Represents the canonical account for specifying you will vote for directly (as opposed to a proxy)
#define HIVE_PROXY_TO_SELF_ACCOUNT            ""
/// Represents the canonical root post parent account
#define HIVE_ROOT_POST_PARENT                 (account_name_type())
/// Represents the account with NO authority which holds resources for payouts according to given proposals
//#define HIVE_TREASURY_ACCOUNT                 "steem.dao" //no longer constant, changed in HF24 - use database::get_treasury_name() instead
//note that old account is still considered a treasury (cannot be reused for other purposes), just all funds and actions are redirected to new one
//DO NOT USE the following constants anywhere other than inside database::get_treasury_name()
#define OBSOLETE_TREASURY_ACCOUNT             "steem.dao"
#define NEW_HIVE_TREASURY_ACCOUNT             "pixa.omnibus" //foundation
#define PIXA_ICO_ACCOUNT                      "pixa.rex"     //Pixa Operations S.A. (Panama) - sells tokens
#define PIXA_TEAM_ACCOUNT                     "pixa.team"    //team and advisors
///@}

/// PIXA PROPOSAL SYSTEM support

#define HIVE_TREASURY_FEE                          (10 * HIVE_BLOCKCHAIN_PRECISION)
#define HIVE_PROPOSAL_SUBJECT_MAX_LENGTH           80
/// Max number of IDs passed at once to the update_proposal_voter_operation or remove_proposal_operation.
#define HIVE_PROPOSAL_MAX_IDS_NUMBER               5
#define HIVE_PROPOSAL_FEE_INCREASE_DAYS            60
#define HIVE_PROPOSAL_FEE_INCREASE_DAYS_SEC        (60*60*24*HIVE_PROPOSAL_FEE_INCREASE_DAYS) /// 60 days
#define HIVE_PROPOSAL_FEE_INCREASE_AMOUNT          (1 * HIVE_BLOCKCHAIN_PRECISION)
#define HIVE_PROPOSAL_CONVERSION_RATE             (5 * HIVE_1_BASIS_POINT)

/// (former) witness related constants

#ifdef USE_ALTERNATE_CHAIN_ID
#define HIVE_CUSTOM_OP_BLOCK_LIMIT (configuration_data.custom_op_block_limit)
#else
#define HIVE_CUSTOM_OP_BLOCK_LIMIT 5
#endif

/// PIXA RC related constants

#define HIVE_RC_REGEN_TIME                             (HIVE_VOTING_MANA_REGENERATION_SECONDS) //5 days

#define HIVE_RC_BUCKET_TIME_LENGTH                     (60*60) //1 hour
#define HIVE_RC_WINDOW_BUCKET_COUNT                    24

#ifdef USE_ALTERNATE_CHAIN_ID
#define HIVE_RC_STATS_REPORT_FREQUENCY                 (configuration_data.rc_stats_report_frequency)
#else
#define HIVE_RC_STATS_REPORT_FREQUENCY                 HIVE_BLOCKS_PER_DAY //one report per day
#endif

#define HIVE_RC_HISTORICAL_ACCOUNT_CREATION_ADJUSTMENT 2020748973 // 2020.748973 VESTS == 1.000 PIXA when HF20 occurred on mainnet

#define HIVE_RC_MAX_ACCOUNTS_PER_DELEGATION_OP         100

#undef __HIVE_START_PROTOCOL_DEFINITIONS__
