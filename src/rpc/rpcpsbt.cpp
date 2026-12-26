// Copyright (c) 2009-2019 The Bitcoin Core developers
// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "rpc/rpcpsbt.h"

#include "assets/assets.h"
#include "base58.h"
#include "chain.h"
#include "chainparams.h"
#include "coins.h"
#include "consensus/tx_verify.h"
#include "consensus/validation.h"
#include "core_io.h"
#include "hash.h"
#include "policy/feerate.h"
#include "policy/policy.h"
#include "rpc/rawtransaction.h"
#include "rpc/safemode.h"
#include "rpc/server.h"
#include "script/standard.h"
#include "txmempool.h"
#include "utilmoneystr.h"
#include "utilstrencodings.h"
#include "validation.h"
#ifdef ENABLE_WALLET
#include "wallet/rpcwallet.h"
#include "wallet/wallet.h"
#endif

#include <univalue.h>

PartiallySignedTransaction PSBTFromParam(const UniValue& param, bool fCheckChain)
{
    PartiallySignedTransaction psbt;
    std::string error;
    if (!DecodeBase64PSBT(psbt, param.get_str(), error))
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR, strprintf("TX decode failed %s", error));
    uint256 chain;
    if (fCheckChain && psbt.GetChain(chain) && chain != GetParams().GenesisBlock().GetHash())
        throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("The PSBT is for another chain (genesis block %s)", chain.GetHex()));
    return psbt;
}

PartiallySignedTransaction CreatePSBT(const CMutableTransaction& tx)
{
    PartiallySignedTransaction psbt(tx);
    psbt.SetChain(GetParams().GenesisBlock().GetHash());
    return psbt;
}

int PSBTSighashFromParam(const UniValue& param)
{
    int sighash = SIGHASH_ALL;
    if (!param.isNull() && !SighashFromString(param.get_str(), sighash))
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid sighash param");
    return sighash;
}

void SetPSBTSighashTypes(PartiallySignedTransaction& psbt, const UniValue& inputs, unsigned int nFirst)
{
    for (unsigned int n = 0; n < inputs.size() && nFirst + n < psbt.inputs.size(); ++n) {
        const unsigned int i = nFirst + n;
        const UniValue& value = find_value(inputs[n].get_obj(), "sighashtype");
        if (value.isNull())
            continue;
        const int sighash = PSBTSighashFromParam(value);
        if ((sighash & 0x1f) == SIGHASH_SINGLE && i >= psbt.tx->vout.size())
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Input %u: SINGLE needs an output at the same index", i));
        psbt.inputs[i].sighash_type = sighash;
    }
}

static std::string FingerprintToString(const KeyOriginInfo& origin)
{
    return HexStr(origin.fingerprint, origin.fingerprint + 4);
}

static UniValue KeypathsToUniv(const std::map<CPubKey, KeyOriginInfo>& hd_keypaths)
{
    UniValue keypaths(UniValue::VARR);
    for (const auto& entry : hd_keypaths) {
        UniValue keypath(UniValue::VOBJ);
        keypath.pushKV("pubkey", HexStr(entry.first));
        keypath.pushKV("master_fingerprint", FingerprintToString(entry.second));
        keypath.pushKV("path", WriteHDKeypath(entry.second.path));
        keypaths.push_back(keypath);
    }
    return keypaths;
}

static UniValue UnknownToUniv(const PSBTUnknownMap& unknown)
{
    UniValue result(UniValue::VOBJ);
    for (const auto& entry : unknown)
        result.pushKV(HexStr(entry.first), HexStr(entry.second));
    return result;
}

static UniValue ScriptToUniv(const CScript& script)
{
    UniValue result(UniValue::VOBJ);
    ScriptPubKeyToUniv(script, result, true);
    return result;
}

static UniValue OutputToUniv(const CTxOut& out)
{
    UniValue result(UniValue::VOBJ);
    result.pushKV("amount", ValueFromAmount(out.nValue));
    result.pushKV("scriptPubKey", ScriptToUniv(out.scriptPubKey));
    return result;
}

/** Where the output that an input spends is, for this node */
static std::string InputState(const COutPoint& prevout)
{
    AssertLockHeld(cs_main);
    LOCK(mempool.cs);
    if (mempool.isSpent(prevout))
        return "spent in the mempool";
    const Coin& coin = pcoinsTip->AccessCoin(prevout);
    if (!coin.IsSpent())
        return "unspent";
    if (mempool.exists(prevout.hash))
        return "unconfirmed";
    return "spent or unknown";
}

static std::string AssetTypeName(const std::string& name)
{
    AssetType type;
    if (!IsAssetNameValid(name, type))
        return "invalid";
    switch (type) {
    case AssetType::ROOT: return "root";
    case AssetType::SUB: return "sub";
    case AssetType::UNIQUE: return "unique";
    case AssetType::MSGCHANNEL: return "message channel";
    case AssetType::QUALIFIER: return "qualifier";
    case AssetType::SUB_QUALIFIER: return "sub qualifier";
    case AssetType::RESTRICTED: return "restricted";
    case AssetType::OWNER: return "owner token";
    default: return "other";
    }
}

/** What an output does */
struct OutputOperation
{
    std::string type;
    std::string asset;   // name of the asset it is about
    std::string address;
    CAmount amount = 0;  // of the asset
    UniValue details = UniValue(UniValue::VOBJ);
};

static std::string ScriptAddress(const CScript& script)
{
    CTxDestination dest;
    if (!ExtractDestination(script, dest))
        return "";
    return EncodeDestination(dest);
}

static OutputOperation GetOutputOperation(const CTxOut& out)
{
    const CScript& script = out.scriptPubKey;
    OutputOperation op;
    op.type = "coin";
    op.address = ScriptAddress(script);

    int nType = 0;
    bool fIsOwner = false;
    std::string address;
    if (script.IsAssetScript(nType, fIsOwner)) {
        op.type = "unreadable asset";
        CAssetTransfer transfer;
        CNewAsset asset;
        CReissueAsset reissue;
        if (nType == TX_TRANSFER_ASSET && TransferAssetFromScript(script, transfer, address)) {
            op.type = "transfer";
            op.asset = transfer.strName;
            op.amount = transfer.nAmount;
            if (!transfer.message.empty()) {
                op.details.pushKV("message", EncodeAssetData(transfer.message));
                if (transfer.nExpireTime)
                    op.details.pushKV("expire_time", transfer.nExpireTime);
            }
        } else if (nType == TX_NEW_ASSET && fIsOwner && OwnerAssetFromScript(script, op.asset, address)) {
            op.type = "issue owner token";
            op.amount = OWNER_ASSET_AMOUNT;
        } else if (nType == TX_NEW_ASSET && !fIsOwner && AssetFromScript(script, asset, address)) {
            op.type = "issue";
            op.asset = asset.strName;
            op.amount = asset.nAmount;
            op.details.pushKV("units", (int)asset.units);
            op.details.pushKV("reissuable", UniValue(asset.nReissuable != 0));
            if (asset.nHasIPFS)
                op.details.pushKV("ipfs_hash", EncodeAssetData(asset.strIPFSHash));
        } else if (nType == TX_REISSUE_ASSET && ReissueAssetFromScript(script, reissue, address)) {
            op.type = "reissue";
            op.asset = reissue.strName;
            op.amount = reissue.nAmount;
            if (reissue.nUnits >= 0)
                op.details.pushKV("units", (int)reissue.nUnits);
            op.details.pushKV("reissuable", UniValue(reissue.nReissuable != 0));
            if (!reissue.strIPFSHash.empty())
                op.details.pushKV("ipfs_hash", EncodeAssetData(reissue.strIPFSHash));
        }
        return op;
    }
    if (script.IsNullAsset()) {
        op.type = "unreadable asset data";
        CNullAssetTxData data;
        CNullAssetTxVerifierString verifier;
        if (AssetNullDataFromScript(script, data, address)) {
            const bool fQualifier = IsAssetNameAQualifier(data.asset_name);
            op.type = fQualifier ? (data.flag ? "tag address" : "untag address") : (data.flag ? "freeze address" : "unfreeze address");
            op.asset = data.asset_name;
            op.address = address;
        } else if (GlobalAssetNullDataFromScript(script, data)) {
            op.type = data.flag ? "freeze asset" : "unfreeze asset";
            op.asset = data.asset_name;
            op.address.clear();
        } else if (AssetNullVerifierDataFromScript(script, verifier)) {
            op.type = "verifier";
            op.details.pushKV("verifier_string", verifier.verifier_string);
            op.address.clear();
        }
        return op;
    }
    if (!script.empty() && script[0] == OP_RETURN)
        op.type = "data";
    else if (op.address.empty())
        op.type = "script";
    return op;
}

