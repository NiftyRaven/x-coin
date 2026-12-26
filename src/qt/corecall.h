// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_CORECALL_H
#define RAVEN_QT_CORECALL_H

#include <QString>

#include <memory>
#include <string>

#include <univalue.h>

class CWallet;
class WalletModel;

/**
 * Runs a function of the RPC interface for one wallet, in this process. That interface is the contract that is the same on
 * every chain, so the pages do exactly what the calls do. It takes locks and may take long: call it from a worker.
 */
bool CoreCall(const CWallet* wallet, const std::string& method, const UniValue& params, UniValue& result, QString& error);

/** What an exception of the RPC interface says */
QString CoreErrorText(const UniValue& error);

/** Ask for the passphrase if it is needed. The wallet stays unlocked as long as the result lives; null if it was cancelled. */
std::shared_ptr<void> UnlockWalletModel(WalletModel* walletModel);

/** An amount of the coin in the unit of the user, with its name */
QString FormatCoins(const WalletModel* walletModel, qint64 amount);

#endif // RAVEN_QT_CORECALL_H
