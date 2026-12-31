// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_RPC_RAWOFFERS_H
#define RAVEN_RPC_RAWOFFERS_H

#include "offers.h"

#include <univalue.h>

class CWallet;

//! {"asset":"NAME","quantity":n} or {"coins":x}
TradeLeg TradeLegFromUniv(const UniValue& value, const std::string& what);
UniValue TradeLegToUniv(const TradeLeg& leg);
//! What decodeoffer shows; pwallet may be null
UniValue OfferInfoToUniv(const OfferInfo& info, CWallet* pwallet);
//! Script hex, P2SH address of a contract stored in the wallet, or a transaction that spends one
bool HTLCContractFromParam(const std::string& param, CWallet* pwallet, HTLCContract& c, uint256& txidSeen, std::string& strError);
UniValue HTLCContractToUniv(const HTLCContract& c);

#endif // RAVEN_RPC_RAWOFFERS_H