/** Name and amount of the asset in an output that is spent */
static bool GetInputAsset(const CScript& script, std::string& name, CAmount& amount)
{
    const OutputOperation op = GetOutputOperation(CTxOut(0, script));
    if (op.asset.empty() || (op.type != "transfer" && op.type != "issue" && op.type != "issue owner token" && op.type != "reissue"))
        return false;
    name = op.asset;
    amount = op.amount;
    return true;
}

namespace {
struct AssetMovement
{
    CAmount in = 0;
    CAmount out = 0;
    CAmount issued = 0;
    std::vector<std::string> from;
    UniValue to = UniValue(UniValue::VARR);
};
} // namespace

/** Adds amounts of a transaction nobody has checked yet */
static bool AddAmount(CAmount& total, CAmount amount)
{
    if (!MoneyRange(amount) || !MoneyRange(total + amount))
        return false;
    total += amount;
    return true;
}

UniValue PSBTSummaryToUniv(const PartiallySignedTransaction& psbt, const CWallet* pwallet)
{
    AssertLockHeld(cs_main);
    const CMutableTransaction& tx = *psbt.tx;
    UniValue warnings(UniValue::VARR);

    uint256 chain;
    if (!psbt.GetChain(chain))
        warnings.push_back("The PSBT does not say which chain it is for");
    else if (chain != GetParams().GenesisBlock().GetHash())
        warnings.push_back(strprintf("The PSBT is for another chain (genesis block %s)", chain.GetHex()));

    // Inputs
    bool fAllKnown = true, fRange = true;
    CAmount nCoinIn = 0, nCoinOut = 0, nBurned = 0;
    std::map<std::string, AssetMovement> mapAssets;
    std::map<CScript, unsigned int> mapInputScripts;      // base script -> input
    std::set<std::string> setInputAddresses;
    std::set<std::string> setInputFingerprints;
    std::map<std::string, CAmount> mapWalletAssets;       // change of what the wallet has
    CAmount nWalletCoins = 0;
    UniValue walletInputs(UniValue::VARR);
    std::set<COutPoint> setSeen;

    for (unsigned int i = 0; i < tx.vin.size(); ++i) {
        const PSBTInput& input = psbt.inputs[i];
        const COutPoint& prevout = tx.vin[i].prevout;
        if (!setSeen.insert(prevout).second)
            warnings.push_back(strprintf("Input %u spends the same output as another input", i));
        for (const auto& keypath : input.hd_keypaths)
            setInputFingerprints.insert(FingerprintToString(keypath.second));

        const std::string state = InputState(prevout);
        if (state != "unspent" && state != "unconfirmed")
            warnings.push_back(strprintf("Input %u: the output to spend is %s", i, state));

        CTxOut utxo;
        if (!psbt.GetInputUTXO(utxo, i)) {
            fAllKnown = false;
            warnings.push_back(strprintf("Input %u: the PSBT does not have the output to spend", i));
        } else {
            if (!input.non_witness_utxo)
                warnings.push_back(strprintf("Input %u: the PSBT only claims what the output to spend is", i));
            std::string name;
            CAmount amount = 0;
            const bool fAsset = GetInputAsset(utxo.scriptPubKey, name, amount);
            const std::string address = ScriptAddress(utxo.scriptPubKey);
            if (!address.empty())
                setInputAddresses.insert(address);
            fRange &= AddAmount(nCoinIn, utxo.nValue);
            if (fAsset) {
                AssetMovement& movement = mapAssets[name];
                fRange &= AddAmount(movement.in, amount);
                movement.from.push_back(address);
            }
            bool fMine = false;
#ifdef ENABLE_WALLET
            fMine = pwallet && pwallet->IsMine(utxo) != ISMINE_NO;
#endif
            if (fAsset && IsAssetNameAnOwner(name))
                warnings.push_back(strprintf("Input %u: a signature spends the owner token %s%s", i, name, fMine ? " of this wallet" : ""));
#ifdef ENABLE_WALLET
            if (fMine) {
                walletInputs.push_back((int)i);
                nWalletCoins -= MoneyRange(utxo.nValue) ? utxo.nValue : 0;
                if (fAsset && MoneyRange(amount))
                    mapWalletAssets[name] -= amount;
            }
#endif
        }

        std::set<int> types;
        if (input.sighash_type)
            types.insert(input.sighash_type);
        for (const auto& sig : input.partial_sigs)
            types.insert(sig.second.second.back());
        if (input.IsFinal()) {
            // Signatures in the usual scripts are pushes of 9 to 73 bytes
            std::vector<PSBTBytes> pushes = input.final_script_witness.stack;
            CScript::const_iterator pc = input.final_script_sig.begin();
            opcodetype opcode;
            PSBTBytes data;
            while (pc < input.final_script_sig.end() && input.final_script_sig.GetOp(pc, opcode, data))
                pushes.push_back(data);
            for (const PSBTBytes& push : pushes) {
                if (push.size() >= 9 && push.size() <= 73 && push[0] == 0x30 && CheckSignatureEncoding(push, SCRIPT_VERIFY_DERSIG, nullptr))
                    types.insert(push.back());
            }
        }
        for (int type : types) {
            if (type == SIGHASH_ALL)
                continue;
            std::string effect;
            if ((type & 0x1f) == SIGHASH_NONE)
                effect = "the outputs can be changed";
            else if ((type & 0x1f) == SIGHASH_SINGLE)
                effect = strprintf("all outputs but number %u can be changed", i);
            if (type & SIGHASH_ANYONECANPAY)
                effect += std::string(effect.empty() ? "" : " and ") + "inputs can be added";
            warnings.push_back(strprintf("Input %u: hash type %s%s%s", i, SighashToString(type), effect.empty() ? "" : ": ", effect));
        }
    }

    // Outputs
    UniValue operations(UniValue::VARR);
    UniValue change(UniValue::VARR);
    UniValue walletOutputs(UniValue::VARR);
    std::set<std::string> setRestricted;
    for (unsigned int i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& out = tx.vout[i];
        const OutputOperation op = GetOutputOperation(out);
        fRange &= AddAmount(nCoinOut, out.nValue);
        const bool fBurn = GetParams().IsBurnAddress(op.address);
        if (fBurn && out.nValue > 0)
            fRange &= AddAmount(nBurned, out.nValue);

        bool fMine = false, fChange = false;
        std::string strChange;
#ifdef ENABLE_WALLET
        if (pwallet) {
            fMine = pwallet->IsMine(out) != ISMINE_NO;
            fChange = fMine && pwallet->IsChange(out);
            if (fChange)
                strChange = "wallet";
        }
#endif
        if (strChange.empty() && !op.address.empty() && setInputAddresses.count(op.address))
            strChange = "address of an input";
        if (strChange.empty()) {
            for (const auto& keypath : psbt.outputs[i].hd_keypaths) {
                // Only a claim of whoever made the PSBT
                const std::vector<uint32_t>& path = keypath.second.path;
                if (setInputFingerprints.count(FingerprintToString(keypath.second)) && path.size() >= 2 && (path[path.size() - 2] & 0x7fffffff) == 1)
                    strChange = "claimed by the derivation path";
            }
        }
        const bool fValue = op.type == "coin" || op.type == "script" || op.type == "transfer" || op.type == "issue" || op.type == "issue owner token" || op.type == "reissue";
        if (!fValue)
            strChange.clear();

        UniValue entry(UniValue::VOBJ);
        entry.pushKV("vout", (int)i);
        entry.pushKV("type", op.type);
        if (!op.asset.empty()) {
            entry.pushKV("asset", op.asset);
            entry.pushKV("asset_type", AssetTypeName(op.asset));
        }
        if (op.amount)
            entry.pushKV("asset_amount", ValueFromAmount(op.amount));
        if (out.nValue || op.type == "coin" || op.type == "script")
            entry.pushKV("amount", ValueFromAmount(out.nValue));
        if (!op.address.empty())
            entry.pushKV("address", op.address);
        if (fBurn)
            entry.pushKV("burn", UniValue(true));
        entry.pushKVs(op.details);
        if (!strChange.empty())
            entry.pushKV("change", strChange);
        if (pwallet && fMine)
            entry.pushKV("ismine", UniValue(true));
        operations.push_back(entry);
        if (!strChange.empty())
            change.push_back((int)i);
        if (fMine)
            walletOutputs.push_back((int)i);

        if (op.type == "unreadable asset" || op.type == "unreadable asset data")
            warnings.push_back(strprintf("Output %u has asset data that can't be read", i));
        if (op.type == "freeze asset" || op.type == "unfreeze asset")
            warnings.push_back(strprintf("Output %u: %s %s for all addresses", i, op.type == "freeze asset" ? "freezes" : "unfreezes", op.asset));
        if (op.type == "verifier")
            warnings.push_back(strprintf("Output %u sets the verifier string of a restricted asset", i));

        if (IsAssetNameAnRestricted(op.asset))
            setRestricted.insert(op.asset);
        if (op.type == "transfer" || op.type == "issue" || op.type == "issue owner token" || op.type == "reissue") {
            AssetMovement& movement = mapAssets[op.asset];
            if (op.type == "transfer") {
                fRange &= AddAmount(movement.out, op.amount);
            } else {
                fRange &= AddAmount(movement.issued, op.amount);
            }
            UniValue to(UniValue::VOBJ);
            to.pushKV("vout", (int)i);
            to.pushKV("address", op.address);
            to.pushKV("amount", ValueFromAmount(op.amount));
            if (!strChange.empty())
                to.pushKV("change", strChange);
            movement.to.push_back(to);
            if (fMine && MoneyRange(op.amount))
                mapWalletAssets[op.asset] += op.amount;
        }
        if (fMine && MoneyRange(out.nValue))
            nWalletCoins += out.nValue;
    }

    UniValue coins(UniValue::VOBJ);
    if (fAllKnown)
        coins.pushKV("in", ValueFromAmount(nCoinIn));
    coins.pushKV("out", ValueFromAmount(nCoinOut));
    if (nBurned)
        coins.pushKV("burned", ValueFromAmount(nBurned));
    if (fAllKnown && fRange && !tx.vin.empty()) {
        const CAmount nFee = nCoinIn - nCoinOut;
        coins.pushKV("fee", ValueFromAmount(nFee));
        if (nFee < 0)
            warnings.push_back("The outputs have more coins than the inputs");
        else if (nFee > maxTxFee)
            warnings.push_back(strprintf("The fee is more than %s %s", FormatMoney(maxTxFee), CURRENCY_UNIT));
    }
    if (!fRange)
        warnings.push_back("An amount is out of range");

    UniValue assets(UniValue::VARR), owners(UniValue::VARR), restricted(UniValue::VARR);
    for (const auto& item : mapAssets) {
        const std::string& name = item.first;
        const AssetMovement& movement = item.second;
        const bool fOwner = IsAssetNameAnOwner(name);
        if (IsAssetNameAnRestricted(name))
            setRestricted.insert(name);

        UniValue from(UniValue::VARR);
        std::set<std::string> setFrom(movement.from.begin(), movement.from.end());
        for (const std::string& address : setFrom)
            from.push_back(address);

        UniValue entry(UniValue::VOBJ);
        entry.pushKV("name", name);
        entry.pushKV("type", AssetTypeName(name));
        entry.pushKV("in", ValueFromAmount(movement.in));
        entry.pushKV("out", ValueFromAmount(movement.out));
        if (movement.issued)
            entry.pushKV("issued", ValueFromAmount(movement.issued));
        entry.pushKV("from", from);
        entry.pushKV("to", movement.to);
        if (fOwner)
            owners.push_back(entry);
        else
            assets.push_back(entry);

        if (fAllKnown && movement.in != movement.out)
            warnings.push_back(strprintf("%s: %s in the inputs, %s in the outputs", name, FormatMoney(movement.in), FormatMoney(movement.out)));
        if (fOwner || AssetTypeName(name) == "unique") {
            for (unsigned int i = 0; i < movement.to.size() && movement.in; ++i) {
                const std::string address = find_value(movement.to[i], "address").get_str();
                if (!setFrom.count(address) && find_value(movement.to[i], "change").isNull())
                    warnings.push_back(strprintf("%s moves to another address: %s", name, address));
            }
        }
    }
    for (const std::string& name : setRestricted)
        restricted.push_back(name);

    UniValue summary(UniValue::VOBJ);
    summary.pushKV("coins", coins);
    summary.pushKV("assets", assets);
    summary.pushKV("owner_tokens", owners);
    summary.pushKV("restricted_assets", restricted);
    summary.pushKV("outputs", operations);
    summary.pushKV("change", change);
#ifdef ENABLE_WALLET
    if (pwallet) {
        UniValue wallet(UniValue::VOBJ), moved(UniValue::VOBJ);
        for (const auto& item : mapWalletAssets)
            moved.pushKV(item.first, ValueFromAmount(item.second));
        wallet.pushKV("inputs", walletInputs);
        wallet.pushKV("outputs", walletOutputs);
        wallet.pushKV("coins", ValueFromAmount(nWalletCoins));
        wallet.pushKV("assets", moved);
        summary.pushKV("wallet", wallet);
    }
#endif
    summary.pushKV("warnings", warnings);
    return summary;
}

