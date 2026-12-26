// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "wallet/payjoinwallet.h"

#include "base58.h"
#include "chainparams.h"
#include "consensus/validation.h"
#include "core_io.h"
#include "httpserver.h"
#include "net.h"
#include "payjoin.h"
#include "policy/policy.h"
#include "random.h"
#include "rpc/protocol.h"
#include "rpc/rpcpsbt.h"
#include "rpc/mining.h"
#include "rpc/safemode.h"
#include "rpc/server.h"
#include "scheduler.h"
#include "support/events.h"
#include "txmempool.h"
#include "util.h"
#include "utilmoneystr.h"
#include "utilstrencodings.h"
#include "validation.h"
#include "wallet/fees.h"
#include "wallet/psbtwallet.h"
#include "wallet/rpcwallet.h"
#include "wallet/wallet.h"

#include <event2/buffer.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>

#include <univalue.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <set>

/** An address handed out with a PayJoin endpoint */
struct PayjoinSession
{
    std::string strWallet;
    CScript scriptPayment;
    std::string strAddress;
    CAmount nAmount = 0;
    int64_t nExpires = 0;
    bool fUsed = false;
    uint256 hashOriginal;
    uint256 hashProposal;
    COutPoint coin;
    CTransactionRef txOriginal;
};

static std::mutex cs_payjoin;
static std::map<std::string, PayjoinSession> g_payjoin_sessions;
static std::set<COutPoint> g_payjoin_seen;
static CScheduler* g_payjoin_scheduler = nullptr;

static int64_t PayjoinFallbackSeconds()
{
    return std::max<int64_t>(1, gArgs.GetArg("-payjoinfallback", DEFAULT_PAYJOIN_FALLBACK));
}

static bool Fail(std::string& code, std::string& message, const std::string& c, const std::string& m)
{
    code = c;
    message = m;
    return false;
}

/** Sends a transaction like sendrawtransaction does; the wallets see it through the mempool */
static bool BroadcastPayjoinTx(const CTransactionRef& tx, std::string& error)
{
    LOCK(cs_main);
    const uint256 hash = tx->GetHash();
    if (!mempool.exists(hash)) {
        CValidationState state;
        bool fMissingInputs = false;
        if (!AcceptToMemoryPool(mempool, state, tx, &fMissingInputs, nullptr, false, maxTxFee)) {
            error = fMissingInputs ? "missing inputs" : FormatStateMessage(state);
            return false;
        }
    }
    if (g_connman) {
        CInv inv(MSG_TX, hash);
        g_connman->ForEachNode([&inv](CNode* pnode) { pnode->PushInventory(inv); });
    }
    return true;
}

static CMutableTransaction ExtractFinal(const PartiallySignedTransaction& psbt)
{
    CMutableTransaction tx(*psbt.tx);
    for (unsigned int i = 0; i < tx.vin.size(); ++i)
        tx.vin[i].scriptSig = psbt.inputs[i].final_script_sig;
    return tx;
}

//! Receiver: broadcasts the original if neither it nor the proposal got anywhere
static void PayjoinFallback(const std::string& id)
{
    CTransactionRef tx;
    uint256 hashProposal;
    COutPoint coin;
    std::string strWallet;
    {
        std::lock_guard<std::mutex> lock(cs_payjoin);
        auto it = g_payjoin_sessions.find(id);
        if (it == g_payjoin_sessions.end() || !it->second.txOriginal) return;
        tx = it->second.txOriginal;
        hashProposal = it->second.hashProposal;
        coin = it->second.coin;
        strWallet = it->second.strWallet;
    }
    bool fDone = false;
    {
        LOCK(cs_main);
        fDone = mempool.exists(tx->GetHash()) || mempool.exists(hashProposal);
        for (CWalletRef pwallet : vpwallets) {
            LOCK(pwallet->cs_wallet);
            if (pwallet->GetWalletTx(tx->GetHash()) || pwallet->GetWalletTx(hashProposal)) fDone = true;
        }
        // An input spent elsewhere: nothing to broadcast
        for (const CTxIn& in : tx->vin)
            if (pcoinsTip->AccessCoin(in.prevout).IsSpent() || mempool.isSpent(in.prevout)) fDone = true;
    }
    if (!fDone) {
        std::string error;
        if (BroadcastPayjoinTx(tx, error))
            LogPrintf("PayJoin: broadcast the original %s of session %s (fallback)\n", tx->GetHash().ToString(), id);
        else
            LogPrintf("PayJoin: the original %s of session %s can't be broadcast: %s\n", tx->GetHash().ToString(), id, error);
    }
    // The coin we offered is free again unless the PayJoin spent it
    for (CWalletRef pwallet : vpwallets) {
        if (pwallet->GetName() != strWallet) continue;
        LOCK2(cs_main, pwallet->cs_wallet);
        if (!mempool.exists(hashProposal) && !pwallet->GetWalletTx(hashProposal))
            pwallet->UnlockCoin(coin);
    }
}

