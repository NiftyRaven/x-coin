// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_WALLET_SWEEP_H
#define RAVEN_WALLET_SWEEP_H

#include "amount.h"
#include "primitives/transaction.h"
#include "uint256.h"

#include <cstddef>
#include <string>
#include <vector>

class CScript;
class CWallet;

/** True for a positive XFER output. Asset scripts are never sweepable. */
bool IsSweepableXfer(const CScript& script, CAmount value);

/** A coinbase credit this wallet can actually spend. Asset coinbases are not wins. */
bool CountsAsLotteryCredit(bool isCoinbase, bool assetScript, CAmount value, bool spendable);

struct CLotteryCredit {
    uint256 txid;
    CAmount amount;
    int64_t time;
    int depth;
    int height;
    bool mature;
};

void ListLotteryCredits(const CWallet& wallet, std::vector<CLotteryCredit>& out);

/** "Sends to @handle, Xabcde...wxyz" — the address is always visible. */
std::string FormatHandleSendLine(const std::string& handle, const std::string& address);

/**
 * Extra scriptSig bytes added on top of an ECDSA estimate.
 * Zero today. A larger signature scheme (quantum-safe spends) calls
 * SetExtraSigBytes so batching and coin control grow with the signature
 * instead of assuming a fixed input size.
 */
int ExtraSigBytes();
void SetExtraSigBytes(int bytes);

/** Virtual bytes to spend one output. compressedPubkey selects the pubkey size. */
int64_t EstimatedInputVSize(const CScript& scriptPubKey, bool compressedPubkey = true);
/** Virtual bytes of one output paying scriptPubKey. */
int64_t EstimatedOutputVSize(const CScript& scriptPubKey);

/**
 * Virtual size of a transaction with nInputs of inputVSize and nOutputs of
 * outputVSize. Pass 0 to use a standard P2PKH estimate, which already
 * includes ExtraSigBytes().
 */
int64_t SweepVSize(size_t nInputs, size_t nOutputs, int64_t inputVSize = 0, int64_t outputVSize = 0);
int64_t SweepMaxVSize();
/** How many inputs go in each batch so every batch stays under SweepMaxVSize. */
std::vector<size_t> SweepBatchCounts(size_t nInputs, int64_t inputVSize = 0, int64_t outputVSize = 0);

enum SweepMode {
    SWEEP_SEND_ALL,
    SWEEP_CONSOLIDATE
};

struct CSweepBatch {
    std::vector<COutPoint> inputs;
    CAmount inputValue;
    CAmount fee;
    CAmount result;
    CAmount change;
    std::string destination;
    std::string changeAddress;
};

struct CSweepPlan {
    bool ok;
    std::string error;
    std::string note;
    std::vector<CSweepBatch> batches;

    int InputCount() const;
    CAmount InputValue() const;
    CAmount Fee() const;
    CAmount Result() const;
};

/**
 * Send-all spends every unlocked XFER output on fromAddress, dust included,
 * and takes the fee from the amount. Consolidate spends every XFER output on
 * each address it touches (whole address) and pays a fresh address.
 * Asset outputs are never inputs. Change, if the fee math leaves any, goes
 * to a fresh address rather than back to the source.
 */
CSweepPlan PlanSweep(CWallet& wallet, SweepMode mode, const std::string& fromAddress, const std::string& toAddress);

bool CommitSweep(CWallet& wallet, const CSweepPlan& plan, std::vector<uint256>& txids, std::string& error);

#endif
