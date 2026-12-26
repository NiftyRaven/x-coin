// Copyright (c) 2009-2019 The Bitcoin Core developers
// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_WALLET_PSBTWALLET_H
#define RAVEN_WALLET_PSBTWALLET_H

#include "psbt.h"
#include "wallet/coincontrol.h"
#include "wallet/wallet.h"

#include <set>
#include <string>
#include <vector>

class CRPCTable;

struct PSBTFundOptions
{
    CCoinControl coinControl;            //!< change addresses, fee, watch-only
    int nChangePosition = -1;            //!< -1: the wallet chooses
    bool fLockUnspents = false;
    std::set<int> setSubtractFeeFromOutputs;
};

struct PSBTFundResult
{
    CAmount nFee = 0;
    int nChangePosition = -1;
    std::vector<int> vAssetChangePositions;
};

/**
 * Adds inputs and change to a transaction until its coins, its assets and its fee are paid. An asset or owner token that
 * the outputs transfer comes from the inputs that are there and then from the wallet.
 *
 * @param[in] mapInputs  the outputs that the inputs of tx spend. They need not be of this wallet
 */
bool FundPSBTTransaction(CWallet* pwallet, CMutableTransaction& tx, const std::map<COutPoint, CTxOut>& mapInputs, const PSBTFundOptions& options, PSBTFundResult& result, std::string& strError);

/**
 * Adds what the wallet knows to a PSBT: transactions, scripts and (if bip32derivs) derivation paths. Signs if asked to.
 *
 * @param[out] complete   all inputs are complete
 * @param[out] statuses   one per input
 * @return false if the PSBT claims something about an output of the wallet that isn't so
 */
bool FillPSBT(const CWallet* pwallet, PartiallySignedTransaction& psbt, int sighash, bool sign, bool bip32derivs, bool finalize, bool& complete, std::vector<PSBTInputStatus>& statuses, std::string& strError);

/** Where a key of the wallet comes from. Only for keys of the HD seed, and only once the wallet was unlocked */
bool GetKeyOrigin(const CWallet* pwallet, const CKeyID& keyid, KeyOriginInfo& origin);

void RegisterPSBTWalletRPCCommands(CRPCTable& t);

#endif // RAVEN_WALLET_PSBTWALLET_H