bool PayjoinReceiverProcess(CWallet* pwallet, const PartiallySignedTransaction& original, const PayjoinParams& params,
                            const CScript& paymentScript, CAmount nMinAmount, PartiallySignedTransaction& proposal,
                            COutPoint& coinUsed, std::string& code, std::string& message)
{
    if (params.nVersion != PAYJOIN_VERSION)
        return Fail(code, message, PAYJOIN_ERR_VERSION, "This version of payjoin is not supported.");
    int nPaymentIndex;
    if (!CheckPayjoinOriginal(original, paymentScript, nMinAmount, nPaymentIndex, code, message))
        return false;
    uint256 hashGenesis;
    if (original.GetChain(hashGenesis) && hashGenesis != GetParams().GenesisBlock().GetHash())
        return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original is for another chain");

    const CTransactionRef txOriginal = MakeTransactionRef(ExtractFinal(original));
    LOCK2(cs_main, pwallet->cs_wallet);
    if (pwallet->IsLocked())
        return Fail(code, message, PAYJOIN_ERR_UNAVAILABLE, "the receiver's wallet is locked");
    for (const CTxIn& in : txOriginal->vin) {
        if (pwallet->IsMine(in) != ISMINE_NO)
            return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original spends a coin of the receiver");
    }
    {
        std::lock_guard<std::mutex> lock(cs_payjoin);
        for (const CTxIn& in : txOriginal->vin)
            if (g_payjoin_seen.count(in.prevout))
                return Fail(code, message, PAYJOIN_ERR_REJECTED, "an input of the original was seen before");
    }
    for (const CTxIn& in : txOriginal->vin)
        if (mempool.isSpent(in.prevout))
            return Fail(code, message, PAYJOIN_ERR_REJECTED, "an input of the original was seen before");
    {
        CValidationState state;
        bool fMissingInputs = false;
        if (!AcceptToMemoryPool(mempool, state, txOriginal, &fMissingInputs, nullptr, false, maxTxFee, true))
            return Fail(code, message, PAYJOIN_ERR_REJECTED, "the original can't be broadcast: " +
                        (fMissingInputs ? std::string("missing inputs") : FormatStateMessage(state)));
    }

    // One plain coin of ours, confirmed, P2PKH; avoid the "unnecessary input" look where we can
    std::vector<COutput> vCoins;
    pwallet->AvailableCoins(vCoins, true, nullptr, 1, MAX_MONEY, MAX_MONEY, 0, 1);
    CAmount nMinOut = MAX_MONEY;
    for (const CTxOut& o : txOriginal->vout) nMinOut = std::min(nMinOut, o.nValue);
    CAmount nMinIn = MAX_MONEY;
    for (unsigned int i = 0; i < original.tx->vin.size(); ++i) {
        CTxOut utxo;
        original.GetInputUTXO(utxo, i);
        nMinIn = std::min(nMinIn, utxo.nValue);
    }
    std::vector<const COutput*> vGood, vAny;
    for (const COutput& c : vCoins) {
        const CTxOut& out = c.tx->tx->vout[c.i];
        if (!c.fSpendable || !out.scriptPubKey.IsPayToPublicKeyHash() || IsDust(out, ::dustRelayFee)) continue;
        if (pwallet->IsLockedCoin(c.tx->GetHash(), c.i)) continue;
        vAny.push_back(&c);
        if (std::min(nMinIn, out.nValue) <= nMinOut) vGood.push_back(&c);
    }
    const std::vector<const COutput*>& vPick = vGood.empty() ? vAny : vGood;
    if (vPick.empty())
        return Fail(code, message, PAYJOIN_ERR_UNAVAILABLE, "the receiver has no coin to add");
    const COutput* pCoin = vPick[GetRandInt(vPick.size())];
    const unsigned int nInsert = GetRandInt(original.tx->vin.size() + 1);
    const CAmount nDust = GetDustThreshold(original.tx->vout[0], ::dustRelayFee);
    if (!BuildPayjoinProposal(original, params, nPaymentIndex, pCoin->tx->tx, pCoin->i, nInsert, nDust, proposal, code, message))
        return false;

    PSBTInputStatus status;
    if (!SignPSBTInput(pwallet, proposal, nInsert, SIGHASH_ALL, true, true, status) || !proposal.inputs[nInsert].IsFinal())
        return Fail(code, message, PAYJOIN_ERR_UNAVAILABLE, "the receiver could not sign its input");
    PSBTInput& ours = proposal.inputs[nInsert];
    ours.partial_sigs.clear();
    ours.hd_keypaths.clear();
    ours.redeem_script.clear();
    ours.sighash_type = 0;

    coinUsed = COutPoint(pCoin->tx->GetHash(), pCoin->i);
    pwallet->LockCoin(coinUsed);
    {
        std::lock_guard<std::mutex> lock(cs_payjoin);
        for (const CTxIn& in : txOriginal->vin) g_payjoin_seen.insert(in.prevout);
    }
    return true;
}

static std::string ErrorJSON(const std::string& code, const std::string& message)
{
    UniValue err(UniValue::VOBJ);
    err.pushKV("errorCode", code);
    err.pushKV("message", message);
    if (code == PAYJOIN_ERR_VERSION) {
        UniValue supported(UniValue::VARR);
        supported.push_back(PAYJOIN_VERSION);
        err.pushKV("supported", supported);
    }
    return err.write();
}

