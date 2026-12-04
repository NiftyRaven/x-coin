// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "base58.h"
#include "core_io.h"
#include "policy/fees.h"
#include "rpc/mining.h"
#include "rpc/rawoffers.h"
#include "rpc/safemode.h"
#include "rpc/server.h"
#include "utilstrencodings.h"
#include "validation.h"
#include "wallet/offerwallet.h"
#include "wallet/rpcwallet.h"
#include "wallet/wallet.h"

#include <univalue.h>

static const std::string strFeeOptionsHelp =
    "     \"conf_target\" : n,            (numeric, optional) Confirmation target in blocks\n"
    "     \"estimate_mode\" : \"str\",      (string, optional) UNSET, ECONOMICAL or CONSERVATIVE\n"
    "     \"feeRate\" : x,                (numeric, optional) Fee rate in coins per kB\n";

static void FeeOptionsFromUniv(const UniValue& options, CCoinControl& cc)
{
    if (options.exists("feeRate")) {
        if (options.exists("conf_target") || options.exists("estimate_mode"))
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both feeRate and conf_target/estimate_mode");
        cc.m_feerate = CFeeRate(AmountFromValue(options["feeRate"]));
        cc.fOverrideFeeRate = true;
    }
    if (options.exists("conf_target"))
        cc.m_confirm_target = ParseConfirmTarget(options["conf_target"]);
    if (options.exists("estimate_mode") && !FeeModeFromString(options["estimate_mode"].get_str(), cc.m_fee_mode))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid estimate_mode parameter");
}

static CTxDestination AddressFromUniv(const UniValue& value, const std::string& what)
{
    const CTxDestination dest = DecodeDestination(value.get_str());
    if (!IsValidDestination(dest))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, strprintf("%s is not a valid address", what));
    return dest;
}