static const std::string strPSBTInputsHelp =
    "1. \"inputs\"                  (array, required) A json array of json objects\n"
    "     [\n"
    "       {\n"
    "         \"txid\":\"id\",          (string, required) The transaction id\n"
    "         \"vout\":n,             (numeric, required) The output number\n"
    "         \"sequence\":n,         (numeric, optional) The sequence number\n"
    "         \"sighashtype\":\"type\"  (string, optional, default=ALL) The hash type that signers are to use\n"
    "       }\n"
    "       ,...\n"
    "     ]\n";

static UniValue createpsbt(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() < 2 || request.params.size() > 3)
        throw std::runtime_error(
            "createpsbt [{\"txid\":\"id\",\"vout\":n},...] [{\"address\":(amount or object)},{\"data\":\"hex\"},...] ( locktime )\n"
            "\nCreates a transaction in the Partially Signed Transaction format (BIP174).\n"
            "Implements the Creator role.\n"
            "\nArguments:\n"
            + strPSBTInputsHelp +
            "2. \"outputs\"                 (array or object, required) The outputs, as in createrawtransaction. In an array of such\n"
            "                               objects the order is kept, and an address may be there more than once.\n"
            "3. locktime                  (numeric, optional, default=0) Raw locktime. Non-0 value also locktime-activates inputs\n"
            "\nResult:\n"
            "\"psbt\"        (string)  The resulting raw transaction (base64-encoded string)\n"
            "\nExamples:\n"
            + HelpExampleCli("createpsbt", "\"[{\\\"txid\\\":\\\"myid\\\",\\\"vout\\\":0}]\" \"[{\\\"address\\\":0.01}]\"")
            + HelpExampleCli("createpsbt", "\"[{\\\"txid\\\":\\\"myasset\\\",\\\"vout\\\":0,\\\"sighashtype\\\":\\\"SINGLE|ANYONECANPAY\\\"}]\" \"[{\\\"address\\\":25}]\"")
        );

    RPCTypeCheckArgument(request.params[0], UniValue::VARR);
    if (!request.params[2].isNull())
        RPCTypeCheckArgument(request.params[2], UniValue::VNUM);
    if (!request.params[1].isArray() && !request.params[1].isObject())
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, outputs must be an array or an object");

    PartiallySignedTransaction psbt = CreatePSBT(ConstructTransaction(request.params[0].get_array(), request.params[1], request.params[2]));
    SetPSBTSighashTypes(psbt, request.params[0]);
    return EncodeBase64PSBT(psbt);
}

