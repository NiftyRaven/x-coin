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

/** "Sends to @handle, <full address>" — the address is never shortened. */
std::string FormatHandleSendLine(const std::string& handle, const std::string& address);

/**
 * Extra scriptSig bytes added on top of an ECDSA estimate.
 * Zero today. A larger signature scheme calls SetExtraSigBytes so batching
 * and the coin-control estimate grow with the signature.
 * DummySignTx must grow at the same time. ExtraSigBytes only changes the
 * size estimate; the fee that gets signed uses the dummy signature.
 */
int ExtraSigBytes();
void SetExtraSigBytes(int bytes);

/** Virtual bytes to spend one output. compressedPubkey selects the pubkey size. */
int64_t EstimatedInputVSize(const CScript& scriptPubKey, bool compressedPubkey = true);
/** Virtual bytes of one output paying scriptPubKey. */
int64_t EstimatedOutputVSize(const CScript& scriptPubKey);

/** One input for BatchCoins. Only vsize is used to pack. */
struct CBatchCoin {
    int64_t vsize;
};

/**
 * Split coins into groups that stay under the standard transaction size,
 * reserving room for a pay output and a change output.
 * This is the packer send-all and consolidate use.
 */
std::vector<std::vector<CBatchCoin>> BatchCoins(const std::vector<CBatchCoin>& coins);

/** Standard-tx virtual-size ceiling used by BatchCoins. */
int64_t SweepMaxVSize();
/** Virtual size BatchCoins assigns to a group with this many input bytes. */
int64_t PackedBatchBytes(size_t nInputs, int64_t inputBytes);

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