static COutPoint OutpointFromUniv(const UniValue& value)
{
    if (value.isStr()) {
        const std::string s = value.get_str();
        const size_t colon = s.find(':');
        if (colon == std::string::npos || colon != 64 || !IsHex(s.substr(0, 64)))
            throw JSONRPCError(RPC_INVALID_PARAMETER, "An outpoint is \"txid:n\" or {\"txid\":..,\"vout\":n}");
        int n = 0;
        if (!ParseInt32(s.substr(65), &n) || n < 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Bad output index");
        return COutPoint(uint256S(s.substr(0, 64)), n);
    }
    RPCTypeCheckObj(value, {{"txid", UniValueType(UniValue::VSTR)}, {"vout", UniValueType(UniValue::VNUM)}});
    const int n = find_value(value, "vout").get_int();
    if (n < 0)
        throw JSONRPCError(RPC_INVALID_PARAMETER, "vout must be positive");
    return COutPoint(ParseHashO(value, "txid"), n);
}

static CWallet* WalletForRequest(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        return nullptr;
    return pwallet;
}

static UniValue createoffer(const JSONRPCRequest& request)
{
    CWallet* const pwallet = WalletForRequest(request);
    if (!pwallet)
        return NullUniValue;
    if (request.fHelp || request.params.size() < 2 || request.params.size() > 3)
        throw std::runtime_error(
            "createoffer give want ( options )\n"
            "\nMakes a trade offer: one output of this wallet that holds exactly what is given, signed SINGLE|ANYONECANPAY together\n"
            "with an output that pays what is asked to this wallet. Whoever has the offer can take it until it expires or until\n"
            "the output is spent (canceloffer). If no confirmed output holds exactly the amount, a setup transaction sends it to a\n"
            "new address of the wallet first. The offered output is locked, so that ordinary sends don't spend it.\n"
            + HelpRequiringPassphrase(pwallet) + "\n"
            "\nArguments:\n"
            "1. give      (object, required) {\"asset\":\"NAME\",\"quantity\":n} or {\"coins\":x}\n"
            "2. want      (object, required) The same form. Coins for coins is refused\n"
            "3. options   (object, optional)\n"
            "   {\n"
            "     \"expiry_blocks\" : n,          (numeric, optional, default=1440) The offer expires this many blocks after the tip\n"
            "     \"expiry_height\" : n,          (numeric, optional) Or at this height; 0: no expiry\n"
            "     \"address\" : \"address\",        (string, optional) Where what is asked is paid; default a new address\n"
            "     \"parts\" : n,                  (numeric, optional, default=1) A ladder of n equal offers, each taken on its own\n"
            "     \"utxo\" : {\"txid\":..,\"vout\":n}, (object, optional) The output to offer\n"
            "     \"setup\" : true|false,         (boolean, optional, default=true) Allow a setup transaction\n"
            "     \"allow_owner_token\" : bool,   (boolean, optional, default=false) Allow offering an owner token\n"
            "     \"label\" : \"text\",             (string, optional) Kept in the wallet\n"
            "     \"dry_run\" : bool,             (boolean, optional, default=false) Only tell whether a setup is needed and its fee\n"
            + strFeeOptionsHelp +
            "   }\n"
            "\nResult:\n"
            "{\n"
            "  \"offers\" : [ \"text\" ],       (array) The offers (base64), one per part\n"
            "  \"offer\" : \"text\",            (string) The first one\n"
            "  \"outpoints\" : [ \"txid:n\" ],\n"
            "  \"setup_txid\" : \"txid\",       (string) If a setup transaction was sent\n"
            "  \"setup_fee\" : x,\n"
            "  \"warnings\" : [ \"text\" ]\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("createoffer", "'{\"asset\":\"GOLD\",\"quantity\":10}' '{\"coins\":25}'")
            + HelpExampleRpc("createoffer", "{\"asset\":\"GOLD\",\"quantity\":10}, {\"coins\":25}, {\"expiry_blocks\":720}"));

    RPCTypeCheck(request.params, {UniValue::VOBJ, UniValue::VOBJ, UniValue::VOBJ}, true);
    ObserveSafeMode();
    CreateOfferRequest req;
    req.give = TradeLegFromUniv(request.params[0], "give");
    req.want = TradeLegFromUniv(request.params[1], "want");
    bool fDryRun = false;
    if (!request.params[2].isNull()) {
        const UniValue& o = request.params[2];
        RPCTypeCheckObj(o, {{"expiry_blocks", UniValueType(UniValue::VNUM)}, {"expiry_height", UniValueType(UniValue::VNUM)},
                            {"address", UniValueType(UniValue::VSTR)}, {"parts", UniValueType(UniValue::VNUM)},
                            {"utxo", UniValueType()}, {"setup", UniValueType(UniValue::VBOOL)},
                            {"allow_owner_token", UniValueType(UniValue::VBOOL)}, {"label", UniValueType(UniValue::VSTR)},
                            {"dry_run", UniValueType(UniValue::VBOOL)}, {"conf_target", UniValueType(UniValue::VNUM)},
                            {"estimate_mode", UniValueType(UniValue::VSTR)}, {"feeRate", UniValueType()}},
                        true, true);
        if (o.exists("expiry_blocks") && o.exists("expiry_height"))
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Give expiry_blocks or expiry_height, not both");
        if (o.exists("expiry_blocks")) {
            req.nExpiryBlocks = o["expiry_blocks"].get_int();
            if (req.nExpiryBlocks < 2)
                throw JSONRPCError(RPC_INVALID_PARAMETER, "expiry_blocks must be at least 2");
        }
        if (o.exists("expiry_height")) {
            req.nExpiryHeight = o["expiry_height"].get_int64();
            if (req.nExpiryHeight < 0)
                throw JSONRPCError(RPC_INVALID_PARAMETER, "expiry_height must not be negative");
        }
        if (o.exists("address"))
            req.receive = AddressFromUniv(o["address"], "address");
        if (o.exists("parts"))
            req.nParts = o["parts"].get_int();
        if (o.exists("utxo"))
            req.utxo = OutpointFromUniv(o["utxo"]);
        if (o.exists("setup"))
            req.fSetup = o["setup"].get_bool();
        if (o.exists("allow_owner_token"))
            req.fAllowOwnerToken = o["allow_owner_token"].get_bool();
        if (o.exists("label"))
            req.strLabel = o["label"].get_str();
        if (o.exists("dry_run"))
            fDryRun = o["dry_run"].get_bool();
        FeeOptionsFromUniv(o, req.coinControl);
    }
    if (!fDryRun)
        EnsureWalletIsUnlocked(pwallet);

    CreateOfferResult res;
    std::string strError;
    if (!CreateOffer(pwallet, req, res, strError, fDryRun))
        throw JSONRPCError(RPC_WALLET_ERROR, strError);
    UniValue result(UniValue::VOBJ);
    UniValue offers(UniValue::VARR), outpoints(UniValue::VARR), warnings(UniValue::VARR);
    for (const std::string& s : res.offers)
        offers.push_back(s);
    for (const COutPoint& p : res.outpoints)
        outpoints.push_back(p.hash.GetHex() + ":" + std::to_string(p.n));
    for (const std::string& s : res.warnings)
        warnings.push_back(s);
    result.pushKV("offers", offers);
    if (!res.offers.empty())
        result.pushKV("offer", res.offers[0]);
    result.pushKV("outpoints", outpoints);
    result.pushKV("needs_setup", UniValue(res.fNeedsSetup));
    if (!res.setupTxid.IsNull())
        result.pushKV("setup_txid", res.setupTxid.GetHex());
    if (res.fNeedsSetup)
        result.pushKV("setup_fee", ValueFromAmount(res.nSetupFee));
    result.pushKV("warnings", warnings);
    return result;
}

static UniValue takeoffer(const JSONRPCRequest& request)
{
    CWallet* const pwallet = WalletForRequest(request);
    if (!pwallet)
        return NullUniValue;
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 2)
        throw std::runtime_error(
            "takeoffer \"offer\" ( options )\n"
            "\nTakes a trade offer: checks it as decodeoffer does, adds this wallet's inputs and outputs, signs them ALL and\n"
            "broadcasts. This wallet pays the whole fee. Read decodeoffer first: what you give is the offer's \"want\".\n"
            + HelpRequiringPassphrase(pwallet) + "\n"
            "\nArguments:\n"
            "1. \"offer\"     (string, required) The offer text (base64, or the hex of a legacy signed partial)\n"
            "2. options     (object, optional)\n"
            "   {\n"
            "     \"address\" : \"address\",        (string, optional) Where you receive; default a new address. Needed for a restricted asset\n"
            "     \"minconf\" : n,                (numeric, optional, default=1) Confirmations the maker's input needs\n"
            "     \"allow_owner_token\" : bool,   (boolean, optional, default=false) Allow giving away an owner token\n"
            "     \"dry_run\" : bool,             (boolean, optional, default=false) Build, don't sign or send; shows the fee\n"
            + strFeeOptionsHelp +
            "   }\n"
            "\nResult:\n"
            "{\n"
            "  \"txid\" : \"txid\",             (string) Not in a dry run\n"
            "  \"hex\" : \"hex\",               (string) The transaction (unsigned in a dry run)\n"
            "  \"fee\" : x,\n"
            "  \"you_give\" : {...},\n"
            "  \"you_receive\" : {...},\n"
            "  \"address\" : \"address\",       (string) Where you receive\n"
            "  \"warnings\" : [ \"text\" ]\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("takeoffer", "\"cHNidP8B...\"")
            + HelpExampleRpc("takeoffer", "\"cHNidP8B...\", {\"dry_run\":true}"));
    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VOBJ}, true);
    ObserveSafeMode();
    TakeOfferRequest req;
    req.strOffer = request.params[0].get_str();
    if (!request.params[1].isNull()) {
        const UniValue& o = request.params[1];
        RPCTypeCheckObj(o, {{"address", UniValueType(UniValue::VSTR)}, {"minconf", UniValueType(UniValue::VNUM)},
                            {"allow_owner_token", UniValueType(UniValue::VBOOL)}, {"dry_run", UniValueType(UniValue::VBOOL)},
                            {"conf_target", UniValueType(UniValue::VNUM)}, {"estimate_mode", UniValueType(UniValue::VSTR)},
                            {"feeRate", UniValueType()}},
                        true, true);
        if (o.exists("address"))
            req.receive = AddressFromUniv(o["address"], "address");
        if (o.exists("minconf")) {
            req.nMinConf = o["minconf"].get_int();
            if (req.nMinConf < 0)
                throw JSONRPCError(RPC_INVALID_PARAMETER, "minconf must not be negative");
        }
        if (o.exists("allow_owner_token"))
            req.fAllowOwnerToken = o["allow_owner_token"].get_bool();
        if (o.exists("dry_run"))
            req.fDryRun = o["dry_run"].get_bool();
        FeeOptionsFromUniv(o, req.coinControl);
    }
    if (!req.fDryRun)
        EnsureWalletIsUnlocked(pwallet);
    TakeOfferResult res;
    std::string strError;
    if (!TakeOffer(pwallet, req, res, strError))
        throw JSONRPCError(RPC_WALLET_ERROR, strError);
    UniValue result(UniValue::VOBJ);
    if (!res.txid.IsNull())
        result.pushKV("txid", res.txid.GetHex());
    result.pushKV("hex", res.strHex);
    result.pushKV("fee", ValueFromAmount(res.nFee));
    result.pushKV("you_give", TradeLegToUniv(res.youGive));
    result.pushKV("you_receive", TradeLegToUniv(res.youReceive));
    if (IsValidDestination(res.receive) && !req.fDryRun)
        result.pushKV("address", EncodeDestination(res.receive));
    UniValue warnings(UniValue::VARR);
    for (const std::string& s : res.warnings)
        warnings.push_back(s);
    result.pushKV("warnings", warnings);
    return result;
}