static UniValue converttopsbt(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 2)
        throw std::runtime_error(
            "converttopsbt \"hexstring\" ( permitsigdata )\n"
            "\nConverts a network serialized transaction to a PSBT. This should be used only with createrawtransaction and fundrawtransaction\n"
            "createpsbt and walletcreatefundedpsbt should be used for new applications.\n"
            "\nArguments:\n"
            "1. \"hexstring\"              (string, required) The hex string of a raw transaction\n"
            "2. permitsigdata            (boolean, optional, default=false) If true, any signatures in the input will be discarded and conversion\n"
            "                              will continue. If false, RPC will fail if any signatures are present.\n"
            "\nResult:\n"
            "\"psbt\"        (string)  The resulting raw transaction (base64-encoded string)\n"
            "\nExamples:\n"
            + HelpExampleCli("converttopsbt", "\"rawtransaction\"")
        );

    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VBOOL}, true);

    CMutableTransaction tx;
    if (!DecodeHexTx(tx, request.params[0].get_str(), true))
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "TX decode failed");

    // Remove all scriptSigs and scriptWitnesses from inputs
    const bool fPermitSigData = !request.params[1].isNull() && request.params[1].get_bool();
    for (CTxIn& input : tx.vin) {
        if ((!input.scriptSig.empty() || !input.scriptWitness.IsNull()) && !fPermitSigData)
            throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Inputs must not have scriptSigs and scriptWitnesses");
        input.scriptSig.clear();
        input.scriptWitness.SetNull();
    }
    return EncodeBase64PSBT(CreatePSBT(tx));
}

static UniValue decodepsbt(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "decodepsbt \"psbt\"\n"
            "\nReturn a JSON object representing the serialized, base64-encoded partially signed transaction, with a summary of\n"
            "what it does.\n"
            "\nArguments:\n"
            "1. \"psbt\"            (string, required) The PSBT base64 string\n"
            "\nResult:\n"
            "{\n"
            "  \"tx\" : { ... },                  (json object) The unsigned transaction, as in decoderawtransaction\n"
            "  \"chain\" : \"hash\",                (string) Genesis block of the chain the PSBT is for, if it says so\n"
            "  \"this_chain\" : true|false,       (boolean) Whether that is the chain of this node\n"
            "  \"global_xpubs\" : [ ... ],        (array) Extended public keys with their origin\n"
            "  \"unknown\" : {                    (json object) The unknown global fields\n"
            "    \"key\" : \"value\"                (key-value pair) An unknown key-value pair, in hex\n"
            "    ,...\n"
            "  },\n"
            "  \"inputs\" : [                     (array of json objects)\n"
            "    {\n"
            "      \"state\" : \"text\",            (string) unspent, unconfirmed, spent in the mempool, spent or unknown\n"
            "      \"non_witness_utxo\" : { ... },  (json object, optional) The transaction with the output to spend\n"
            "      \"witness_utxo\" : { ... },      (json object, optional) The output to spend\n"
            "      \"utxo\" : { ... },              (json object, optional) The output to spend, from either of them\n"
            "      \"partial_signatures\" : {       (json object, optional)\n"
            "        \"pubkey\" : \"signature\"       (string) The public key and signature that corresponds to it\n"
            "      },\n"
            "      \"sighash\" : \"type\",            (string, optional) The sighash type to be used\n"
            "      \"redeem_script\" : { ... },     (json object, optional)\n"
            "      \"witness_script\" : { ... },    (json object, optional)\n"
            "      \"bip32_derivs\" : [             (array of json objects, optional)\n"
            "        {\n"
            "          \"pubkey\" : \"pubkey\",               (string) The public key with the derivation path as the value\n"
            "          \"master_fingerprint\" : \"hex\",      (string) The fingerprint of the master key\n"
            "          \"path\" : \"path\"                    (string) The path\n"
            "        }\n"
            "        ,...\n"
            "      ],\n"
            "      \"hash160_preimages\" : { \"hash\" : \"preimage\" },  (json object, optional)\n"
            "      \"final_scriptSig\" : { ... },     (json object, optional)\n"
            "      \"final_scriptwitness\" : [ ... ], (array, optional)\n"
            "      \"unknown\" : { ... }            (json object, optional) The unknown fields of the input\n"
            "    }\n"
            "    ,...\n"
            "  ],\n"
            "  \"outputs\" : [                    (array of json objects) redeem_script, witness_script, bip32_derivs, unknown\n"
            "    ...\n"
            "  ],\n"
            "  \"signatures_valid\" : true|false, (boolean) False if a signature does not fit the transaction (see signature_error)\n"
            "  \"fee\" : x.xxx,                   (numeric, optional) The transaction fee paid if all UTXOs slots in the PSBT have been filled.\n"
            "  \"summary\" : {                    (json object)\n"
            "    \"coins\" : { \"in\", \"out\", \"burned\", \"fee\" },\n"
            "    \"assets\" : [ { \"name\", \"type\", \"in\", \"out\", \"issued\", \"from\" : [addresses], \"to\" : [ { \"vout\", \"address\", \"amount\", \"change\" } ] } ],\n"
            "    \"owner_tokens\" : [ ... ],      (array) Like assets\n"
            "    \"restricted_assets\" : [ ... ], (array) Names of restricted assets that are moved or changed\n"
            "    \"outputs\" : [ { \"vout\", \"type\", \"asset\", \"asset_amount\", \"amount\", \"address\", \"burn\", \"change\", ... } ],\n"
            "    \"change\" : [ n, ... ],         (array) Outputs that look like change; outputs[].change says why\n"
            "    \"wallet\" : { \"inputs\", \"outputs\", \"coins\", \"assets\" },  (json object) What the wallet gains or loses, if there is one\n"
            "    \"warnings\" : [ \"text\", ... ]   (array) What to look at before signing. Every owner token that a signature spends is there\n"
            "  }\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("decodepsbt", "\"psbt\"")
        );

    RPCTypeCheck(request.params, {UniValue::VSTR});
    const PartiallySignedTransaction psbt = PSBTFromParam(request.params[0], false);

#ifdef ENABLE_WALLET
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    LOCK2(cs_main, pwallet ? &pwallet->cs_wallet : nullptr);
#else
    CWallet* const pwallet = nullptr;
    LOCK(cs_main);
