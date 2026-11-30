// Copyright (c) 2017-2020 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <utilstrencodings.h>
#include <hash.h>
#include <validation.h>
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/split.hpp>
#include <chainparams.h>
#include <univalue/include/univalue.h>
#include <core_io.h>
#include <net.h>
#include <base58.h>
#include <consensus/validation.h>
#include <wallet/coincontrol.h>
#include <utilmoneystr.h>
#include "assets/rewards.h"
#include "assetsnapshotdb.h"
#include "wallet/wallet.h"

std::map<uint256, CRewardSnapshot> mapRewardSnapshots;

uint256 CRewardSnapshot::GetHash() const
{
    return SerializeHash(*this, SER_GETHASH);
}

static void SetRewardStatus(const uint256& hash, int nStatus)
{
    auto it = mapRewardSnapshots.find(hash);
    if (it == mapRewardSnapshots.end() || it->second.nStatus == nStatus)
        return;
    it->second.nStatus = nStatus;
    pDistributeSnapshotDb->OverrideDistributeSnapshot(hash, it->second);
}

bool AddDistributeRewardSnapshot(CRewardSnapshot& p_rewardSnapshot, const CRewardPayer& p_payer)
{
    auto hash = p_rewardSnapshot.GetHash();
    CRewardSnapshot stored;
    if (mapRewardSnapshots.count(hash))
        return false;
    if (pDistributeSnapshotDb->RetrieveDistributeSnapshotRequest(hash, stored) && stored.nStatus == CRewardSnapshot::COMPLETE)
        return false;

    if (!pDistributeSnapshotDb->WriteDistributePayer(hash, p_payer) || !pDistributeSnapshotDb->AddDistributeSnapshot(hash, p_rewardSnapshot))
        return false;
    mapRewardSnapshots[hash] = p_rewardSnapshot;

    return true;
}

bool CancelDistributeRewardSnapshot(const uint256& hash)
{
    CRewardSnapshot stored;
    if (!pDistributeSnapshotDb->RetrieveDistributeSnapshotRequest(hash, stored) || stored.nStatus == CRewardSnapshot::COMPLETE)
        return false;
    mapRewardSnapshots.erase(hash);
    return pDistributeSnapshotDb->RemoveDistributeSnapshotRequest(hash);
}

void LoadDistributeRewardSnapshots()
{
    std::map<uint256, CRewardSnapshot> stored;
    pDistributeSnapshotDb->LoadAllDistributeSnapshot(stored);
    mapRewardSnapshots.clear();
    for (const auto& item : stored) {
        // Distributions that older versions left behind have no payer. Nobody expects them to go on after
        // all this time, so they only do when they are asked for again.
        CRewardPayer payer;
        if (item.second.nStatus != CRewardSnapshot::COMPLETE && pDistributeSnapshotDb->ReadDistributePayer(item.first, payer))
            mapRewardSnapshots.insert(item);
    }
}