static UniValue listoffers(const JSONRPCRequest& request)
{
    CWallet* const pwallet = WalletForRequest(request);
    if (!pwallet)
        return NullUniValue;
    if (request.fHelp || request.params.size() > 1)
        throw std::runtime_error(
            "listoffers ( include_closed )\n"
            "\nThe trade offers that this wallet made.\n"
            "\nArguments:\n"
            "1. include_closed   (boolean, optional, default=false) Also taken, cancelled and spent offers\n"
            "\nResult:\n"
            "[\n"
            "  {\n"
            "    \"outpoint\" : \"txid:n\",\n"
            "    \"state\" : \"open\",           (string) open, unconfirmed, expired, invalid, taken, cancelled, spent\n"
            "    \"kind\" : \"sell\",\n"
            "    \"give\" : {...}, \"want\" : {...}, \"price\" : \"n\",\n"
            "    \"expiry_height\" : n|null, \"created\" : time, \"label\" : \"text\",\n"
            "    \"rung\" : {\"index\":n,\"count\":n},\n"
            "    \"spent_by\" : \"txid\", \"spent_confirmations\" : n,\n"
            "    \"offer\" : \"text\"\n"
            "  }, ...\n"
            "]\n"
            "\nExamples:\n"
            + HelpExampleCli("listoffers", "")
            + HelpExampleRpc("listoffers", "true"));
    RPCTypeCheck(request.params, {UniValue::VBOOL}, true);
    const bool fAll = !request.params[0].isNull() && request.params[0].get_bool();
    UniValue result(UniValue::VARR);
    for (const WalletOfferStatus& st : ListWalletOffers(pwallet, fAll)) {
        UniValue o(UniValue::VOBJ);
        o.pushKV("outpoint", st.outpoint.hash.GetHex() + ":" + std::to_string(st.outpoint.n));
        o.pushKV("state", st.state);
        o.pushKV("kind", st.info.kind);
        o.pushKV("give", TradeLegToUniv(st.info.give));
        o.pushKV("want", TradeLegToUniv(st.info.want));
        const std::string price = st.info.Price();
        if (!price.empty())
            o.pushKV("price", price);
        if (st.info.fEnvelope && st.info.envelope.HasExpiry())
            o.pushKV("expiry_height", (int64_t)st.info.envelope.expiry_height);
        else
            o.pushKV("expiry_height", NullUniValue);
        if (st.info.fEnvelope && st.info.envelope.IsRung()) {
            UniValue r(UniValue::VOBJ);
            r.pushKV("index", st.info.envelope.rung_index);
            r.pushKV("count", st.info.envelope.rung_count);
            o.pushKV("rung", r);
        }
        o.pushKV("created", st.record.nCreateTime);
        o.pushKV("label", st.record.strLabel);
        if (!st.spentBy.IsNull()) {
            o.pushKV("spent_by", st.spentBy.GetHex());
            o.pushKV("spent_confirmations", st.nSpentDepth);
        }
        o.pushKV("offer", st.record.strOffer);
        result.push_back(o);
    }
    return result;
}