#endif

    UniValue result(UniValue::VOBJ);
    UniValue txUniv(UniValue::VOBJ);
    TxToUniv(CTransaction(*psbt.tx), uint256(), txUniv, false);
    result.pushKV("tx", txUniv);
    uint256 chain;
    if (psbt.GetChain(chain)) {
        result.pushKV("chain", chain.GetHex());
        result.pushKV("this_chain", UniValue(chain == GetParams().GenesisBlock().GetHash()));
    }
    if (!psbt.xpubs.empty()) {
        UniValue xpubs(UniValue::VARR);
        for (const auto& item : psbt.xpubs) {
            UniValue xpub(UniValue::VOBJ);
            xpub.pushKV("xpub", EncodeBase58Check(item.first));
            xpub.pushKV("master_fingerprint", FingerprintToString(item.second));
            xpub.pushKV("path", WriteHDKeypath(item.second.path));
            xpubs.push_back(xpub);
        }
        result.pushKV("global_xpubs", xpubs);
    }
    result.pushKV("unknown", UnknownToUniv(psbt.unknown));

    UniValue inputs(UniValue::VARR);
    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        const PSBTInput& input = psbt.inputs[i];
        UniValue in(UniValue::VOBJ);
        in.pushKV("state", InputState(psbt.tx->vin[i].prevout));
        if (input.non_witness_utxo) {
            UniValue nonWitness(UniValue::VOBJ);
            TxToUniv(*input.non_witness_utxo, uint256(), nonWitness, false);
            in.pushKV("non_witness_utxo", nonWitness);
        }
        if (!input.witness_utxo.IsNull())
            in.pushKV("witness_utxo", OutputToUniv(input.witness_utxo));
        CTxOut utxo;
        if (psbt.GetInputUTXO(utxo, i))
            in.pushKV("utxo", OutputToUniv(utxo));
        if (!input.partial_sigs.empty()) {
            UniValue sigs(UniValue::VOBJ);
            for (const auto& sig : input.partial_sigs)
                sigs.pushKV(HexStr(sig.second.first), HexStr(sig.second.second));
            in.pushKV("partial_signatures", sigs);
        }
        if (input.sighash_type)
            in.pushKV("sighash", SighashToString(input.sighash_type));
        if (!input.redeem_script.empty())
            in.pushKV("redeem_script", ScriptToUniv(input.redeem_script));
        if (!input.witness_script.empty())
            in.pushKV("witness_script", ScriptToUniv(input.witness_script));
        if (!input.hd_keypaths.empty())
            in.pushKV("bip32_derivs", KeypathsToUniv(input.hd_keypaths));
        if (!input.hash160_preimages.empty()) {
            UniValue preimages(UniValue::VOBJ);
            for (const auto& preimage : input.hash160_preimages)
                preimages.pushKV(HexStr(preimage.first), HexStr(preimage.second));
            in.pushKV("hash160_preimages", preimages);
        }
        if (!input.final_script_sig.empty()) {
            UniValue scriptSig(UniValue::VOBJ);
            scriptSig.pushKV("asm", ScriptToAsmStr(input.final_script_sig, true));
            scriptSig.pushKV("hex", HexStr(input.final_script_sig));
            in.pushKV("final_scriptSig", scriptSig);
        }
        if (!input.final_script_witness.IsNull()) {
            UniValue witness(UniValue::VARR);
            for (const auto& item : input.final_script_witness.stack)
                witness.push_back(HexStr(item));
            in.pushKV("final_scriptwitness", witness);
        }
        if (!input.unknown.empty())
            in.pushKV("unknown", UnknownToUniv(input.unknown));
        inputs.push_back(in);
    }
    result.pushKV("inputs", inputs);

    UniValue outputs(UniValue::VARR);
    for (const PSBTOutput& output : psbt.outputs) {
        UniValue out(UniValue::VOBJ);
        if (!output.redeem_script.empty())
            out.pushKV("redeem_script", ScriptToUniv(output.redeem_script));
        if (!output.witness_script.empty())
            out.pushKV("witness_script", ScriptToUniv(output.witness_script));
        if (!output.hd_keypaths.empty())
            out.pushKV("bip32_derivs", KeypathsToUniv(output.hd_keypaths));
        if (!output.unknown.empty())
            out.pushKV("unknown", UnknownToUniv(output.unknown));
        outputs.push_back(out);
    }
    result.pushKV("outputs", outputs);

    std::string error;
    const bool fValid = CheckPSBTSignatures(psbt, error);
    result.pushKV("signatures_valid", UniValue(fValid));
    if (!fValid)
        result.pushKV("signature_error", error);

    const UniValue summary = PSBTSummaryToUniv(psbt, pwallet);
    const UniValue& fee = find_value(find_value(summary, "coins"), "fee");
    if (!fee.isNull())
        result.pushKV("fee", fee);
    result.pushKV("summary", summary);
    return result;
}

static std::vector<PartiallySignedTransaction> PSBTsFromParam(const UniValue& param, size_t nMinimum)
{
    const UniValue txs = param.get_array();
    if (txs.size() < nMinimum)
        throw JSONRPCError(RPC_INVALID_PARAMETER, nMinimum > 1 ? "At least two PSBTs are required" : "Parameter 'txs' cannot be empty");
    std::vector<PartiallySignedTransaction> psbts;
    for (unsigned int i = 0; i < txs.size(); ++i)
        psbts.push_back(PSBTFromParam(txs[i]));
    return psbts;
}

static UniValue combinepsbt(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "combinepsbt [\"psbt\",...]\n"
            "\nCombine multiple partially signed transactions into one transaction.\n"
            "Implements the Combiner role. PSBTs of different transactions, with contradicting data or with signatures that do not\n"
            "fit the transaction are refused.\n"
            "\nArguments:\n"
            "1. \"txs\"                   (string) A json array of base64 strings of partially signed transactions\n"
            "    [\n"
            "      \"psbt\"             (string) A base64 string of a PSBT\n"
            "      ,...\n"
            "    ]\n"
            "\nResult:\n"
            "  \"psbt\"          (string) The base64-encoded partially signed transaction\n"
            "\nExamples:\n"
            + HelpExampleCli("combinepsbt", "[\"mybase64_1\", \"mybase64_2\", \"mybase64_3\"]")
        );

    RPCTypeCheck(request.params, {UniValue::VARR}, true);
    const std::vector<PartiallySignedTransaction> psbts = PSBTsFromParam(request.params[0], 1);
    std::string error;
    for (const PartiallySignedTransaction& psbt : psbts) {
        if (!CheckPSBTSignatures(psbt, error))
            throw JSONRPCError(RPC_INVALID_PARAMETER, error);
    }
    PartiallySignedTransaction merged;
    if (!CombinePSBTs(merged, psbts, error))
        throw JSONRPCError(RPC_INVALID_PARAMETER, error);
    // Once more, as one may have brought what the other lacked to check its signatures
    if (!CheckPSBTSignatures(merged, error))
        throw JSONRPCError(RPC_INVALID_PARAMETER, error);
    return EncodeBase64PSBT(merged);
}

static UniValue finalizepsbt(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 2)
        throw std::runtime_error(
            "finalizepsbt \"psbt\" ( extract )\n"
            "Finalize the inputs of a PSBT. If the transaction is fully signed, it will produce a\n"
            "network serialized transaction which can be broadcast with sendrawtransaction. Otherwise a PSBT will be\n"
            "created which has the final_scriptSig and final_scriptWitness fields filled for inputs that are complete.\n"
            "Implements the Finalizer and Extractor roles.\n"
            "\nArguments:\n"
            "1. \"psbt\"                 (string) A base64 string of a PSBT\n"
            "2. \"extract\"              (boolean, optional, default=true) If true and the transaction is complete,\n"
            "                             extract and return the complete transaction in normal network serialization instead of the PSBT.\n"
            "\nResult:\n"
            "{\n"
            "  \"psbt\" : \"value\",          (string) The base64-encoded partially signed transaction if not extracted\n"
            "  \"hex\" : \"value\",           (string) The hex-encoded network transaction if extracted\n"
            "  \"complete\" : true|false,   (boolean) If the transaction has a complete set of signatures\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("finalizepsbt", "\"psbt\"")
        );

    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VBOOL}, true);
    PartiallySignedTransaction psbt = PSBTFromParam(request.params[0]);
    std::string error;
    if (!CheckPSBTSignatures(psbt, error))
        throw JSONRPCError(RPC_INVALID_PARAMETER, error);

    const bool fExtract = request.params[1].isNull() || request.params[1].get_bool();
    CMutableTransaction mtx;
    const bool fComplete = FinalizeAndExtractPSBT(psbt, mtx);

    UniValue result(UniValue::VOBJ);
    if (fComplete && fExtract)
        result.pushKV("hex", EncodeHexTx(mtx));
    else
        result.pushKV("psbt", EncodeBase64PSBT(psbt));
    result.pushKV("complete", UniValue(fComplete));
    return result;
}

