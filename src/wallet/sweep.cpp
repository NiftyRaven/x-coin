// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "wallet/sweep.h"

#include "base58.h"
#include "consensus/consensus.h"
#include "consensus/validation.h"
#include "net.h"
#include "policy/policy.h"
#include "script/standard.h"
#include "validation.h"
#include "wallet/coincontrol.h"
#include "wallet/fees.h"
#include "wallet/wallet.h"

#include <algorithm>
#include <map>
#include <utility>

bool IsSweepableXfer(const CScript& script, CAmount value)
{
    if (value <= 0)
        return false;
    int nType = 0;
    bool fOwner = false;
    if (script.IsAssetScript(nType, fOwner))
        return false;
    if (script.IsNullAssetTxDataScript() || script.IsNullGlobalRestrictionAssetTxDataScript())
        return false;
    return true;
}

bool CountsAsLotteryCredit(bool isCoinbase, bool assetScript, CAmount value, bool spendable)
{
    return isCoinbase && !assetScript && value > 0 && spendable;
}

void ListLotteryCredits(const CWallet& wallet, std::vector<CLotteryCredit>& out)
{
    out.clear();
    LOCK2(cs_main, wallet.cs_wallet);
    for (const auto& item : wallet.mapWallet) {
        const CWalletTx& wtx = item.second;
        if (!wtx.IsCoinBase())
            continue;
        const int depth = wtx.GetDepthInMainChain();
        if (depth < 0)
            continue;
        CAmount sum = 0;
        for (unsigned int i = 0; i < wtx.tx->vout.size(); ++i) {
            const CTxOut& txout = wtx.tx->vout[i];
            int nType = 0;
            bool fOwner = false;
            const bool asset = txout.scriptPubKey.IsAssetScript(nType, fOwner);
            const bool spendable = (wallet.IsMine(txout) & ISMINE_SPENDABLE) != 0;
            if (!CountsAsLotteryCredit(true, asset, txout.nValue, spendable))
                continue;
            sum += txout.nValue;
        }
        if (sum <= 0)
            continue;
        CLotteryCredit credit;
        credit.txid = wtx.GetHash();
        credit.amount = sum;
        credit.time = wtx.GetTxTime();
        credit.depth = depth;
        credit.height = 0;
        if (!wtx.hashBlock.IsNull() && mapBlockIndex.count(wtx.hashBlock)) {
            const CBlockIndex* pindex = mapBlockIndex[wtx.hashBlock];
            if (pindex)
                credit.height = pindex->nHeight;
        }
        credit.mature = depth >= COINBASE_MATURITY;
        out.push_back(credit);
    }
    std::sort(out.begin(), out.end(), [](const CLotteryCredit& a, const CLotteryCredit& b) {
        if (a.time != b.time)
            return a.time > b.time;
        return a.txid < b.txid;
    });
}

std::string FormatHandleSendLine(const std::string& handleIn, const std::string& address)
{
    std::string handle = handleIn;
    if (!handle.empty() && handle[0] != '@')
        handle.insert(handle.begin(), '@');
    if (handle.empty())
        return address;
    return "Sends to " + handle + ", " + address;
}

namespace {

int g_extraSigBytes = 0;

int64_t VarIntSize(size_t n)
{
    if (n < 253) return 1;
    if (n <= 0xffff) return 3;
    return 5;
}

CScript StandardP2PKH()
{
    return GetScriptForDestination(CKeyID());
}

} // namespace

int ExtraSigBytes()
{
    return g_extraSigBytes;
}

void SetExtraSigBytes(int bytes)
{
    g_extraSigBytes = std::max(0, bytes);
}

int64_t EstimatedInputVSize(const CScript& scriptPubKey, bool compressedPubkey)
{
    // ECDSA DER signature is at most 72 bytes. Pubkey is 33 or 65.
    // ExtraSigBytes is added so a larger scheme does not need a new constant.
    const int64_t pubkey = compressedPubkey ? 33 : 65;
    int64_t scriptSig = 1 + 72 + 1 + pubkey + ExtraSigBytes();
    int witnessversion = 0;
    std::vector<unsigned char> program;
    if (scriptPubKey.IsWitnessProgram(witnessversion, program)) {
        const int64_t witness = scriptSig / WITNESS_SCALE_FACTOR;
        return 32 + 4 + 1 + witness + 4;
    }
    const int64_t len = scriptSig < 253 ? 1 : 3;
    return 32 + 4 + len + scriptSig + 4;
}