static UniValue canceloffer(const JSONRPCRequest& request)
{
    CWallet* const pwallet = WalletForRequest(request);
    if (!pwallet)
        return NullUniValue;
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 2)
        throw std::runtime_error(
            "canceloffer \"offer\" ( options )\n"
            "\nEnds offers of this wallet for good: spends their inputs back to a new address of the wallet, in one transaction.\n"
            "Until that transaction confirms, a take that is seen first still wins (and pays what was asked).\n"
            + HelpRequiringPassphrase(pwallet) + "\n"
            "\nArguments:\n"
            "1. \"offer\"      (string, required) The offer text, its outpoint \"txid:n\", \"expired\" (all expired offers of the\n"
            "                wallet) or \"all\" (all open ones)\n"
            "2. options      (object, optional)\n"
            "   {\n"
            "     \"dry_run\" : bool,            (boolean, optional, default=false) Only the fee\n"
            + strFeeOptionsHelp +
            "   }\n"
            "\nResult:\n"
            "{\n"
            "  \"txid\" : \"txid\",\n"
            "  \"fee\" : x,\n"
            "  \"cancelled\" : [ \"txid:n\" ]\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("canceloffer", "\"expired\"")
            + HelpExampleRpc("canceloffer", "\"cHNidP8B...\""));
    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VOBJ}, true);
    ObserveSafeMode();
    CCoinControl cc;
    bool fDryRun = false;
    if (!request.params[1].isNull()) {
        const UniValue& o = request.params[1];
        RPCTypeCheckObj(o, {{"dry_run", UniValueType(UniValue::VBOOL)}, {"conf_target", UniValueType(UniValue::VNUM)},
                            {"estimate_mode", UniValueType(UniValue::VSTR)}, {"feeRate", UniValueType()}},
                        true, true);
        if (o.exists("dry_run"))
            fDryRun = o["dry_run"].get_bool();
        FeeOptionsFromUniv(o, cc);
    }
    const std::string arg = request.params[0].get_str();
    std::vector<COutPoint> outpoints;
    if (arg == "expired" || arg == "all") {
        for (const WalletOfferStatus& st : ListWalletOffers(pwallet, false)) {
            if (arg == "all" || st.state == "expired")
                outpoints.push_back(st.outpoint);
        }
        if (outpoints.empty())
            throw JSONRPCError(RPC_INVALID_PARAMETER, arg == "all" ? "No open offer" : "No expired offer");
    } else if (arg.size() > 65 && arg[64] == ':') {
        outpoints.push_back(OutpointFromUniv(UniValue(arg)));
    } else {
        OfferInfo info;
        std::string strError;
        if (!DecodeOffer(arg, info, strError))
            throw JSONRPCError(RPC_DESERIALIZATION_ERROR, strError);
        outpoints.push_back(info.outpoint);
    }
    if (!fDryRun)
        EnsureWalletIsUnlocked(pwallet);
    uint256 txid;
    CAmount nFee = 0;
    std::string strError;
    if (!CancelOffers(pwallet, outpoints, cc, txid, nFee, strError, fDryRun))
        throw JSONRPCError(RPC_WALLET_ERROR, strError);
    UniValue result(UniValue::VOBJ);
    if (!txid.IsNull())
        result.pushKV("txid", txid.GetHex());
    result.pushKV("fee", ValueFromAmount(nFee));
    UniValue done(UniValue::VARR);
    for (const COutPoint& p : outpoints)
        done.push_back(p.hash.GetHex() + ":" + std::to_string(p.n));
    result.pushKV("cancelled", done);
    return result;
}