static UniValue KeyIDsToUniv(const std::set<CKeyID>& ids)
{
    UniValue result(UniValue::VARR);
    for (const CKeyID& id : ids)
        result.push_back(HexStr(id));
    return result;
}

static UniValue analyzepsbt(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "analyzepsbt \"psbt\"\n"
            "\nAnalyzes and provides information about the current status of a PSBT and its inputs\n"
            "\nArguments:\n"
            "1. \"psbt\"          (string, required) A base64 string of a PSBT\n"
            "\nResult:\n"
            "{\n"
            "  \"inputs\" : [                      (array of json objects)\n"
            "    {\n"
            "      \"state\" : \"text\",             (string) unspent, unconfirmed, spent in the mempool, spent or unknown\n"
            "      \"has_utxo\" : true|false,      (boolean) Whether a UTXO is provided\n"
            "      \"is_final\" : true|false,      (boolean) Whether the input is finalized\n"
            "      \"missing\" : {                 (json object, optional) Things that are missing that are required to complete this input\n"
            "        \"pubkeys\" : [ \"keyid\" ],      (array, optional) Public key ID, hash160 of the public key, of a public key whose BIP 32\n"
            "                                        derivation path is missing\n"
            "        \"signatures\" : [ \"keyid\" ],   (array, optional) Public key ID of a public key whose signature is missing\n"
            "        \"redeemscript\" : \"hash\",      (string, optional) Hash160 of the redeemScript that is missing\n"
            "        \"witnessscript\" : \"hash\",     (string, optional) Hash160 of the witnessScript that is missing\n"
            "        \"non_witness_utxo\" : true     (boolean, optional) The transaction with the output to spend\n"
            "      },\n"
            "      \"invalid_signatures\" : [ \"keyid\" ],  (array, optional) Signatures that do not fit the transaction\n"
            "      \"next\" : \"role\"               (string, optional) Role of the next person that this input needs to go to\n"
            "    }\n"
            "    ,...\n"
            "  ],\n"
            "  \"estimated_vsize\" : vsize,       (numeric, optional) Estimated vsize of the final signed transaction\n"
            "  \"estimated_feerate\" : feerate,   (numeric, optional) Estimated feerate of the final signed transaction in " + CURRENCY_UNIT + "/kB. Shown only if all UTXO slots in the PSBT have been filled.\n"
            "  \"fee\" : fee,                     (numeric, optional) The transaction fee paid. Shown only if all UTXO slots in the PSBT have been filled.\n"
            "  \"rules\" : {                      (json object, optional) The transaction against the rules of the chain, signatures not counted.\n"
            "                                       Shown only if all UTXO slots in the PSBT have been filled.\n"
            "    \"valid\" : true|false,\n"
            "    \"reject-reason\" : \"text\"\n"
            "  },\n"
            "  \"next\" : \"role\",                 (string, optional) Role of the next person that this psbt needs to go to\n"
            "  \"error\" : \"error\"                (string, optional) Error message if there is one\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("analyzepsbt", "\"psbt\"")
        );

    RPCTypeCheck(request.params, {UniValue::VSTR});
    PartiallySignedTransaction psbt = PSBTFromParam(request.params[0]);
    LOCK(cs_main);

    UniValue result(UniValue::VOBJ);
    UniValue inputs(UniValue::VARR);
    std::string error;
    bool fAllUTXO = true, fAllSize = true, fRange = true;
    CAmount nIn = 0, nOut = 0;
    PSBTRole next = PSBTRole::EXTRACTOR;
    CCoinsView viewDummy;
    CCoinsViewCache view(&viewDummy);
    CMutableTransaction mtx(*psbt.tx);

    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        PSBTInputStatus status;
        SignPSBTInput(nullptr, psbt, i, SIGHASH_ALL, false, false, status);
        const PSBTInput& input = psbt.inputs[i];
        CTxOut utxo;
        UniValue in(UniValue::VOBJ);
        in.pushKV("state", InputState(psbt.tx->vin[i].prevout));
        in.pushKV("has_utxo", UniValue(status.has_utxo));
        in.pushKV("is_final", UniValue(input.IsFinal()));

        PSBTRole role = PSBTRole::EXTRACTOR;
        if (psbt.GetInputUTXO(utxo, i)) {
            fRange &= AddAmount(nIn, utxo.nValue);
            Coin coin;
            coin.out = utxo;
            coin.nHeight = 1;
            view.AddCoin(psbt.tx->vin[i].prevout, std::move(coin), true);
            if (utxo.scriptPubKey.IsUnspendable() && error.empty())
                error = strprintf("PSBT is not valid. Input %u spends unspendable output", i);

            if (input.IsFinal()) {
                mtx.vin[i].scriptSig = input.final_script_sig;
                mtx.vin[i].scriptWitness = input.final_script_witness;
            } else {
                PSBTKeyStore overlay(nullptr, input);
                overlay.AddPubKeysOfScript(utxo.scriptPubKey);
                SignatureData sigdata;
                if (ProduceSignature(DummySignatureCreator(&overlay), utxo.scriptPubKey, sigdata))
                    UpdateTransaction(mtx, i, sigdata);
                else
                    fAllSize = false;
            }
        } else {
            fAllUTXO = false;
        }

        if (!input.IsFinal()) {
            UniValue missing(UniValue::VOBJ);
            if (!status.missing_pubkeys.empty())
                missing.pushKV("pubkeys", KeyIDsToUniv(status.missing_pubkeys));
            if (!status.missing_redeem_script.IsNull())
                missing.pushKV("redeemscript", HexStr(status.missing_redeem_script));
            if (!status.missing_witness_script.IsNull())
                missing.pushKV("witnessscript", HexStr(status.missing_witness_script));
            if (status.need_non_witness_utxo)
                missing.pushKV("non_witness_utxo", UniValue(true));
            const bool fUpdate = !status.has_utxo || !missing.empty();
            if (!status.missing_sigs.empty())
                missing.pushKV("signatures", KeyIDsToUniv(status.missing_sigs));
            if (!missing.empty())
                in.pushKV("missing", missing);
            if (!status.invalid_sigs.empty())
                in.pushKV("invalid_signatures", KeyIDsToUniv(status.invalid_sigs));
            role = fUpdate ? PSBTRole::UPDATER : status.complete ? PSBTRole::FINALIZER : PSBTRole::SIGNER;
        }
        in.pushKV("next", PSBTRoleName(role));
        next = std::min(next, role);
        inputs.push_back(in);
    }
    result.pushKV("inputs", inputs);

    for (const CTxOut& out : psbt.tx->vout)
        fRange &= AddAmount(nOut, out.nValue);
    if (!fRange && error.empty())
        error = "PSBT is not valid. An amount is out of range";

    if (fAllUTXO && fRange && !psbt.inputs.empty()) {
        const CAmount nFee = nIn - nOut;
        if (fAllSize) {
            const int64_t nSize = GetVirtualTransactionSize(CTransaction(mtx));
            result.pushKV("estimated_vsize", nSize);
            if (nFee >= 0)
                result.pushKV("estimated_feerate", ValueFromAmount(CFeeRate(nFee, nSize).GetFeePerK()));
        }
        result.pushKV("fee", ValueFromAmount(nFee));

        const CTransaction tx(*psbt.tx);
        CValidationState state;
        std::vector<std::pair<std::string, uint256>> vReissue;
        bool fValid = CheckTransaction(tx, state) && Consensus::CheckTxAssets(tx, state, view, GetCurrentAssetCache(), true, vReissue);
        std::string reason = state.GetRejectReason();
        if (fValid && nFee < 0) {
            fValid = false;
            reason = "bad-txns-in-belowout";
        }
        UniValue rules(UniValue::VOBJ);
        rules.pushKV("valid", UniValue(fValid));
        if (!fValid)
            rules.pushKV("reject-reason", reason);
        result.pushKV("rules", rules);
    }

    std::string sigError;
    if (error.empty() && !CheckPSBTSignatures(psbt, sigError))
        error = sigError;
    result.pushKV("next", PSBTRoleName(error.empty() ? next : PSBTRole::CREATOR));
    if (!error.empty())
        result.pushKV("error", error);
    return result;
}

