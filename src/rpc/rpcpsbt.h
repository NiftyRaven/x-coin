// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_RPC_RPCPSBT_H
#define RAVEN_RPC_RPCPSBT_H

#include "psbt.h"

class CWallet;
class UniValue;

/** Reads a base64 PSBT. Throws an RPC error if it isn't one, or (if fCheckChain) if it names another chain */
PartiallySignedTransaction PSBTFromParam(const UniValue& param, bool fCheckChain = true);

/** New PSBT for a transaction, with the chain it is for */
PartiallySignedTransaction CreatePSBT(const CMutableTransaction& tx);

/** Takes over the "sighashtype" of the inputs of createpsbt and walletcreatefundedpsbt */
void SetPSBTSighashTypes(PartiallySignedTransaction& psbt, const UniValue& inputs, unsigned int nFirst = 0);

/** Hash type of an RPC argument, ALL if it isn't given */
int PSBTSighashFromParam(const UniValue& param);

/** Adds the transactions of the outputs to spend, from the UTXO set, the mempool or the index. Throws if they contradict the PSBT */
void FillPSBTInputsFromChain(PartiallySignedTransaction& psbt);

/** Removes the signatures that inputs and outputs which were added have made invalid */
void RemoveInvalidPSBTSignatures(PartiallySignedTransaction& psbt);

/**
 * What the transaction does: coins, assets, owner tokens, restricted assets, fee, change, and what a signer should look at.
 * With a wallet also what it means for that wallet. Needs cs_main (and cs_wallet).
 */
UniValue PSBTSummaryToUniv(const PartiallySignedTransaction& psbt, const CWallet* pwallet);

#endif // RAVEN_RPC_RPCPSBT_H