static CPubKey PubKeyFromUniv(const UniValue& value, const std::string& what)
{
    const std::string s = value.get_str();
    if (!IsHex(s))
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, strprintf("%s must be a public key in hex", what));
    const std::vector<unsigned char> v = ParseHex(s);
    CPubKey pubkey(v.begin(), v.end());
    if (!pubkey.IsFullyValid() || !pubkey.IsCompressed())
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, strprintf("%s is not a compressed public key", what));
    return pubkey;
}

static UniValue createhtlc(const JSONRPCRequest& request)
{
    CWallet* const pwallet = WalletForRequest(request);
    if (!pwallet)
        return NullUniValue;
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "createhtlc options\n"
            "\nMakes a hash time-locked contract (P2SH) and, if asked, funds it with coins and/or an asset. Assets can't be held\n"
            "in a script hash address on this chain, so an HTLC here locks coins only. The wallet stores the contract and, if it made\n"
            "the secret, the secret: back it up, it is shown only here.\n"
            + HelpRequiringPassphrase(pwallet) + "\n"
            "\nArguments:\n"
            "1. options   (object, required)\n"
            "   {\n"
            "     \"recipient_pubkey\" : \"hex\",   (string, required) Who can claim with the secret\n"
            "     \"refund_pubkey\" : \"hex\",      (string, optional) Who can take it back after the locktime; default a new key of this wallet\n"
            "     \"hash\" : \"hex\",               (string, optional) SHA256 of the secret (32 bytes); default: the wallet makes a secret\n"
            "     \"locktime\" : n,               (numeric, optional) Height (< 500000000) or Unix time from which a refund is possible\n"
            "     \"blocks\" : n,                 (numeric, optional, default=2880) Or this many blocks after the tip\n"
            "     \"template\" : \"evrlight\",      (string, optional, default=evrlight) evrlight (EvrLight's script) or sisyphus\n"
            "     \"fund\" : {\"coins\":x,\"asset\":\"NAME\",\"quantity\":n},  (object, optional) What to lock in it now\n"
            "     \"label\" : \"text\",\n"
            "     \"dry_run\" : bool,\n"
            + strFeeOptionsHelp +
            "   }\n"
            "\nResult:\n"
            "{\n"
            "  \"template\", \"script\", \"address\", \"hash\", \"recipient_pubkey\", \"recipient_address\", \"refund_pubkey\",\n"
            "  \"refund_address\", \"locktime\", \"locktime_type\",\n"
            "  \"secret\" : \"hex\",           (string) Only when the wallet made it\n"
            "  \"txid\" : \"txid\",            (string) The funding transaction\n"
            "  \"fee\" : x\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("createhtlc", "'{\"recipient_pubkey\":\"02...\",\"fund\":{\"asset\":\"GOLD\",\"quantity\":10,\"coins\":0.1}}'")
            + HelpExampleRpc("createhtlc", "{\"recipient_pubkey\":\"02...\",\"hash\":\"...\",\"blocks\":1440}"));
    RPCTypeCheck(request.params, {UniValue::VOBJ});
    ObserveSafeMode();
    const UniValue& o = request.params[0];
    RPCTypeCheckObj(o, {{"recipient_pubkey", UniValueType(UniValue::VSTR)}, {"refund_pubkey", UniValueType(UniValue::VSTR)},
                        {"hash", UniValueType(UniValue::VSTR)}, {"locktime", UniValueType(UniValue::VNUM)},
                        {"blocks", UniValueType(UniValue::VNUM)}, {"template", UniValueType(UniValue::VSTR)},
                        {"fund", UniValueType(UniValue::VOBJ)}, {"label", UniValueType(UniValue::VSTR)},
                        {"dry_run", UniValueType(UniValue::VBOOL)}, {"conf_target", UniValueType(UniValue::VNUM)},
                        {"estimate_mode", UniValueType(UniValue::VSTR)}, {"feeRate", UniValueType()}},
                    true, true);
    CreateHTLCRequest req;
    if (!o.exists("recipient_pubkey"))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "recipient_pubkey is required");
    req.recipient = PubKeyFromUniv(o["recipient_pubkey"], "recipient_pubkey");
    if (o.exists("refund_pubkey"))
        req.refund = PubKeyFromUniv(o["refund_pubkey"], "refund_pubkey");
    if (o.exists("hash")) {
        const std::string h = o["hash"].get_str();
        if (h.size() != 64 || !IsHex(h))
            throw JSONRPCError(RPC_INVALID_PARAMETER, "hash must be 32 bytes in hex");
        const std::vector<unsigned char> v = ParseHex(h);
        req.hash = uint256(v);
    }
    if (o.exists("locktime") && o.exists("blocks"))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Give locktime or blocks, not both");
    if (o.exists("locktime")) {
        req.nLocktime = o["locktime"].get_int64();
        if (req.nLocktime <= 0)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "locktime must be positive");
    }
    if (o.exists("blocks"))
        req.nBlocks = o["blocks"].get_int();
    if (o.exists("template") && !HTLCTemplateFromName(o["template"].get_str(), req.tmpl))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "template must be evrlight or sisyphus");
    if (o.exists("fund")) {
        const UniValue& f = o["fund"];
        RPCTypeCheckObj(f, {{"coins", UniValueType()}, {"asset", UniValueType(UniValue::VSTR)}, {"quantity", UniValueType()}}, true, true);
        req.fFund = true;
        if (f.exists("coins"))
            req.nFundCoins = AmountFromValue(f["coins"]);
        if (f.exists("asset")) {
            UniValue a(UniValue::VOBJ);
            a.pushKV("asset", f["asset"]);
            if (f.exists("quantity"))
                a.pushKV("quantity", f["quantity"]);
            req.fundAsset = TradeLegFromUniv(a, "fund");
        }
    }
    if (o.exists("label"))
        req.strLabel = o["label"].get_str();
    const bool fDryRun = o.exists("dry_run") && o["dry_run"].get_bool();
    FeeOptionsFromUniv(o, req.coinControl);
    if (req.fFund && !fDryRun)
        EnsureWalletIsUnlocked(pwallet);
    CreateHTLCResult res;
    std::string strError;
    if (!CreateHTLC(pwallet, req, res, strError, fDryRun))
        throw JSONRPCError(RPC_WALLET_ERROR, strError);
    UniValue result = HTLCContractToUniv(res.contract);
    if (!res.secret.empty())
        result.pushKV("secret", HexStr(res.secret));
    if (!res.txid.IsNull())
        result.pushKV("txid", res.txid.GetHex());
    if (req.fFund)
        result.pushKV("fee", ValueFromAmount(res.nFee));
    return result;
}