static bool PayjoinHTTPHandler(HTTPRequest* req, const std::string& strPath)
{
    req->WriteHeader("Access-Control-Allow-Origin", "*");
    std::string id = strPath, query;
    size_t q = strPath.find('?');
    if (q != std::string::npos) {
        id = strPath.substr(0, q);
        query = strPath.substr(q + 1);
    }
    auto reply_error = [&](const std::string& code, const std::string& message) {
        req->WriteHeader("Content-Type", "application/json");
        // BIP 78: the well-known text only; never details of our wallet
        std::string text = PayjoinWellKnownErrorText(code);
        req->WriteReply(HTTP_BAD_REQUEST, ErrorJSON(code, text.empty() ? message : text));
        LogPrintf("PayJoin: session %s refused (%s): %s\n", id.substr(0, 8), code, message);
        return true;
    };
    PayjoinParams params;
    std::string error;
    if (!params.FromQuery(query, error))
        return reply_error(PAYJOIN_ERR_REJECTED, error);
    if (params.nVersion != PAYJOIN_VERSION)
        return reply_error(PAYJOIN_ERR_VERSION, "version");

    PayjoinSession session;
    {
        std::lock_guard<std::mutex> lock(cs_payjoin);
        auto it = g_payjoin_sessions.find(id);
        if (it == g_payjoin_sessions.end() || it->second.fUsed || it->second.nExpires < GetTime())
            return reply_error(PAYJOIN_ERR_UNAVAILABLE, "no such open session");
        it->second.fUsed = true; // one original per session
        session = it->second;
    }
    CWallet* pwallet = nullptr;
    for (CWalletRef w : vpwallets)
        if (w->GetName() == session.strWallet) pwallet = w;
    if (!pwallet)
        return reply_error(PAYJOIN_ERR_UNAVAILABLE, "wallet not loaded");

    std::string body = req->ReadBody();
    body.erase(body.find_last_not_of(" \r\n\t") + 1);
    PartiallySignedTransaction original, proposal;
    if (body.size() > PAYJOIN_MAX_PSBT_SIZE * 4 / 3 + 4 || !DecodeBase64PSBT(original, body, error))
        return reply_error(PAYJOIN_ERR_REJECTED, "not a PSBT: " + error);
    COutPoint coin;
    std::string code, message;
    if (!PayjoinReceiverProcess(pwallet, original, params, session.scriptPayment, session.nAmount, proposal, coin, code, message)) {
        if (code != PAYJOIN_ERR_REJECTED) {
            std::lock_guard<std::mutex> lock(cs_payjoin);
            g_payjoin_sessions[id].fUsed = false; // the sender may try again or pay without PayJoin
        }
        return reply_error(code, message);
    }
    const CTransactionRef txOriginal = MakeTransactionRef(ExtractFinal(original));
    {
        std::lock_guard<std::mutex> lock(cs_payjoin);
        PayjoinSession& s = g_payjoin_sessions[id];
        s.txOriginal = txOriginal;
        s.hashOriginal = txOriginal->GetHash();
        s.hashProposal = proposal.tx->GetHash(); // the txid does not depend on the scriptSigs
        s.coin = coin;
    }
    if (g_payjoin_scheduler)
        g_payjoin_scheduler->scheduleFromNow(std::bind(PayjoinFallback, id), PayjoinFallbackSeconds() * 1000);
    LogPrintf("PayJoin: session %s answered the original %s with proposal %s\n", id.substr(0, 8),
              txOriginal->GetHash().ToString(), proposal.tx->GetHash().ToString());
    req->WriteHeader("Content-Type", "text/plain");
    req->WriteReply(HTTP_OK, EncodeBase64PSBT(proposal));
    return true;
}

void StartPayjoinReceiver(CScheduler& scheduler)
{
    g_payjoin_scheduler = &scheduler;
    if (gArgs.GetArg("-payjoinport", 0) > 0)
        RegisterPayjoinHTTPHandler(PayjoinHTTPHandler);
}

void StopPayjoinReceiver()
{
    UnregisterPayjoinHTTPHandler();
    g_payjoin_scheduler = nullptr;
}

/* ---------- sender ---------- */

struct PayjoinHTTPReply
{
    int status = 0;
    int error = -1;
    bool fTooLarge = false;
    std::string body;
};

//! The most the sender reads of the receiver's answer: no more than a proposal can be (as the receiver reads the original)
static const size_t PAYJOIN_MAX_ANSWER_SIZE = PAYJOIN_MAX_PSBT_SIZE * 2;

static void payjoin_http_done(struct evhttp_request* req, void* ctx)
{
    PayjoinHTTPReply* reply = static_cast<PayjoinHTTPReply*>(ctx);
    if (!req) return;
    reply->status = evhttp_request_get_response_code(req);
    struct evbuffer* buf = evhttp_request_get_input_buffer(req);
    if (buf) {
        const size_t size = evbuffer_get_length(buf);
        if (size > PAYJOIN_MAX_ANSWER_SIZE) {
            reply->fTooLarge = true;
        } else {
            const char* data = (const char*)evbuffer_pullup(buf, size);
            if (data) reply->body = std::string(data, size);
        }
        evbuffer_drain(buf, size);
    }
}

#if LIBEVENT_VERSION_NUMBER >= 0x02010300
static void payjoin_http_error(enum evhttp_request_error err, void* ctx)
{
    static_cast<PayjoinHTTPReply*>(ctx)->error = err;
}
#endif

//! POSTs the original to a loopback endpoint
static bool PostPayjoin(const PayjoinEndpoint& ep, const std::string& query, const std::string& body, int nTimeout,
                        PayjoinHTTPReply& reply, std::string& error)
{
    raii_event_base base = obtain_event_base();
    raii_evhttp_connection evcon = obtain_evhttp_connection_base(base.get(), ep.host, ep.port);
    evhttp_connection_set_timeout(evcon.get(), nTimeout);
    // libevent stops reading an answer past this (the request then fails); the callback checks it again
    evhttp_connection_set_max_body_size(evcon.get(), PAYJOIN_MAX_ANSWER_SIZE);
    raii_evhttp_request req = obtain_evhttp_request(payjoin_http_done, (void*)&reply);
    if (!req) {
        error = "can't create the request";
        return false;
    }
#if LIBEVENT_VERSION_NUMBER >= 0x02010300
    evhttp_request_set_error_cb(req.get(), payjoin_http_error);
#endif
    struct evkeyvalq* headers = evhttp_request_get_output_headers(req.get());
    evhttp_add_header(headers, "Host", ep.host.c_str());
    evhttp_add_header(headers, "Connection", "close");
    evhttp_add_header(headers, "Content-Type", "text/plain");
    evbuffer_add(evhttp_request_get_output_buffer(req.get()), body.data(), body.size());
    std::string path = ep.path + (ep.path.find('?') == std::string::npos ? "?" : "&") + query;
    int r = evhttp_make_request(evcon.get(), req.get(), EVHTTP_REQ_POST, path.c_str());
    req.release();
    if (r != 0) {
        error = "can't send the request";
        return false;
    }
    event_base_dispatch(base.get());
    if (reply.fTooLarge) {
        error = "the endpoint answered with more than a proposal can be";
        return false;
    }
    if (reply.status == 0) {
        error = "no answer from the endpoint (or an answer larger than a proposal can be)";
        return false;
    }
    return true;
}