bool GenerateDistributionList(const CRewardSnapshot& p_rewardSnapshot, std::vector<OwnerAndAmount>& vecDistributionList)
{
    vecDistributionList.clear();

    if (passets == nullptr) {
        LogPrint(BCLog::REWARDS, "%s: Invalid assets cache!\n", __func__);
        return false;
    }
    if (pSnapshotRequestDb == nullptr) {
        LogPrint(BCLog::REWARDS, "%s: Invalid Snapshot Request cache!\n", __func__);
        return false;
    }
    if (pAssetSnapshotDb == nullptr) {
        LogPrint(BCLog::REWARDS, "%s: Invalid asset snapshot cache!\n", __func__);
        return false;
    }

    //  Get details on the specified source asset
    CNewAsset distributionAsset;
    UNUSED_VAR bool srcIsIndivisible = false;
    CAmount srcUnitDivisor = COIN;  //  Default to divisor for RVN
    const int8_t COIN_DIGITS_PAST_DECIMAL = 8;

    //  This value is in indivisible units of the source asset
    CAmount modifiedPaymentInAssetUnits = p_rewardSnapshot.nDistributionAmount;

    if (p_rewardSnapshot.strDistributionAsset != "RVN") {
        if (!passets->GetAssetMetaDataIfExists(p_rewardSnapshot.strDistributionAsset, distributionAsset)) {
            LogPrint(BCLog::REWARDS, "%s: Failed to retrieve asset details for '%s'\n", __func__, p_rewardSnapshot.strDistributionAsset.c_str());
            return false;
        }

        //  If the token is indivisible, signal this to later code with a zero divisor
        if (distributionAsset.units == 0) {
            srcIsIndivisible = true;
        }

        srcUnitDivisor = static_cast<CAmount>(pow(10, distributionAsset.units));

        CAmount srcDivisor = pow(10, COIN_DIGITS_PAST_DECIMAL - distributionAsset.units);
        modifiedPaymentInAssetUnits /= srcDivisor;

        LogPrint(BCLog::REWARDS, "%s: Distribution asset '%s' has units %d and divisor %d\n", __func__,
                 p_rewardSnapshot.strDistributionAsset.c_str(), distributionAsset.units, srcUnitDivisor);
    }
    else {
        LogPrint(BCLog::REWARDS, "%s: Distribution is RVN with divisor %d\n", __func__, srcUnitDivisor);
    }

    LogPrint(BCLog::REWARDS, "%s: Scaled payment amount in %s is %d\n", __func__,
             p_rewardSnapshot.strDistributionAsset.c_str(), modifiedPaymentInAssetUnits);

    //  Get details on the ownership asset
    CNewAsset ownershipAsset;
    CAmount tgtUnitDivisor = 0;
    if (!passets->GetAssetMetaDataIfExists(p_rewardSnapshot.strOwnershipAsset, ownershipAsset)) {
        LogPrint(BCLog::REWARDS, "%s: Failed to retrieve asset details for '%s'\n", __func__, p_rewardSnapshot.strOwnershipAsset.c_str());
        return false;
    }

    //  Save the ownership asset's divisor
    tgtUnitDivisor = static_cast<CAmount>(pow(10, COIN_DIGITS_PAST_DECIMAL - ownershipAsset.units));

    LogPrint(BCLog::REWARDS, "%s: Ownership asset '%s' has units %d and divisor %d\n", __func__,
             p_rewardSnapshot.strOwnershipAsset.c_str(), ownershipAsset.units, tgtUnitDivisor);

    //  Remove exception addresses & amounts from the list
    std::set<std::string> exceptionAddressSet;
    boost::split(exceptionAddressSet, p_rewardSnapshot.strExceptionAddresses, boost::is_any_of(ADDRESS_COMMA_DELIMITER));

    std::set<OwnerAndAmount> nonExceptionOwnerships;
    CAmount totalAmtOwned = 0;

    CAssetSnapshotDBEntry snapshotEntry;
    if (!pAssetSnapshotDb->RetrieveOwnershipSnapshot(p_rewardSnapshot.strOwnershipAsset, p_rewardSnapshot.nHeight, snapshotEntry)) {
        LogPrint(BCLog::REWARDS, "%s: Failed to retrieve ownership snapshot list!\n", __func__);
        return false;
    }

    for (auto const & currPair : snapshotEntry.ownersAndAmounts) {
        //  Ignore exception and burn addresses
        if (
                exceptionAddressSet.find(currPair.first) == exceptionAddressSet.end()
                && !GetParams().IsBurnAddress(currPair.first)
                ) {
            //  Address is valid so add it to the payment list
            nonExceptionOwnerships.insert(OwnerAndAmount(currPair.first, currPair.second));
            totalAmtOwned += currPair.second;
        }
    }

    //  Make sure we have some addresses to pay to
    if (nonExceptionOwnerships.size() == 0) {
        LogPrint(BCLog::REWARDS, "%s: Ownership of '%s' includes only exception/burn addresses.\n", __func__,
                 p_rewardSnapshot.strOwnershipAsset.c_str());
        return false;
    }

    LogPrint(BCLog::REWARDS, "%s: Total amount owned %d\n", __func__,
             totalAmtOwned);

    LogPrint(BCLog::REWARDS, "%s: Total payout amount %d\n", __func__,
             modifiedPaymentInAssetUnits);

    CAmount totalSentAsRewards = 0;
    //  Loop through asset owners
    for (auto & ownership : nonExceptionOwnerships) {
        // Get percentage of total ownership
        long double percent = (long double)ownership.amount / (long double)totalAmtOwned;
        // Caculate the reward with potentional unit inaccurancies e.g with units 4, 90054100 satoshis = 0.90054100
        CAmount rewardAmt = percent * modifiedPaymentInAssetUnits * static_cast<CAmount>(pow(10, COIN_DIGITS_PAST_DECIMAL - distributionAsset.units));
        // Remove all none accurate units e.g with units 4 90054100 => 9005
        rewardAmt /= static_cast<CAmount>(pow(10, COIN_DIGITS_PAST_DECIMAL - distributionAsset.units));
        // Replace all none accurate units back with zeros e.g with units 4 9005 => 90050000 satoshis = 0.90050000
        rewardAmt *= static_cast<CAmount>(pow(10, COIN_DIGITS_PAST_DECIMAL - distributionAsset.units));

        totalSentAsRewards += rewardAmt;

        LogPrint(BCLog::REWARDS, "%s: Found ownership address for '%s': '%s' owns %d => reward %d\n", __func__,
                 p_rewardSnapshot.strOwnershipAsset.c_str(), ownership.address.c_str(),
                 ownership.amount, rewardAmt);

        //  Save it into our list if the reward payment is above zero
        if (rewardAmt > 0)
            vecDistributionList.push_back(OwnerAndAmount(ownership.address, rewardAmt));
    }

    CAmount change = totalAmtOwned - totalSentAsRewards;
    if (change > 0) {
        LogPrint(BCLog::REWARDS, "%s: Found change amount of %u\n", __func__, change);
    }

    return true;
}