namespace {
/** A public key, or an extended public key with the steps below it, and where it comes from */
struct KeyExpression
{
    KeyOriginInfo origin;
    CPubKey pubkey;        // if it is a single key
    CExtPubKey extkey;
    std::vector<uint32_t> steps;
    bool fRange = false;
    int64_t nBegin = 0, nEnd = 999;
};

/** Takes keys and scripts for a PSBT that are in no wallet */
class UpdaterKeyStore : public CBasicKeyStore
{
public:
    std::map<CKeyID, std::pair<CPubKey, KeyOriginInfo>> mapOrigins;

    bool GetPubKey(const CKeyID& address, CPubKey& vchPubKeyOut) const override
    {
        auto it = mapOrigins.find(address);
        if (it == mapOrigins.end())
            return CBasicKeyStore::GetPubKey(address, vchPubKeyOut);
        vchPubKeyOut = it->second.first;
        return true;
    }
};
} // namespace

static KeyExpression ParseKeyExpression(const UniValue& value)
{
    KeyExpression result;
    std::string str = value.isObject() ? find_value(value, "key").get_str() : value.get_str();
    const auto invalid = [&str](const std::string& reason) {
        return JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Invalid key expression \"%s\": %s", str, reason));
    };

    std::string rest = str;
    bool fOrigin = false;
    if (!rest.empty() && rest[0] == '[') {
        const size_t end = rest.find(']');
        if (end == std::string::npos)
            throw invalid("missing ]");
        const std::string strOrigin = rest.substr(1, end - 1);
        rest = rest.substr(end + 1);
        const std::string strFingerprint = strOrigin.substr(0, 8);
        if (strFingerprint.size() != 8 || !IsHex(strFingerprint) || (strOrigin.size() > 8 && (strOrigin[8] != '/' || !ParseHDKeypath(strOrigin.substr(9), result.origin.path))))
            throw invalid("the origin must be an 8 digit fingerprint and a path");
        const PSBTBytes fingerprint = ParseHex(strFingerprint);
        std::copy(fingerprint.begin(), fingerprint.end(), result.origin.fingerprint);
        fOrigin = true;
    }

    const size_t slash = rest.find('/');
    const std::string strKey = rest.substr(0, slash);
    if (IsHex(strKey)) {
        result.pubkey = CPubKey(ParseHex(strKey));
        if (!result.pubkey.IsFullyValid() || slash != std::string::npos)
            throw invalid("not a public key");
        if (!fOrigin) {
            const CKeyID id = result.pubkey.GetID();
            std::copy(id.begin(), id.begin() + 4, result.origin.fingerprint);
        }
        return result;
    }

    result.extkey = CRavenExtPubKey(strKey).GetKey();
    if (!result.extkey.pubkey.IsFullyValid() || CRavenExtPubKey(result.extkey).ToString() != strKey)
        throw invalid("not a public key or an extended public key of this network");
    if (!fOrigin) {
        const CKeyID id = result.extkey.pubkey.GetID();
        std::copy(id.begin(), id.begin() + 4, result.origin.fingerprint);
    }
    if (slash != std::string::npos) {
        std::string strSteps = rest.substr(slash + 1);
        if (strSteps.empty())
            throw invalid("the path after the key is empty");
        if (strSteps == "*" || (strSteps.size() > 2 && strSteps.substr(strSteps.size() - 2) == "/*")) {
            result.fRange = true;
            strSteps = strSteps == "*" ? "" : strSteps.substr(0, strSteps.size() - 2);
        }
        if (!strSteps.empty() && (strSteps[0] == 'm' || !ParseHDKeypath(strSteps, result.steps)))
            throw invalid("the path after the key is not valid");
        for (uint32_t step : result.steps) {
            if (step & 0x80000000)
                throw invalid("an extended public key has no hardened children");
        }
    }

    const UniValue range = value.isObject() ? find_value(value, "range") : NullUniValue;
    if (!range.isNull()) {
        if (range.isNum()) {
            result.nEnd = range.get_int64();
        } else {
            const UniValue& bounds = range.get_array();
            if (bounds.size() != 2)
                throw invalid("range must be a number or two numbers");
            result.nBegin = bounds[0].get_int64();
            result.nEnd = bounds[1].get_int64();
        }
        if (result.nBegin < 0 || result.nEnd < result.nBegin || result.nEnd >= 0x7fffffff || result.nEnd - result.nBegin >= 100000)
            throw invalid("range out of bounds");
    }
    return result;
}

/** Finds which of the keys that a PSBT asks for are in the expression */
static void AddKeyExpression(UpdaterKeyStore& keystore, const KeyExpression& expression, const std::set<CKeyID>& wanted)
{
    if (expression.pubkey.IsValid()) {
        keystore.mapOrigins[expression.pubkey.GetID()] = std::make_pair(expression.pubkey, expression.origin);
        return;
    }
    CExtPubKey parent = expression.extkey;
    KeyOriginInfo origin = expression.origin;
    for (uint32_t step : expression.steps) {
        CExtPubKey child;
        if (!parent.Derive(child, step))
            return;
        parent = child;
        origin.path.push_back(step);
    }
    if (!expression.fRange) {
        keystore.mapOrigins[parent.pubkey.GetID()] = std::make_pair(parent.pubkey, origin);
        return;
    }
    for (int64_t n = expression.nBegin; n <= expression.nEnd; ++n) {
        CExtPubKey child;
        if (!parent.Derive(child, (uint32_t)n) || !wanted.count(child.pubkey.GetID()))
            continue;
        KeyOriginInfo childOrigin = origin;
        childOrigin.path.push_back((uint32_t)n);
        keystore.mapOrigins[child.pubkey.GetID()] = std::make_pair(child.pubkey, childOrigin);
    }
}

void FillPSBTInputsFromChain(PartiallySignedTransaction& psbt)
{
    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        PSBTInput& input = psbt.inputs[i];
        if (input.non_witness_utxo)
            continue;
        CTransactionRef tx;
        uint256 hashBlock;
        const COutPoint& prevout = psbt.tx->vin[i].prevout;
        if (!GetTransaction(prevout.hash, tx, GetParams().GetConsensus(), hashBlock, true))
            continue;
        if (prevout.n >= tx->vout.size())
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Input %u spends an output that does not exist", i));
        if (!input.witness_utxo.IsNull() && input.witness_utxo != tx->vout[prevout.n])
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Input %u: the PSBT claims an output to spend that is not the one in the chain", i));
        input.non_witness_utxo = tx;
    }
}