static CWallet* WalletOrThrow(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        throw JSONRPCError(RPC_WALLET_NOT_FOUND, "No wallet");
    return pwallet;
}

static std::string ChainScheme()
{
    return "raven";
}

struct PayjoinOriginal
{
    PayjoinURI uri;
    CScript scriptPayment;
    PartiallySignedTransaction psbt;
    PayjoinParams params;
    CAmount nFee = 0;
};

//! Builds, funds, signs and finalizes the original for a URI
static PayjoinOriginal CreateOriginal(CWallet* pwallet, const UniValue& uriParam, const UniValue& options)
{
    PayjoinOriginal o;
    std::string error;
    if (!ParsePayjoinURI(uriParam.get_str(), ChainScheme(), o.uri, error))
        throw JSONRPCError(RPC_INVALID_PARAMETER, error);
    CTxDestination dest = DecodeDestination(o.uri.address);
    if (!IsValidDestination(dest))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "The URI's address is not valid on this network");
    o.scriptPayment = GetScriptForDestination(dest);
    if (!IsPayjoinCoinScript(o.scriptPayment))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "PayJoin pays only pay-to-pubkey-hash or pay-to-script-hash addresses");
    CAmount nAmount = o.uri.amount;
    if (options.isObject() && options.exists("amount")) {
        CAmount n = AmountFromValue(options["amount"]);
        if (nAmount && n != nAmount)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "amount differs from the URI's");
        nAmount = n;
    }
    if (nAmount <= 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "No amount: the URI has none and options.amount is not given");

    PSBTFundOptions fund;
    bool fReplaceable = fWalletRbf;
    bool fAllowSubstitution = false;
    if (options.isObject()) {
        RPCTypeCheckObj(options,
            {
                {"amount", UniValueType()},
                {"feeRate", UniValueType()},
                {"conf_target", UniValueType(UniValue::VNUM)},
                {"replaceable", UniValueType(UniValue::VBOOL)},
                {"allow_output_substitution", UniValueType(UniValue::VBOOL)},
                {"fallback", UniValueType(UniValue::VBOOL)},
                {"timeout", UniValueType(UniValue::VNUM)},
            },
            true, true);
        if (options.exists("feeRate")) {
            fund.coinControl.m_feerate = CFeeRate(AmountFromValue(options["feeRate"]));
            fund.coinControl.fOverrideFeeRate = true;
        }
        if (options.exists("conf_target"))
            fund.coinControl.m_confirm_target = ParseConfirmTarget(options["conf_target"]);
        if (options.exists("replaceable")) fReplaceable = options["replaceable"].get_bool();
        if (options.exists("allow_output_substitution")) fAllowSubstitution = options["allow_output_substitution"].get_bool();
    }

    CMutableTransaction tx;
    tx.vout.push_back(CTxOut(nAmount, o.scriptPayment));
    PSBTFundResult funded;
    {
        LOCK2(cs_main, pwallet->cs_wallet);
        EnsureWalletIsUnlocked(pwallet);
        // Only pay-to-pubkey-hash coins can take part (coinbases pay to a public key, assets are refused): choose them
        // here, in random order, until the amount and a fee for the inputs and two outputs are covered
        std::vector<COutput> vCoins;
        pwallet->AvailableCoins(vCoins, true, nullptr, 1, MAX_MONEY, MAX_MONEY, 0, 1);
        std::vector<const COutput*> vPlain;
        for (const COutput& c : vCoins) {
            const CTxOut& out = c.tx->tx->vout[c.i];
            if (c.fSpendable && out.scriptPubKey.IsPayToPublicKeyHash() && !IsDust(out, ::dustRelayFee) &&
                !pwallet->IsLockedCoin(c.tx->GetHash(), c.i))
                vPlain.push_back(&c);
        }
        Shuffle(vPlain.begin(), vPlain.end(), FastRandomContext()); // std::random_shuffle is deprecated (removed in C++17)
        std::map<COutPoint, CTxOut> mapInputs;
        CAmount nIn = 0;
        for (const COutput* c : vPlain) {
            const unsigned int nBytes = 10 + PAYJOIN_INPUT_SIZE * (tx.vin.size() + 1) + 34 * 2;
            if (nIn >= nAmount + GetMinimumFee(nBytes, fund.coinControl, ::mempool, ::feeEstimator, nullptr)) break;
            const COutPoint op(c->tx->GetHash(), c->i);
            tx.vin.push_back(CTxIn(op));
            mapInputs[op] = c->tx->tx->vout[c->i];
            nIn += c->tx->tx->vout[c->i].nValue;
        }
        if (!FundPSBTTransaction(pwallet, tx, mapInputs, fund, funded, error))
            throw JSONRPCError(RPC_WALLET_ERROR, error);
        const uint32_t nSequence = fReplaceable ? 0xfffffffd : CTxIn::SEQUENCE_FINAL;
        for (CTxIn& in : tx.vin) in.nSequence = nSequence;

        o.psbt = CreatePSBT(tx);
        bool fComplete = false;
        std::vector<PSBTInputStatus> statuses;
        if (!FillPSBT(pwallet, o.psbt, SIGHASH_ALL, true, false, true, fComplete, statuses, error))
            throw JSONRPCError(RPC_WALLET_ERROR, error);
        if (!fComplete)
            throw JSONRPCError(RPC_WALLET_ERROR, "The wallet could not sign the original");
    }
    for (unsigned int i = 0; i < o.psbt.tx->vin.size(); ++i) {
        CTxOut utxo;
        if (!o.psbt.GetInputUTXO(utxo, i) || !utxo.scriptPubKey.IsPayToPublicKeyHash())
            throw JSONRPCError(RPC_WALLET_ERROR, "PayJoin needs pay-to-pubkey-hash coins; the wallet chose another kind");
    }
    for (const CTxOut& out : o.psbt.tx->vout)
        if (!IsPayjoinCoinScript(out.scriptPubKey))
            throw JSONRPCError(RPC_WALLET_ERROR, "The original has an output that can't take part in a PayJoin");
    GetPayjoinFee(o.psbt, o.nFee);
    const unsigned int nSize = GetPayjoinFinalSize(o.psbt);
    if (funded.nChangePosition >= 0) {
        o.params.nFeeOutput = funded.nChangePosition;
        o.params.nMaxFeeContribution = (CAmount)((__int128)o.nFee * PAYJOIN_INPUT_SIZE / nSize);
    }
    // The receiver keeps our rate; leave room for signatures one byte longer when we sign again
    o.params.nMinFeeRatePerK = (CAmount)((__int128)o.nFee * 1000 / (nSize + 2 * o.psbt.tx->vin.size() + 2));
    o.params.fDisableOutputSubstitution = !(fAllowSubstitution && o.uri.fOutputSubstitution);
    return o;
}

