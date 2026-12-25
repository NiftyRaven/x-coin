// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_WALLET_PAYJOINWALLET_H
#define RAVEN_WALLET_PAYJOINWALLET_H

#include "amount.h"
#include "payjoin.h"

#include <string>

class CRPCTable;
class CScheduler;
class CWallet;

//! Seconds after answering a sender until the receiver broadcasts the original itself (if nothing appeared)
static const int64_t DEFAULT_PAYJOIN_FALLBACK = 60;

/**
 * The receiver's side: every check of BIP 78 on the original (with the wallet and the mempool), one coin of the wallet
 * added and signed. The coin is locked.
 */
bool PayjoinReceiverProcess(CWallet* pwallet, const PartiallySignedTransaction& original, const PayjoinParams& params,
                            const CScript& paymentScript, CAmount nMinAmount, PartiallySignedTransaction& proposal,
                            COutPoint& coinUsed, std::string& code, std::string& message);

//! Serves the endpoint of -payjoinport (after the wallets are loaded)
void StartPayjoinReceiver(CScheduler& scheduler);
void StopPayjoinReceiver();

void RegisterPayjoinWalletRPCCommands(CRPCTable& t);

#endif // RAVEN_WALLET_PAYJOINWALLET_H