int64_t EstimatedOutputVSize(const CScript& scriptPubKey)
{
    const int64_t n = (int64_t)scriptPubKey.size();
    const int64_t len = n < 253 ? 1 : 3;
    return 8 + len + n;
}

int64_t SweepMaxVSize()
{
    return (int64_t)MAX_STANDARD_TX_WEIGHT / WITNESS_SCALE_FACTOR - 2000;
}

int64_t PackedBatchBytes(size_t nInputs, int64_t inputBytes)
{
    const int64_t outSize = EstimatedOutputVSize(StandardP2PKH());
    // version + locktime, vin/vout counts, inputs, pay output, change output
    return 8 + VarIntSize(nInputs) + VarIntSize(2) + inputBytes + 2 * outSize;
}

std::vector<std::vector<CBatchCoin>> BatchCoins(const std::vector<CBatchCoin>& coins)
{
    std::vector<std::vector<CBatchCoin>> batches;
    std::vector<CBatchCoin> cur;
    int64_t curBytes = 0;
    const int64_t maxV = SweepMaxVSize();
    for (const CBatchCoin& coin : coins) {
        if (!cur.empty() && PackedBatchBytes(cur.size() + 1, curBytes + coin.vsize) > maxV) {
            batches.push_back(cur);
            cur.clear();
            curBytes = 0;
        }
        cur.push_back(coin);
        curBytes += coin.vsize;
    }
    if (!cur.empty())
        batches.push_back(cur);
    return batches;
}

int CSweepPlan::InputCount() const
{
    int n = 0;
    for (const CSweepBatch& batch : batches)
        n += (int)batch.inputs.size();
    return n;
}

CAmount CSweepPlan::InputValue() const
{
    CAmount n = 0;
    for (const CSweepBatch& batch : batches)
        n += batch.inputValue;
    return n;
}

CAmount CSweepPlan::Fee() const
{
    CAmount n = 0;
    for (const CSweepBatch& batch : batches)
        n += batch.fee;
    return n;
}

CAmount CSweepPlan::Result() const
{
    CAmount n = 0;
    for (const CSweepBatch& batch : batches)
        n += batch.result;
    return n;
}