//! Sender: checks a proposal, signs it; returns the final transaction
static bool SignProposal(CWallet* pwallet, const PayjoinOriginal& o, PartiallySignedTransaction proposal,
                         CMutableTransaction& txFinal, std::string& id, std::string& message)
{
    if (!CheckPayjoinProposal(o.psbt, proposal, o.params, o.scriptPayment, id, message))
        return false;
    RestorePayjoinSenderInputs(o.psbt, proposal);
    {
        LOCK2(cs_main, pwallet->cs_wallet);
        unsigned int j = 0;
        for (unsigned int i = 0; i < proposal.tx->vin.size(); ++i) {
            if (j >= o.psbt.tx->vin.size() || proposal.tx->vin[i].prevout != o.psbt.tx->vin[j].prevout) continue;
            ++j;
            PSBTInputStatus status;
            if (!SignPSBTInput(pwallet, proposal, i, SIGHASH_ALL, true, true, status)) {
                id = "sign-failed";
                message = strprintf("could not sign input %u", i);
                return false;
            }
        }
    }
    for (unsigned int i = 0; i < proposal.tx->vin.size(); ++i) {
        if (!VerifyFinalPSBTInput(proposal, i)) {
            id = "bad-signature";
            message = strprintf("input %u does not verify", i);
            return false;
        }
    }
    txFinal = ExtractFinal(proposal);
    CAmount nFee = 0;
    GetPayjoinFee(proposal, nFee);
    const unsigned int nSize = ::GetSerializeSize(txFinal, SER_NETWORK, PROTOCOL_VERSION | SERIALIZE_TRANSACTION_NO_WITNESS);
    if (o.params.nMinFeeRatePerK >= 0 && (__int128)nFee * 1000 < (__int128)o.params.nMinFeeRatePerK * nSize) {
        id = "fee-rate-below-min";
        message = "the signed PayJoin pays less than the minimum fee rate";
        return false;
    }
    return true;
}

static UniValue ParamsToUniv(const PayjoinParams& p)
{
    UniValue r(UniValue::VOBJ);
    r.pushKV("v", p.nVersion);
    r.pushKV("additionalfeeoutputindex", p.nFeeOutput);
    r.pushKV("maxadditionalfeecontribution", ValueFromAmount(std::max<CAmount>(0, p.nMaxFeeContribution)));
    r.pushKV("minfeerate", ValueFromAmount(std::max<CAmount>(0, p.nMinFeeRatePerK)));
    r.pushKV("disableoutputsubstitution", UniValue(p.fDisableOutputSubstitution));
    return r;
}

static const std::string OPTIONS_HELP =
    "     \"amount\": x.xxx,              (numeric, optional) amount when the URI has none\n"
    "     \"feeRate\": x.xxx,             (numeric, optional) fee rate of the original per kB\n"
    "     \"conf_target\": n,             (numeric, optional) confirmation target for the fee estimate\n"
    "     \"replaceable\": b,             (boolean, optional, default=-walletrbf) signal BIP 125 replaceability\n"
    "     \"allow_output_substitution\": b, (boolean, optional, default=false) let the receiver change its output (only if the URI allows it)\n";

UniValue payjoincreateoriginal(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        return NullUniValue;
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 2)
        throw std::runtime_error(
            "payjoincreateoriginal \"uri\" ( options )\n"
            "\nBuilds and signs the original of a PayJoin (BIP 78) for a URI with pj=, without sending anything.\n"
            "For senders that talk to the endpoint themselves; payjoinsend does everything.\n"
            + HelpRequiringPassphrase(pwallet) +
            "\nArguments:\n"
            "1. \"uri\"     (string, required) raven:<address>?amount=..&pj=..\n"
            "2. options   (object, optional)\n" + OPTIONS_HELP +
            "\nResult:\n"
            "{\n"
            "  \"psbt\": \"base64\",   (string) the original, finalized; POST it to the endpoint\n"
            "  \"hex\": \"hex\",       (string) the original as a transaction (the fallback)\n"
            "  \"endpoint\": \"url\",  (string) pj=\n"
            "  \"query\": \"...\",     (string) the query to append to the endpoint\n"
            "  \"params\": {...}     (object) the same values\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("payjoincreateoriginal", "\"raven:RXXXX?amount=1&pj=http://127.0.0.1:8770/pj/abc\"")
        );
    RPCTypeCheckArgument(request.params[0], UniValue::VSTR);
    PayjoinOriginal o = CreateOriginal(pwallet, request.params[0], request.params[1]);
    UniValue r(UniValue::VOBJ);
    r.pushKV("psbt", EncodeBase64PSBT(o.psbt));
    r.pushKV("hex", EncodeHexTx(CTransaction(ExtractFinal(o.psbt))));
    r.pushKV("endpoint", o.uri.endpoint);
    r.pushKV("query", o.params.ToQuery());
    r.pushKV("params", ParamsToUniv(o.params));
    return r;
}