static UniValue utxoupdatepsbt(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() < 1 || request.params.size() > 3)
        throw std::runtime_error(
            "utxoupdatepsbt \"psbt\" ( [\"key\",...] [\"script\",...] )\n"
            "\nUpdates a PSBT with the transactions of the outputs it spends, retrieved from the UTXO set, the mempool or the\n"
            "transaction index, and optionally with keys and scripts. Needs no wallet. Implements the Updater role.\n"
            "\nArguments:\n"
            "1. \"psbt\"             (string, required) A base64 string of a PSBT\n"
            "2. \"keys\"             (array, optional) Keys whose derivation paths a hardware wallet or other signer needs\n"
            "     [\n"
            "       \"[fingerprint/path]key\"   (string) A public key in hex, or an extended public key that may be followed by /steps and /*.\n"
            "                                 Example: [d34db33f/44'/175'/0']xpub.../0/*\n"
            "       or\n"
            "       {\n"
            "         \"key\": \"...\",           (string, required) The same\n"
            "         \"range\": n or [n,n]     (numeric or array, optional, default=999) Which children to look at for /*\n"
            "       }\n"
            "       ,...\n"
            "     ]\n"
            "3. \"scripts\"          (array, optional) Redeem scripts and witness scripts in hex\n"
            "     [ \"hex\", ... ]\n"
            "\nResult:\n"
            "  \"psbt\"          (string) The base64-encoded partially signed transaction with inputs updated\n"
            "\nExamples:\n"
            + HelpExampleCli("utxoupdatepsbt", "\"psbt\"")
        );

    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VARR, UniValue::VARR}, true);
    PartiallySignedTransaction psbt = PSBTFromParam(request.params[0]);

    UpdaterKeyStore keystore;
    if (!request.params[2].isNull()) {
        const UniValue& scripts = request.params[2].get_array();
        for (unsigned int i = 0; i < scripts.size(); ++i) {
            const PSBTBytes script(ParseHexV(scripts[i], "script"));
            if (!keystore.AddCScript(CScript(script.begin(), script.end())))
                throw JSONRPCError(RPC_INVALID_PARAMETER, "A script is too large");
        }
    }

    FillPSBTInputsFromChain(psbt);

    std::vector<KeyExpression> expressions;
    if (!request.params[1].isNull()) {
        const UniValue& keys = request.params[1].get_array();
        for (unsigned int i = 0; i < keys.size(); ++i)
            expressions.push_back(ParseKeyExpression(keys[i]));
    }

    // The key hashes that are asked for are known once the scripts are
    std::set<CKeyID> wanted;
    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        CTxOut utxo;
        if (psbt.GetInputUTXO(utxo, i)) {
            std::map<CKeyID, CPubKey> pubkeys;
            GetScriptKeys(GetPSBTSpendInfo(utxo.scriptPubKey, PSBTKeyStore(&keystore, psbt.inputs[i])).script, wanted, pubkeys);
        }
    }
    for (unsigned int i = 0; i < psbt.outputs.size(); ++i) {
        std::map<CKeyID, CPubKey> pubkeys;
        GetScriptKeys(GetPSBTSpendInfo(psbt.tx->vout[i].scriptPubKey, PSBTKeyStore(&keystore, psbt.outputs[i])).script, wanted, pubkeys);
    }
    for (const KeyExpression& expression : expressions)
        AddKeyExpression(keystore, expression, wanted);

    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        std::map<CKeyID, CPubKey> pubkeys;
        UpdatePSBTInput(keystore, psbt, i, pubkeys);
        for (const auto& key : pubkeys) {
            auto it = keystore.mapOrigins.find(key.first);
            if (it != keystore.mapOrigins.end())
                psbt.inputs[i].hd_keypaths[it->second.first] = it->second.second;
        }
    }
    for (unsigned int i = 0; i < psbt.outputs.size(); ++i) {
        std::map<CKeyID, CPubKey> pubkeys;
        UpdatePSBTOutput(keystore, psbt, i, pubkeys);
        for (const auto& key : pubkeys) {
            auto it = keystore.mapOrigins.find(key.first);
            if (it != keystore.mapOrigins.end())
                psbt.outputs[i].hd_keypaths[it->second.first] = it->second.second;
        }
    }
    return EncodeBase64PSBT(psbt);
}

void RemoveInvalidPSBTSignatures(PartiallySignedTransaction& psbt)
{
    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        PSBTInput& input = psbt.inputs[i];
        if (input.IsFinal()) {
            if (!VerifyFinalPSBTInput(psbt, i)) {
                input.final_script_sig.clear();
                input.final_script_witness.SetNull();
            }
            continue;
        }
        std::string error;
        CTxOut utxo;
        if (!psbt.GetInputUTXO(utxo, i) || !CheckPSBTInputSignatures(psbt, i, error))
            input.partial_sigs.clear();
    }
}

static UniValue joinpsbts(const JSONRPCRequest& request)
{
    if (request.fHelp || request.params.size() != 1)
        throw std::runtime_error(
            "joinpsbts [\"psbt\",...]\n"
            "\nJoins multiple distinct PSBTs with different inputs and outputs into one PSBT with inputs and outputs from all of the PSBTs.\n"
            "No input in any of the PSBTs can be in more than one of the PSBTs. The order is kept. Signatures stay where they are\n"
            "still valid (the ones of the first PSBT with ANYONECANPAY and SINGLE or NONE), the others are removed.\n"
            "\nArguments:\n"
            "1. \"txs\"                   (string) A json array of base64 strings of partially signed transactions\n"
            "    [\n"
            "      \"psbt\"             (string) A base64 string of a PSBT\n"
            "      ,...\n"
            "    ]\n"
            "\nResult:\n"
            "  \"psbt\"          (string) The base64-encoded partially signed transaction\n"
            "\nExamples:\n"
            + HelpExampleCli("joinpsbts", "[\"mybase64_1\", \"mybase64_2\"]")
        );

    RPCTypeCheck(request.params, {UniValue::VARR}, true);
    const std::vector<PartiallySignedTransaction> psbts = PSBTsFromParam(request.params[0], 2);

    // The highest version and lock time
    CMutableTransaction tx;
    tx.nVersion = psbts[0].tx->nVersion;
    tx.nLockTime = psbts[0].tx->nLockTime;
    std::set<COutPoint> outpoints;
    for (const PartiallySignedTransaction& psbt : psbts) {
        tx.nVersion = std::max(tx.nVersion, psbt.tx->nVersion);
        if ((tx.nLockTime < LOCKTIME_THRESHOLD) != (psbt.tx->nLockTime < LOCKTIME_THRESHOLD) && tx.nLockTime && psbt.tx->nLockTime)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "The PSBTs have lock times of different kinds (height and time)");
        tx.nLockTime = std::max(tx.nLockTime, psbt.tx->nLockTime);
        for (const CTxIn& txin : psbt.tx->vin) {
            if (!outpoints.insert(txin.prevout).second)
                throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Input %s:%d exists in multiple PSBTs", txin.prevout.hash.ToString(), txin.prevout.n));
            tx.vin.push_back(txin);
        }
        tx.vout.insert(tx.vout.end(), psbt.tx->vout.begin(), psbt.tx->vout.end());
    }

    PartiallySignedTransaction joined(tx);
    size_t nIn = 0, nOut = 0;
    for (const PartiallySignedTransaction& psbt : psbts) {
        for (const PSBTInput& input : psbt.inputs)
            joined.inputs[nIn++] = input;
        for (const PSBTOutput& output : psbt.outputs)
            joined.outputs[nOut++] = output;
        joined.xpubs.insert(psbt.xpubs.begin(), psbt.xpubs.end());
        joined.unknown.insert(psbt.unknown.begin(), psbt.unknown.end());
    }
    RemoveInvalidPSBTSignatures(joined);
    return EncodeBase64PSBT(joined);
}

static const CRPCCommand commands[] =
{ //  category              name                      actor (function)         argNames
  //  --------------------- ------------------------  -----------------------  ----------
    { "rawtransactions",    "createpsbt",             &createpsbt,             {"inputs","outputs","locktime"} },
    { "rawtransactions",    "converttopsbt",          &converttopsbt,          {"hexstring","permitsigdata"} },
    { "rawtransactions",    "decodepsbt",             &decodepsbt,             {"psbt"} },
    { "rawtransactions",    "combinepsbt",            &combinepsbt,            {"txs"} },
    { "rawtransactions",    "finalizepsbt",           &finalizepsbt,           {"psbt","extract"} },
    { "rawtransactions",    "analyzepsbt",            &analyzepsbt,            {"psbt"} },
    { "rawtransactions",    "utxoupdatepsbt",         &utxoupdatepsbt,         {"psbt","keys","scripts"} },
    { "rawtransactions",    "joinpsbts",              &joinpsbts,              {"txs"} },
};

void RegisterPSBTRPCCommands(CRPCTable& t)
{
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++)
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
}