namespace {

struct XferCoin {
    COutPoint outpoint;
    CAmount value;
    std::string address;
    int64_t vsize;
};

void CollectSpendableXfer(CWallet& wallet, std::map<std::string, std::vector<XferCoin>>& byAddr, int& nLocked)
{
    byAddr.clear();
    nLocked = 0;
    std::vector<COutput> coins;
    wallet.AvailableCoins(coins, true, nullptr, 0);
    for (const COutput& coin : coins) {
        if (!coin.fSpendable)
            continue;
        const CTxOut& txout = coin.tx->tx->vout[coin.i];
        if (!IsSweepableXfer(txout.scriptPubKey, txout.nValue))
            continue;
        CTxDestination dest;
        if (!ExtractDestination(txout.scriptPubKey, dest))
            continue;
        XferCoin row;
        row.outpoint = COutPoint(coin.tx->GetHash(), coin.i);
        row.value = txout.nValue;
        row.address = EncodeDestination(dest);
        bool compressed = true;
        if (const CKeyID* keyid = boost::get<CKeyID>(&dest)) {
            CPubKey pub;
            if (wallet.GetPubKey(*keyid, pub))
                compressed = pub.IsCompressed();
        }
        row.vsize = EstimatedInputVSize(txout.scriptPubKey, compressed);
        byAddr[row.address].push_back(row);
    }

    std::vector<COutPoint> locked;
    wallet.ListLockedCoins(locked);
    for (const COutPoint& op : locked) {
        const CWalletTx* wtx = wallet.GetWalletTx(op.hash);
        if (!wtx || op.n >= wtx->tx->vout.size() || wallet.IsSpent(op.hash, op.n))
            continue;
        const CTxOut& txout = wtx->tx->vout[op.n];
        if (!IsSweepableXfer(txout.scriptPubKey, txout.nValue))
            continue;
        ++nLocked;
    }
}

bool AddressIsFragmented(const std::vector<XferCoin>& coins)
{
    if (coins.size() >= 2)
        return true;
    for (const XferCoin& coin : coins) {
        if (coin.value < MIN_CHANGE)
            return true;
    }
    return false;
}

std::vector<std::vector<XferCoin>> SplitForSweep(const std::vector<XferCoin>& coins)
{
    std::vector<CBatchCoin> flat;
    flat.reserve(coins.size());
    for (const XferCoin& coin : coins) {
        CBatchCoin row;
        row.vsize = coin.vsize;
        flat.push_back(row);
    }
    const std::vector<std::vector<CBatchCoin>> groups = ::BatchCoins(flat);
    std::vector<std::vector<XferCoin>> batches;
    size_t at = 0;
    for (const std::vector<CBatchCoin>& group : groups) {
        std::vector<XferCoin> batch;
        batch.reserve(group.size());
        for (size_t i = 0; i < group.size() && at < coins.size(); ++i)
            batch.push_back(coins[at++]);
        if (!batch.empty())
            batches.push_back(batch);
    }
    return batches;
}

bool FreshAddress(CWallet& wallet, bool internal, CTxDestination& dest, std::string& err)
{
    CPubKey key;
    if (!wallet.GetKeyFromPool(key, internal) || !key.IsValid()) {
        err = "Keypool ran out, please call keypoolrefill first";
        return false;
    }
    dest = key.GetID();
    return true;
}

bool QuoteBatch(CWallet& wallet, const std::vector<XferCoin>& coins, const CTxDestination& dest,
                const CTxDestination& changeDest, CSweepBatch& batch, std::string& err)
{
    batch = CSweepBatch();
    CAmount sum = 0;
    CCoinControl control;
    control.fAllowOtherInputs = false;
    control.destChange = changeDest;
    for (const XferCoin& coin : coins) {
        control.Select(coin.outpoint);
        batch.inputs.push_back(coin.outpoint);
        sum += coin.value;
    }
    batch.inputValue = sum;
    batch.destination = EncodeDestination(dest);
    batch.changeAddress = EncodeDestination(changeDest);

    CRecipient recipient = {GetScriptForDestination(dest), sum, true};
    CWalletTx wtx;
    CReserveKey reservekey(&wallet);
    CAmount fee = 0;
    int changePos = -1;
    unsigned int bytes = 0;
    if (!wallet.CreateTransaction({recipient}, wtx, reservekey, fee, changePos, err, control, false, &bytes))
        return false;
    batch.fee = fee;
    batch.change = 0;
    if (changePos >= 0 && (unsigned int)changePos < wtx.tx->vout.size())
        batch.change = wtx.tx->vout[changePos].nValue;
    const CScript destScript = GetScriptForDestination(dest);
    batch.result = 0;
    for (unsigned int i = 0; i < wtx.tx->vout.size(); ++i) {
        if ((int)i == changePos)
            continue;
        if (wtx.tx->vout[i].scriptPubKey == destScript)
            batch.result += wtx.tx->vout[i].nValue;
    }
    if (batch.result <= 0) {
        err = "This amount is too small to pay the fee";
        return false;
    }
    return true;
}

} // namespace

