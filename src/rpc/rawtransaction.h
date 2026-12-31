// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_RPC_RAWTRANSACTION_H
#define RAVEN_RPC_RAWTRANSACTION_H

#include "primitives/transaction.h"

class UniValue;

/**
 * Create a transaction from the inputs, outputs and lock time of createrawtransaction. The outputs may also be an array
 * of such objects, to fix their order and to use an address more than once.
 */
CMutableTransaction ConstructTransaction(const UniValue& inputs, const UniValue& outputs, const UniValue& locktime);

#endif // RAVEN_RPC_RAWTRANSACTION_H