static UniValue SpendHTLCRPC(const JSONRPCRequest& request, bool fRefund)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    SpendHTLCRequest req;
    req.fRefund = fRefund;
    std::string strError;
    uint256 txidSeen;
    if (!HTLCContractFromParam(request.params[0].get_str(), pwallet, req.contract, txidSeen, strError))
        throw JSONRPCError(RPC_INVALID_PARAMETER, strError);
    size_t n = 1;
    if (!fRefund) {
        if (!request.params[1].isNull() && !request.params[1].get_str().empty()) {
            const std::string s = request.params[1].get_str();
            if (s.size() != 64 || !IsHex(s))
                throw JSONRPCError(RPC_INVALID_PARAMETER, "secret must be 32 bytes in hex");
            req.secret = ParseHex(s);
        }
        n = 2;
    }
    UniValue outs = request.params[n];
    if (outs.isStr() && !outs.get_str().empty() && outs.get_str()[0] == '[') {
        UniValue parsed;
        if (!parsed.read(outs.get_str()))
            throw JSONRPCError(RPC_INVALID_PARAMETER, "outputs: not a JSON array");
        outs = parsed;
    }
    if (!outs.isNull()) {
        if (outs.isStr()) {
            if (outs.get_str().size() == 64)
                req.fundingTxid = ParseHashV(outs, "txid");
            else
                req.outpoints.push_back(OutpointFromUniv(outs));
        } else if (outs.isArray()) {
            for (size_t i = 0; i < outs.size(); ++i)
                req.outpoints.push_back(OutpointFromUniv(outs[i]));
        } else {
            throw JSONRPCError(RPC_INVALID_PARAMETER, "outputs: a txid, \"txid:n\" or an array of them");
        }
    }
    const UniValue& o = request.params[n + 1];
    if (!o.isNull()) {
        RPCTypeCheckObj(o, {{"address", UniValueType(UniValue::VSTR)}, {"dry_run", UniValueType(UniValue::VBOOL)},
                            {"conf_target", UniValueType(UniValue::VNUM)}, {"estimate_mode", UniValueType(UniValue::VSTR)},
                            {"feeRate", UniValueType()}},
                        true, true);
        if (o.exists("address"))
            req.dest = AddressFromUniv(o["address"], "address");
        if (o.exists("dry_run"))
            req.fDryRun = o["dry_run"].get_bool();
        FeeOptionsFromUniv(o, req.coinControl);
    }
    if (!req.fDryRun)
        EnsureWalletIsUnlocked(pwallet);
    SpendHTLCResult res;
    if (!SpendHTLC(pwallet, req, res, strError))
        throw JSONRPCError(RPC_WALLET_ERROR, strError);
    UniValue result(UniValue::VOBJ);
    if (!res.txid.IsNull())
        result.pushKV("txid", res.txid.GetHex());
    result.pushKV("hex", res.strHex);
    result.pushKV("fee", ValueFromAmount(res.nFee));
    UniValue received(UniValue::VARR);
    for (const TradeLeg& leg : res.received)
        received.push_back(TradeLegToUniv(leg));
    result.pushKV("received", received);
    return result;
}