#ifdef ENABLE_WALLET

//! Marks the wallet transaction that pays one batch of a distribution
static const std::string REWARD_MAP_KEY = "reward_batch";

static std::string RewardMapValue(const uint256& hash, int nBatch)
{
    return strprintf("%s:%d", hash.GetHex(), nBatch);
}

static bool FindRewardTransaction(CWallet* p_wallet, const uint256& hash, int nBatch, uint256& txid)
{
    LOCK(p_wallet->cs_wallet);
    const std::string value = RewardMapValue(hash, nBatch);
    for (const auto& item : p_wallet->mapWallet) {
        auto it = item.second.mapValue.find(REWARD_MAP_KEY);
        if (it != item.second.mapValue.end() && it->second == value) {
            txid = item.first;
            return true;
        }
    }
    return false;
}

void DistributeRewardSnapshot(CWallet * p_wallet, const CRewardSnapshot& p_rewardSnapshot)
{
    if (p_wallet->IsLocked()) {
        LogPrint(BCLog::REWARDS, "Skipping distribution: Wallet is locked!\n");
        return;
    }

    if (IsInitialBlockDownload()) {
        LogPrint(BCLog::REWARDS, "Skipping distribution: Syncing Chain!\n");
        return;
    }

    //  Retrieve the asset snapshot entry for the target asset at the specified height
    CAssetSnapshotDBEntry snapshotEntry;

    if (!pAssetSnapshotDb->RetrieveOwnershipSnapshot(p_rewardSnapshot.strOwnershipAsset, p_rewardSnapshot.nHeight, snapshotEntry)) {
        LogPrint(BCLog::REWARDS, "Failed to retrieve ownership snapshot!\n");
        return;
    }

    //  Generate payment transactions and store in the payments DB
    std::vector<OwnerAndAmount> paymentDetails;
    if (!GenerateDistributionList(p_rewardSnapshot, paymentDetails)) {
        LogPrint(BCLog::REWARDS, "Failed to generate payment details!\n");
        return;
    }

    const uint256 hash = p_rewardSnapshot.GetHash();
    CRewardPayer payer;
    if (!pDistributeSnapshotDb->ReadDistributePayer(hash, payer)) {
        LogPrint(BCLog::REWARDS, "Failed to read who pays the distribution!\n");
        return;
    }

    const int nNumberOfTransactions = ((int)paymentDetails.size() + MAX_PAYMENTS_PER_TRANSACTION - 1) / MAX_PAYMENTS_PER_TRANSACTION;
    bool fAllConfirmed = true;
    for (int i = 0; i < nNumberOfTransactions; i++) {
        uint256 txid;
        if (!pDistributeSnapshotDb->GetDistributeTransaction(hash, i, txid) && FindRewardTransaction(p_wallet, hash, i, txid)) {
            // The node stopped after the transaction was sent and before it was recorded
            LogPrint(BCLog::REWARDS, "Found the transaction in the wallet: %s\n", txid.GetHex());
            pDistributeSnapshotDb->AddDistributeTransaction(hash, i, txid);
        }
        if (!txid.IsNull()) {
            auto walletTx = p_wallet->GetWalletTx(txid);
            if (walletTx) {
                int depth = walletTx->GetDepthInMainChain();
                if (depth < 0) {
                    LogPrint(BCLog::REWARDS, "Failed distribution: Tx conflict with another tx: %s: number of block back %d!\n", txid.GetHex(), depth);
                    SetRewardStatus(hash, CRewardSnapshot::STUCK_TX);
                    return;
                } else if (depth == 0) {
                    LogPrint(BCLog::REWARDS, "Tx is in the mempool! %s\n", txid.GetHex());
                    return;
                } else if (depth > 0) {
                    LogPrint(BCLog::REWARDS, "Tx is in a block %s!\n", txid.GetHex());
                    continue;
                }
            } else {
                LogPrint(BCLog::REWARDS, "Failed to get wallet Tx: %s\n", txid.GetHex());
            }
        } else {
            LogPrint(BCLog::REWARDS, "Didn't find transaction in database creating new transaction: %s %s %d %d\n", p_rewardSnapshot.strOwnershipAsset, p_rewardSnapshot.strDistributionAsset, p_rewardSnapshot.nDistributionAmount, i);
            // Create a new transaction and database it
            int start = i * MAX_PAYMENTS_PER_TRANSACTION;
            uint256 retTxid;
            if (!BuildTransaction(p_wallet, p_rewardSnapshot, paymentDetails, start, payer.strChangeAddress, retTxid)) {
                LogPrint(BCLog::REWARDS, "Failed to build Tx: distribute: %s, amount: %d\n", p_rewardSnapshot.strDistributionAsset, p_rewardSnapshot.nDistributionAmount);
                return;
            }
            pDistributeSnapshotDb->AddDistributeTransaction(hash, i, retTxid);
            SetRewardStatus(hash, CRewardSnapshot::PROCESSING);
            fAllConfirmed = false;
        }
    }
    if (!fAllConfirmed)
        return;

    SetRewardStatus(hash, CRewardSnapshot::COMPLETE);
    mapRewardSnapshots.erase(hash);
}