static PayjoinParams ParamsFromQueryOrThrow(const UniValue& v)
{
    PayjoinParams p;
    std::string error;
    if (!v.isNull() && !p.FromQuery(v.get_str(), error))
        throw JSONRPCError(RPC_INVALID_PARAMETER, error);
    return p;
}

UniValue payjoinsignproposal(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        return NullUniValue;
    if (request.fHelp || request.params.size() < 4 || request.params.size() > 4)
        throw std::runtime_error(
            "payjoinsignproposal \"original\" \"proposal\" \"address\" \"query\"\n"
            "\nChecks a receiver's PayJoin proposal against the original (every BIP 78 sender check) and signs the\n"
            "wallet's inputs. Nothing is broadcast.\n"
            + HelpRequiringPassphrase(pwallet) +
            "\nArguments:\n"
            "1. \"original\"  (string, required) the original PSBT (from payjoincreateoriginal)\n"
            "2. \"proposal\"  (string, required) the receiver's answer\n"
            "3. \"address\"   (string, required) the receiver's address of the URI\n"
            "4. \"query\"     (string, required) the query that was sent (from payjoincreateoriginal)\n"
            "\nResult:\n"
            "{\n"
            "  \"ok\": true|false,     (boolean) the proposal passed the checks and is signed\n"
            "  \"hex\": \"hex\",         (string, if ok) the PayJoin transaction\n"
            "  \"error\": \"id\",        (string, if not) the failed check, e.g. fee-decreased\n"
            "  \"message\": \"text\"     (string, if not)\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("payjoinsignproposal", "\"original\" \"proposal\" \"RXXXX\" \"v=1\"")
        );
    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VSTR, UniValue::VSTR, UniValue::VSTR});
    PayjoinOriginal o;
    o.psbt = PSBTFromParam(request.params[0]);
    std::string error;
    PartiallySignedTransaction proposal;
    if (!DecodeBase64PSBT(proposal, request.params[1].get_str(), error))
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "proposal: " + error);
    CTxDestination dest = DecodeDestination(request.params[2].get_str());
    if (!IsValidDestination(dest))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid address");
    o.scriptPayment = GetScriptForDestination(dest);
    o.params = ParamsFromQueryOrThrow(request.params[3]);
    EnsureWalletIsUnlocked(pwallet);
    CMutableTransaction txFinal;
    std::string id, message;
    UniValue r(UniValue::VOBJ);
    if (SignProposal(pwallet, o, proposal, txFinal, id, message)) {
        r.pushKV("ok", UniValue(true));
        r.pushKV("hex", EncodeHexTx(CTransaction(txFinal)));
    } else {
        r.pushKV("ok", UniValue(false));
        r.pushKV("error", id);
        r.pushKV("message", message);
    }
    return r;
}