CSweepPlan PlanSweep(CWallet& wallet, SweepMode mode, const std::string& fromAddress, const std::string& toAddress)
{
    CSweepPlan plan;
    plan.ok = false;

    std::map<std::string, std::vector<XferCoin>> byAddr;
    int nLocked = 0;
    CollectSpendableXfer(wallet, byAddr, nLocked);

    std::vector<XferCoin> chosen;
    if (mode == SWEEP_SEND_ALL) {
        if (fromAddress.empty()) {
            plan.error = "Choose the address to send from";
            return plan;
        }
        auto it = byAddr.find(fromAddress);
        if (it == byAddr.end() || it->second.empty()) {
            plan.error = "That address has no spendable XFER";
            return plan;
        }
        chosen = it->second;
    } else if (!fromAddress.empty()) {
        auto it = byAddr.find(fromAddress);
        if (it == byAddr.end() || it->second.empty()) {
            plan.error = "That address has no spendable XFER";
            return plan;
        }
        chosen = it->second;
    } else {
        for (auto& item : byAddr) {
            if (!AddressIsFragmented(item.second))
                continue;
            chosen.insert(chosen.end(), item.second.begin(), item.second.end());
        }
        if (chosen.empty()) {
            plan.error = "Nothing to consolidate";
            return plan;
        }
    }

    CTxDestination payDest;
    if (mode == SWEEP_SEND_ALL) {
        payDest = DecodeDestination(toAddress);
        if (!IsValidDestination(payDest)) {
            plan.error = "That destination is not a valid X Coin address";
            return plan;
        }
    }

    if (nLocked > 0)
        plan.note = strprintf("%d locked coin(s) were left where they are.", nLocked);

    const std::vector<std::vector<XferCoin>> batches = SplitForSweep(chosen);
    for (const std::vector<XferCoin>& batchCoins : batches) {
        CTxDestination dest = payDest;
        if (mode == SWEEP_CONSOLIDATE) {
            std::string err;
            if (!FreshAddress(wallet, false, dest, err)) {
                plan.error = err;
                plan.batches.clear();
                return plan;
            }
        }
        CTxDestination changeDest;
        std::string err;
        if (!FreshAddress(wallet, true, changeDest, err)) {
            plan.error = err;
            plan.batches.clear();
            return plan;
        }
        CSweepBatch batch;
        if (!QuoteBatch(wallet, batchCoins, dest, changeDest, batch, err)) {
            plan.error = err.empty() ? "Could not build that transaction" : err;
            plan.batches.clear();
            return plan;
        }
        plan.batches.push_back(batch);
    }

    plan.ok = !plan.batches.empty();
    if (!plan.ok && plan.error.empty())
        plan.error = "Nothing to send";
    return plan;
}

static std::string WithSent(const std::string& err, const std::vector<uint256>& txids)
{
    if (txids.empty())
        return err;
    std::string out = err + " Already sent:";
    for (const uint256& id : txids)
        out += " " + id.GetHex();
    return out;
}

bool CommitSweep(CWallet& wallet, const CSweepPlan& plan, std::vector<uint256>& txids, std::string& error)
{
    txids.clear();
    error.clear();
    if (!plan.ok || plan.batches.empty()) {
        error = plan.error.empty() ? "Nothing to send" : plan.error;
        return false;
    }

    for (const CSweepBatch& batch : plan.batches) {
        CAmount sum = 0;
        CCoinControl control;
        control.fAllowOtherInputs = false;
        const CTxDestination changeDest = DecodeDestination(batch.changeAddress);
        if (IsValidDestination(changeDest))
            control.destChange = changeDest;
        for (const COutPoint& op : batch.inputs) {
            const CWalletTx* prev = wallet.GetWalletTx(op.hash);
            if (!prev || op.n >= prev->tx->vout.size() || wallet.IsSpent(op.hash, op.n)) {
                error = WithSent("A coin in this preview was spent. Preview again.", txids);
                return false;
            }
            const CTxOut& txout = prev->tx->vout[op.n];
            if (!IsSweepableXfer(txout.scriptPubKey, txout.nValue)) {
                error = WithSent("A selected coin holds an asset and was not spent", txids);
                return false;
            }
            control.Select(op);
            sum += txout.nValue;
        }
        if (sum != batch.inputValue) {
            error = WithSent("The coins changed. Preview again.", txids);
            return false;
        }

        const CTxDestination dest = DecodeDestination(batch.destination);
        if (!IsValidDestination(dest)) {
            error = WithSent("That destination is not a valid X Coin address", txids);
            return false;
        }
        CRecipient recipient = {GetScriptForDestination(dest), sum, true};
        CWalletTx wtx;
        CReserveKey reservekey(&wallet);
        CAmount fee = 0;
        int changePos = -1;
        std::string err;
        if (!wallet.CreateTransaction({recipient}, wtx, reservekey, fee, changePos, err, control, true)) {
            error = WithSent(err.empty() ? "Could not build that transaction" : err, txids);
            return false;
        }
        if (fee != batch.fee) {
            error = WithSent("The fee changed. Preview again.", txids);
            return false;
        }
        CValidationState state;
        if (!wallet.CommitTransaction(wtx, reservekey, g_connman.get(), state)) {
            error = state.GetRejectReason();
            if (error.empty())
                error = "The transaction was rejected";
            error = WithSent(error, txids);
            return false;
        }
        txids.push_back(wtx.GetHash());
    }
    return true;
}