bool BuildTransaction(
        CWallet * const p_walletPtr, const CRewardSnapshot& p_rewardSnapshot,
        const std::vector<OwnerAndAmount> & p_pendingPayments,const int& start,
        std::string& change_address, uint256& retTxid)
{
    int expectedCount = 0;
    int actualCount = 0;
    CValidationState state;

    int stop = start + MAX_PAYMENTS_PER_TRANSACTION;
    auto rewardSnapshotHash = p_rewardSnapshot.GetHash();

    LogPrint(BCLog::REWARDS, "Generating transactions for payments...\n");

    //  Transfer the specified amount of the asset from the source to the target
    CCoinControl ctrl;
    ctrl.destChange = DecodeDestination(change_address);
    ctrl.assetDestChange = DecodeDestination(change_address);
    std::shared_ptr<CWalletTx> txnPtr = std::make_shared<CWalletTx>();
    std::shared_ptr<CReserveKey> reserveKeyPtr = std::make_shared<CReserveKey>(p_walletPtr);
    std::shared_ptr<UniValue> batchResult = std::make_shared<UniValue>(UniValue::VOBJ);
    CAmount nFeeRequired = 0;
    CAmount totalPaymentAmt = 0;


    //  Handle payouts using RVN differently from those using an asset
    if (p_rewardSnapshot.strDistributionAsset == "RVN") {
        // Check amount
        CAmount curBalance = p_walletPtr->GetBalance();

        if (p_walletPtr->GetBroadcastTransactions() && !g_connman) {
            SetRewardStatus(rewardSnapshotHash, CRewardSnapshot::NETWORK_ERROR);
            LogPrint(BCLog::REWARDS, "Error: Peer-to-peer functionality missing or disabled\n");
            return false;
        }

        std::vector<CRecipient> vDestinations;

        //  This should (due to external logic) only include pending payments
        for (int i = start; i < (int)p_pendingPayments.size() && i < stop; i++) {
            expectedCount++;

            // Parse X Coin address (already validated during ownership snapshot creation)
            CTxDestination dest = DecodeDestination(p_pendingPayments[i].address);
            CScript scriptPubKey = GetScriptForDestination(dest);
            CRecipient recipient = {scriptPubKey, p_pendingPayments[i].amount, false};
            vDestinations.emplace_back(recipient);

            totalPaymentAmt += p_pendingPayments[i].amount;
            actualCount++;
        }

        //  Verify funds
        if (totalPaymentAmt > curBalance) {
            SetRewardStatus(rewardSnapshotHash, CRewardSnapshot::LOW_FUNDS);
            LogPrint(BCLog::REWARDS, "Insufficient funds: total payment %lld > available balance %lld\n",
                     totalPaymentAmt, curBalance);
            return false;
        }

        // Create and send the transaction
        std::string strError;
        int nChangePosRet = -1;

        if (!p_walletPtr->CreateTransaction(vDestinations, *txnPtr.get(), *reserveKeyPtr.get(), nFeeRequired, nChangePosRet, strError, ctrl)) {
            if (totalPaymentAmt + nFeeRequired > curBalance) {
                SetRewardStatus(rewardSnapshotHash, CRewardSnapshot::NOT_ENOUGH_FEE);
                strError = strprintf("Error: This transaction requires a transaction fee of at least %s",
                                     FormatMoney(nFeeRequired));
            } else {
                SetRewardStatus(rewardSnapshotHash, CRewardSnapshot::FAILED_CREATE_TRANSACTION);
            }

            LogPrint(BCLog::REWARDS, "%s\n", strError.c_str());
            return false;
        }

        // Written to the wallet together with the transaction, see FindRewardTransaction()
        txnPtr->mapValue[REWARD_MAP_KEY] = RewardMapValue(rewardSnapshotHash, start / MAX_PAYMENTS_PER_TRANSACTION);
        if (!p_walletPtr->CommitTransaction(*txnPtr.get(), *reserveKeyPtr.get(), g_connman.get(), state)) {
            SetRewardStatus(rewardSnapshotHash, CRewardSnapshot::FAILED_COMMIT_TRANSACTION);
            LogPrint(BCLog::REWARDS, "%s\n", state.GetRejectReason());
            return false;
        }
    }
    else {
        std::pair<int, std::string> error;
        std::vector< std::pair<CAssetTransfer, std::string> > vDestinations;
        CAmount nTotalAssetAmount = 0;

        // Get the total amount of distribution assets this wallet has
        CAmount totalAssetBalance = 0;
        GetMyAssetBalance(p_rewardSnapshot.strDistributionAsset, totalAssetBalance, 0);

        //  This should (due to external logic) only include pending payments
        for (int i = start; i < (int)p_pendingPayments.size() && i < stop; i++) {
            expectedCount++;

            vDestinations.emplace_back(std::make_pair(
                    CAssetTransfer(p_rewardSnapshot.strDistributionAsset, p_pendingPayments[i].amount, DecodeAssetData(""), 0), p_pendingPayments[i].address));

            nTotalAssetAmount += p_pendingPayments[i].amount;
            actualCount++;
        }

        if (nTotalAssetAmount > totalAssetBalance) {
            SetRewardStatus(rewardSnapshotHash, CRewardSnapshot::LOW_REWARDS);
            LogPrint(BCLog::REWARDS, "Insufficient asset funds: total payment %lld > available balance %lld\n",
                     nTotalAssetAmount, totalAssetBalance);
            return false;
        }

        // Create the Transaction (this also verifies dest address)
        if (!CreateTransferAssetTransaction(p_walletPtr, ctrl, vDestinations, "", error, *txnPtr.get(), *reserveKeyPtr.get(), nFeeRequired)) {
            SetRewardStatus(rewardSnapshotHash, CRewardSnapshot::FAILED_CREATE_TRANSACTION);
            LogPrint(BCLog::REWARDS, "Failed to create transfer asset transaction: %s\n", error.second.c_str());
            return false;
        }

        // Written to the wallet together with the transaction, see FindRewardTransaction()
        txnPtr->mapValue[REWARD_MAP_KEY] = RewardMapValue(rewardSnapshotHash, start / MAX_PAYMENTS_PER_TRANSACTION);
        if (!p_walletPtr->CommitTransaction(*txnPtr.get(), *reserveKeyPtr.get(), g_connman.get(), state)) {
            SetRewardStatus(rewardSnapshotHash, CRewardSnapshot::FAILED_COMMIT_TRANSACTION);
            LogPrint(BCLog::REWARDS, "%s\n", state.GetRejectReason());
            return false;
        }
    }

    retTxid = txnPtr->GetHash();
    LogPrint(BCLog::REWARDS, "Transaction generation succeeded : %s\n", retTxid.GetHex());

    return true;
}

void CheckRewardDistributions()
{
    // A distribution leaves the map when it is complete
    const std::map<uint256, CRewardSnapshot> snapshots = mapRewardSnapshots;
    for (const auto& item : snapshots) {
        CRewardPayer payer;
        if (!pDistributeSnapshotDb->ReadDistributePayer(item.first, payer))
            continue;
        for (CWallet* wallet : vpwallets) {
            if (wallet->GetName() == payer.strWallet)
                DistributeRewardSnapshot(wallet, item.second);
        }
    }
}

#endif //ENABLE_WALLET