UniValue payjoinsend(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        return NullUniValue;
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 2)
        throw std::runtime_error(
            "payjoinsend \"uri\" ( options )\n"
            "\nPays a URI with a PayJoin endpoint (BIP 78): builds and signs the original, sends it to the endpoint,\n"
            "checks the receiver's proposal, signs and broadcasts the PayJoin. On any failure it broadcasts the\n"
            "original instead (unless fallback is false). Coins only. This node reaches loopback endpoints only\n"
            "(http://127.0.0.1, [::1], localhost): the receiver's own node or a proxy the user runs.\n"
            + HelpRequiringPassphrase(pwallet) +
            "\nArguments:\n"
            "1. \"uri\"     (string, required) raven:<address>?amount=..&pj=..\n"
            "2. options   (object, optional)\n" + OPTIONS_HELP +
            "     \"fallback\": b,                (boolean, optional, default=true) broadcast the original if the PayJoin fails\n"
            "     \"timeout\": n,                 (numeric, optional, default=60) seconds to wait for the endpoint\n"
            "\nResult:\n"
            "{\n"
            "  \"txid\": \"hex\",          (string) the transaction that was broadcast (absent if none)\n"
            "  \"payjoin\": true|false,  (boolean) whether it is the PayJoin\n"
            "  \"original_txid\": \"hex\", (string)\n"
            "  \"error\": \"id\",          (string, if not a PayJoin) why: a receiver code (unavailable, not-enough-money,\n"
            "                           version-unsupported, original-psbt-rejected, unknown), a failed check, or a transport error\n"
            "  \"message\": \"text\"       (string, if not a PayJoin) our description (never the receiver's own text)\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("payjoinsend", "\"raven:RXXXX?amount=1&pj=http://127.0.0.1:8770/pj/abc\"")
            + HelpExampleRpc("payjoinsend", "\"raven:RXXXX?amount=1&pj=http://127.0.0.1:8770/pj/abc\"")
        );
    ObserveSafeMode();
    RPCTypeCheckArgument(request.params[0], UniValue::VSTR);
    bool fFallback = true;
    int nTimeout = 60;
    if (request.params[1].isObject()) {
        if (request.params[1].exists("fallback")) fFallback = request.params[1]["fallback"].get_bool();
        if (request.params[1].exists("timeout")) nTimeout = std::max(1, std::min(600, request.params[1]["timeout"].get_int()));
    }
    std::string error;
    PayjoinOriginal o;
    {
        // the endpoint is checked before anything is built
        PayjoinURI uri;
        if (!ParsePayjoinURI(request.params[0].get_str(), ChainScheme(), uri, error))
            throw JSONRPCError(RPC_INVALID_PARAMETER, error);
        PayjoinEndpoint ep;
        if (!ParsePayjoinEndpoint(uri.endpoint, ep, error) || !ep.fLoopback)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "This node can only reach a loopback PayJoin endpoint (" +
                (error.empty() ? std::string("not loopback") : error) + "); pay without PayJoin, or use a wallet with HTTPS");
    }
    o = CreateOriginal(pwallet, request.params[0], request.params[1]);
    PayjoinEndpoint ep;
    ParsePayjoinEndpoint(o.uri.endpoint, ep, error);
    const CTransactionRef txOriginal = MakeTransactionRef(ExtractFinal(o.psbt));

    std::string id, message;
    CMutableTransaction txFinal;
    bool fPayjoin = false;
    PayjoinHTTPReply reply;
    if (!PostPayjoin(ep, o.params.ToQuery(), EncodeBase64PSBT(o.psbt), nTimeout, reply, error)) {
        id = "transport";
        message = error;
    } else if (reply.status != HTTP_OK) {
        UniValue err;
        std::string code = "unknown";
        if (err.read(reply.body) && err.isObject() && err.exists("errorCode") && err["errorCode"].isStr() &&
            !PayjoinWellKnownErrorText(err["errorCode"].get_str()).empty())
            code = err["errorCode"].get_str();
        id = code;
        message = code == "unknown" ? strprintf("the endpoint answered HTTP %d", reply.status) : PayjoinWellKnownErrorText(code);
    } else {
        std::string body = reply.body;
        body.erase(body.find_last_not_of(" \r\n\t") + 1);
        PartiallySignedTransaction proposal;
        if (!DecodeBase64PSBT(proposal, body, error)) {
            id = "bad-psbt";
            message = "the endpoint's answer is not a PSBT";
        } else {
            fPayjoin = SignProposal(pwallet, o, proposal, txFinal, id, message);
        }
    }

    UniValue r(UniValue::VOBJ);
    r.pushKV("original_txid", txOriginal->GetHash().GetHex());
    if (fPayjoin) {
        CTransactionRef tx = MakeTransactionRef(std::move(txFinal));
        if (BroadcastPayjoinTx(tx, error)) {
            r.pushKV("txid", tx->GetHash().GetHex());
            r.pushKV("payjoin", UniValue(true));
            LogPrintf("PayJoin: sent %s (original %s)\n", tx->GetHash().ToString(), txOriginal->GetHash().ToString());
            return r;
        }
        id = "broadcast";
        message = "the PayJoin was refused by the mempool: " + error;
    }
    r.pushKV("payjoin", UniValue(false));
    r.pushKV("error", id);
    r.pushKV("message", message);
    LogPrintf("PayJoin: no PayJoin (%s: %s)%s\n", id, message, fFallback ? ", sending the original" : "");
    if (fFallback) {
        if (!BroadcastPayjoinTx(txOriginal, error))
            throw JSONRPCError(RPC_TRANSACTION_REJECTED, "PayJoin failed (" + id + ") and the original was refused: " + error);
        r.pushKV("txid", txOriginal->GetHash().GetHex());
    }
    return r;
}

UniValue payjoinreceive(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        return NullUniValue;
    if (request.fHelp || request.params.size() > 3)
        throw std::runtime_error(
            "payjoinreceive ( amount \"label\" options )\n"
            "\nOpens a PayJoin (BIP 78) session on a new address and returns its URI. The node answers senders on its\n"
            "loopback endpoint (-payjoinport); -payjoinurl names the public face of a proxy the user runs.\n"
            "The wallet adds one of its coins to the payment and signs it while answering, so it must stay unlocked.\n"
            "\nArguments:\n"
            "1. amount     (numeric, optional) amount to ask for\n"
            "2. \"label\"    (string, optional) label of the new address\n"
            "3. options    (object, optional)\n"
            "     \"expires\": n     (numeric, optional, default=3600) seconds the session stays open\n"
            "     \"pjos\": b        (boolean, optional, default=false) allow output substitution in the URI (this node never substitutes)\n"
            "\nResult:\n"
            "{\n"
            "  \"uri\": \"raven:...\",  (string) the URI to give the sender\n"
            "  \"address\": \"...\",    (string)\n"
            "  \"endpoint\": \"url\",   (string)\n"
            "  \"session\": \"id\",     (string)\n"
            "  \"expires\": n         (numeric) unix time\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("payjoinreceive", "1.5 \"shop\"")
        );
    const int nPort = gArgs.GetArg("-payjoinport", 0);
    if (nPort <= 0)
        throw JSONRPCError(RPC_MISC_ERROR, "The PayJoin endpoint is off: start the node with -payjoinport=<port>");
    CAmount nAmount = 0;
    if (!request.params[0].isNull()) nAmount = AmountFromValue(request.params[0]);
    std::string strLabel = request.params[1].isNull() ? "" : request.params[1].get_str();
    int64_t nExpires = 3600;
    bool fPjos = false;
    if (request.params[2].isObject()) {
        RPCTypeCheckObj(request.params[2], {{"expires", UniValueType(UniValue::VNUM)}, {"pjos", UniValueType(UniValue::VBOOL)}}, true, true);
        if (request.params[2].exists("expires")) nExpires = std::max<int64_t>(60, std::min<int64_t>(30 * 86400, request.params[2]["expires"].get_int64()));
        if (request.params[2].exists("pjos")) fPjos = request.params[2]["pjos"].get_bool();
    }

    PayjoinSession s;
    {
        LOCK2(cs_main, pwallet->cs_wallet);
        if (!pwallet->IsLocked()) pwallet->TopUpKeyPool();
        CPubKey newKey;
        if (!pwallet->GetKeyFromPool(newKey))
            throw JSONRPCError(RPC_WALLET_KEYPOOL_RAN_OUT, "Error: Keypool ran out, please call keypoolrefill first");
        CKeyID keyID = newKey.GetID();
        pwallet->SetAddressBook(keyID, strLabel, "receive");
        s.strAddress = EncodeDestination(keyID);
        s.scriptPayment = GetScriptForDestination(keyID);
    }
    s.strWallet = pwallet->GetName();
    s.nAmount = nAmount;
    s.nExpires = GetTime() + nExpires;
    const std::string id = GetRandHash().GetHex().substr(0, 32);
    {
        std::lock_guard<std::mutex> lock(cs_payjoin);
        // drop expired sessions that were never used
        for (auto it = g_payjoin_sessions.begin(); it != g_payjoin_sessions.end();) {
            if (it->second.nExpires + 86400 < GetTime()) it = g_payjoin_sessions.erase(it);
            else ++it;
        }
        g_payjoin_sessions[id] = s;
    }
    std::string base = gArgs.GetArg("-payjoinurl", strprintf("http://127.0.0.1:%d", nPort));
    while (!base.empty() && base.back() == '/') base.pop_back();
    const std::string endpoint = base + "/pj/" + id;
    std::string uri = ChainScheme() + ":" + s.strAddress + "?";
    if (nAmount) uri += "amount=" + FormatMoney(nAmount) + "&";
    if (!strLabel.empty()) uri += "label=" + PayjoinPercentEncode(strLabel) + "&";
    uri += "pj=" + PayjoinPercentEncode(endpoint);
    if (!fPjos) uri += "&pjos=0";

    UniValue r(UniValue::VOBJ);
    r.pushKV("uri", uri);
    r.pushKV("address", s.strAddress);
    r.pushKV("endpoint", endpoint);
    r.pushKV("session", id);
    r.pushKV("expires", s.nExpires);
    return r;
}