static const std::string strSpendHTLCResult =
    "\nResult:\n"
    "{\n"
    "  \"txid\" : \"txid\",\n"
    "  \"hex\" : \"hex\",\n"
    "  \"fee\" : x,                   (numeric) Taken from the contract's coins when there are enough, else paid by the wallet\n"
    "  \"received\" : [ {...} ]\n"
    "}\n";

static const std::string strSpendHTLCOptions =
    "     \"address\" : \"address\",        (string, optional) Where it goes; default a new address\n"
    "     \"dry_run\" : bool,             (boolean, optional, default=false)\n";

static UniValue claimhtlc(const JSONRPCRequest& request)
{
    CWallet* const pwallet = WalletForRequest(request);
    if (!pwallet)
        return NullUniValue;
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 4)
        throw std::runtime_error(
            "claimhtlc \"contract\" ( \"secret\" outputs options )\n"
            "\nClaims the outputs of an HTLC with the secret and the recipient key of this wallet. Publishing the claim reveals the\n"
            "secret to everybody.\n"
            + HelpRequiringPassphrase(pwallet) + "\n"
            "\nArguments:\n"
            "1. \"contract\"   (string, required) Script hex or the contract's address (stored in this wallet)\n"
            "2. \"secret\"     (string, optional) 32 bytes in hex; default the stored one\n"
            "3. outputs      (string or array, optional) The funding txid, \"txid:n\", or an array; default the stored funding\n"
            "4. options      (object, optional)\n"
            "   {\n" + strSpendHTLCOptions + strFeeOptionsHelp + "   }\n"
            + strSpendHTLCResult +
            "\nExamples:\n"
            + HelpExampleCli("claimhtlc", "\"8201208...\" \"<secret>\" \"<funding txid>\"")
            + HelpExampleRpc("claimhtlc", "\"8201208...\", \"<secret>\", \"<funding txid>\""));
    ObserveSafeMode();
    RPCTypeCheckArgument(request.params[0], UniValue::VSTR);
    if (!request.params[1].isNull())
        RPCTypeCheckArgument(request.params[1], UniValue::VSTR);
    return SpendHTLCRPC(request, false);
}