UniValue payjoinprocessoriginal(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        return NullUniValue;
    if (request.fHelp || request.params.size() < 2 || request.params.size() > 4)
        throw std::runtime_error(
            "payjoinprocessoriginal \"original\" \"address\" ( \"query\" amount )\n"
            "\nThe receiver's side of a PayJoin (BIP 78) for endpoints that run outside this node (e.g. Sisyphus): checks\n"
            "the original, adds one coin of the wallet, signs it and returns the proposal. The coin stays locked.\n"
            "Nothing is broadcast; the caller broadcasts the original if the PayJoin does not appear.\n"
            "\nArguments:\n"
            "1. \"original\"  (string, required) the sender's original PSBT\n"
            "2. \"address\"   (string, required) the wallet's address that the original pays\n"
            "3. \"query\"     (string, optional) the sender's query (v=1&additionalfeeoutputindex=..)\n"
            "4. amount      (numeric, optional) least amount the payment must have\n"
            "\nResult:\n"
            "{\n"
            "  \"ok\": true|false,       (boolean)\n"
            "  \"proposal\": \"base64\",   (string, if ok)\n"
            "  \"original_txid\": \"hex\", (string, if ok)\n"
            "  \"errorCode\": \"code\",    (string, if not) a BIP 78 code to answer the sender with\n"
            "  \"message\": \"text\"       (string, if not) for the operator\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("payjoinprocessoriginal", "\"psbt\" \"RXXXX\" \"v=1\"")
        );
    PartiallySignedTransaction original = PSBTFromParam(request.params[0]);
    CTxDestination dest = DecodeDestination(request.params[1].get_str());
    if (!IsValidDestination(dest))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid address");
    const CScript script = GetScriptForDestination(dest);
    {
        LOCK(pwallet->cs_wallet);
        if (!IsMine(*pwallet, script))
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "The address is not this wallet's");
    }
    PayjoinParams params = ParamsFromQueryOrThrow(request.params[2]);
    CAmount nMin = request.params[3].isNull() ? 0 : AmountFromValue(request.params[3]);
    PartiallySignedTransaction proposal;
    COutPoint coin;
    std::string code, message;
    UniValue r(UniValue::VOBJ);
    if (PayjoinReceiverProcess(pwallet, original, params, script, nMin, proposal, coin, code, message)) {
        r.pushKV("ok", UniValue(true));
        r.pushKV("proposal", EncodeBase64PSBT(proposal));
        r.pushKV("original_txid", CTransaction(ExtractFinal(original)).GetHash().GetHex());
    } else {
        r.pushKV("ok", UniValue(false));
        r.pushKV("errorCode", code);
        r.pushKV("message", message);
    }
    return r;
}

static const CRPCCommand commands[] =
{ //  category              name                        actor (function)           argNames
  //  --------------------- --------------------------  -------------------------  ----------
    { "wallet",             "payjoinsend",              &payjoinsend,              {"uri","options"} },
    { "wallet",             "payjoincreateoriginal",    &payjoincreateoriginal,    {"uri","options"} },
    { "wallet",             "payjoinsignproposal",      &payjoinsignproposal,      {"original","proposal","address","query"} },
    { "wallet",             "payjoinreceive",           &payjoinreceive,           {"amount","label","options"} },
    { "wallet",             "payjoinprocessoriginal",   &payjoinprocessoriginal,   {"original","address","query","amount"} },
};

void RegisterPayjoinWalletRPCCommands(CRPCTable& t)
{
    if (gArgs.GetBoolArg("-disablewallet", false))
        return;
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++)
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
}