static UniValue refundhtlc(const JSONRPCRequest& request)
{
    CWallet* const pwallet = WalletForRequest(request);
    if (!pwallet)
        return NullUniValue;
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 3)
        throw std::runtime_error(
            "refundhtlc \"contract\" ( outputs options )\n"
            "\nTakes the outputs of an HTLC back with the refund key of this wallet, once the locktime has passed.\n"
            + HelpRequiringPassphrase(pwallet) + "\n"
            "\nArguments:\n"
            "1. \"contract\"   (string, required) Script hex or the contract's address (stored in this wallet)\n"
            "2. outputs      (string or array, optional) The funding txid, \"txid:n\", or an array; default the stored funding\n"
            "3. options      (object, optional)\n"
            "   {\n" + strSpendHTLCOptions + strFeeOptionsHelp + "   }\n"
            + strSpendHTLCResult +
            "\nExamples:\n"
            + HelpExampleCli("refundhtlc", "\"8201208...\" \"<funding txid>\"")
            + HelpExampleRpc("refundhtlc", "\"8201208...\", \"<funding txid>\""));
    ObserveSafeMode();
    RPCTypeCheckArgument(request.params[0], UniValue::VSTR);
    return SpendHTLCRPC(request, true);
}

static const CRPCCommand commands[] =
{ //  category              name                      actor (function)         argNames
  //  --------------------- ------------------------  -----------------------  ----------
    { "wallet",             "createoffer",            &createoffer,            {"give","want","options"} },
    { "wallet",             "takeoffer",              &takeoffer,              {"offer","options"} },
    { "wallet",             "listoffers",             &listoffers,             {"include_closed"} },
    { "wallet",             "canceloffer",            &canceloffer,            {"offer","options"} },
    { "wallet",             "createhtlc",             &createhtlc,             {"options"} },
    { "wallet",             "claimhtlc",              &claimhtlc,              {"contract","secret","outputs","options"} },
    { "wallet",             "refundhtlc",             &refundhtlc,             {"contract","outputs","options"} },
};

void RegisterOfferWalletRPCCommands(CRPCTable& t)
{
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++)
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
}
