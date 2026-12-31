// Copyright (c) 2009-2019 The Bitcoin Core developers
// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "wallet/psbtwallet.h"

#include "assets/assets.h"
#include "base58.h"
#include "chainparams.h"
#include "coins.h"
#include "core_io.h"
#include "policy/fees.h"
#include "policy/policy.h"
#include "policy/rbf.h"
#include "rpc/mining.h"
#include "rpc/rpcpsbt.h"
#include "rpc/rawtransaction.h"
#include "rpc/safemode.h"
#include "rpc/server.h"
#include "utilmoneystr.h"
#include "validation.h"
#include "wallet/fees.h"
#include "wallet/rpcwallet.h"

#include <univalue.h>

/** Largest scriptSig of a key hash: signature and compressed public key */
static const unsigned int PSBT_KEY_HASH_INPUT_SIZE = 108;
/** Guess for an input of somebody else of which only the script hash is known */
static const unsigned int PSBT_UNKNOWN_INPUT_SIZE = 300;

bool GetKeyOrigin(const CWallet* pwallet, const CKeyID& keyid, KeyOriginInfo& origin)
{
    AssertLockHeld(pwallet->cs_wallet);
    // Fingerprints that were worked out while the wallet was unlocked. Needs no disk, the seed gives them again
    static CCriticalSection cs_fingerprints;
    static std::map<std::pair<std::string, CKeyID>, KeyOriginInfo> mapFingerprints;

    auto it = pwallet->mapKeyMetadata.find(keyid);
    std::vector<uint32_t> path;
    if (it == pwallet->mapKeyMetadata.end() || !ParseHDKeypath(it->second.hdKeypath, path) || path.empty())
        return false;

    const bool fBip44 = pwallet->IsBip44Enabled();
    const std::pair<std::string, CKeyID> id(pwallet->GetName() + (fBip44 ? "/44" : ""), it->second.hd_seed_id);

    LOCK(cs_fingerprints);
    if (pwallet->IsLocked()) {
        auto known = mapFingerprints.find(id);
        if (known == mapFingerprints.end())
            return false;
        origin = known->second;
        origin.path = path;
        return true;
    }

    CExtKey key;
    if (fBip44) {
        uint256 hash;
        std::vector<unsigned char> vchWords, vchPassphrase, vchSeed;
        const_cast<CWallet*>(pwallet)->GetBip39Data(hash, vchWords, vchPassphrase, vchSeed);
        if (vchSeed.empty())
            return false;
        key.SetSeed(vchSeed.data(), vchSeed.size());
        memory_cleanse(vchSeed.data(), vchSeed.size());
        memory_cleanse(vchWords.data(), vchWords.size());
        memory_cleanse(vchPassphrase.data(), vchPassphrase.size());
    } else {
        CKey seed;
        if (!pwallet->GetKey(it->second.hd_seed_id, seed))
            return false;
        key.SetSeed(seed.begin(), seed.size());
    }

    KeyOriginInfo info;
    const CKeyID master = key.key.GetPubKey().GetID();
    std::copy(master.begin(), master.begin() + 4, info.fingerprint);
    for (uint32_t step : path) {
        CExtKey child;
        if (!key.Derive(child, step))
            return false;
        key = child;
    }
    // A key of an earlier seed, or of another wallet
    if (key.key.GetPubKey().GetID() != keyid)
        return false;
    mapFingerprints[id] = info;
    origin = info;
    origin.path = path;
    return true;
}

bool FillPSBT(const CWallet* pwallet, PartiallySignedTransaction& psbt, int sighash, bool sign, bool bip32derivs, bool finalize, bool& complete, std::vector<PSBTInputStatus>& statuses, std::string& strError)
{
    AssertLockHeld(cs_main);
    LOCK(pwallet->cs_wallet);
    complete = true;
    statuses.clear();

    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        PSBTInput& input = psbt.inputs[i];
        const COutPoint& prevout = psbt.tx->vin[i].prevout;
        auto it = pwallet->mapWallet.find(prevout.hash);
        if (it != pwallet->mapWallet.end() && !input.IsFinal()) {
            if (prevout.n >= it->second.tx->vout.size()) {
                strError = strprintf("Input %u spends an output that does not exist", i);
                return false;
            }
            if (!input.witness_utxo.IsNull() && input.witness_utxo != it->second.tx->vout[prevout.n]) {
                strError = strprintf("Input %u: the PSBT claims an output to spend that is not the one in the wallet", i);
                return false;
            }
            if (!input.non_witness_utxo)
                input.non_witness_utxo = it->second.tx;
        }

        std::map<CKeyID, CPubKey> pubkeys;
        UpdatePSBTInput(*pwallet, psbt, i, pubkeys);
        if (bip32derivs) {
            for (const auto& key : pubkeys) {
                KeyOriginInfo origin;
                if (GetKeyOrigin(pwallet, key.first, origin))
                    input.hd_keypaths[key.second] = origin;
            }
        }
        // Witness signers look for the output itself
        CTxOut utxo;
        if (!input.IsFinal() && psbt.GetInputUTXO(utxo, i) && input.witness_utxo.IsNull() && GetPSBTSpendInfo(utxo.scriptPubKey, PSBTKeyStore(pwallet, input)).witness)
            input.witness_utxo = utxo;
    }

    for (unsigned int i = 0; i < psbt.outputs.size(); ++i) {
        std::map<CKeyID, CPubKey> pubkeys;
        UpdatePSBTOutput(*pwallet, psbt, i, pubkeys);
        if (!bip32derivs)
            continue;
        for (const auto& key : pubkeys) {
            KeyOriginInfo origin;
            if (GetKeyOrigin(pwallet, key.first, origin))
                psbt.outputs[i].hd_keypaths[key.second] = origin;
        }
    }

    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        PSBTInputStatus status;
        complete &= SignPSBTInput(pwallet, psbt, i, sighash, sign, finalize, status);
        statuses.push_back(status);
    }
    return true;
}

/** Size of the scripts that will spend an output, as a transaction with dummy signatures */
static void AddDummyInput(const CWallet* pwallet, CMutableTransaction& tx, unsigned int index, const CScript& scriptPubKey)
{
    SignatureData sigdata;
    if (!ProduceSignature(DummySignatureCreator(pwallet), scriptPubKey, sigdata)) {
        std::set<CKeyID> ids;
        std::map<CKeyID, CPubKey> pubkeys;
        GetScriptKeys(scriptPubKey, ids, pubkeys);
        const std::vector<unsigned char> zeros(ids.size() == 1 ? PSBT_KEY_HASH_INPUT_SIZE : PSBT_UNKNOWN_INPUT_SIZE, 0);
        sigdata = SignatureData(CScript(zeros.begin(), zeros.end()));
    }
    UpdateTransaction(tx, index, sigdata);
}

/** Script for the change of an asset. Change of a restricted asset must go to an address that its verifier accepts */
static bool GetAssetChangeScript(const std::string& name, const CScript& scriptChange, const std::vector<CTxDestination>& vFrom, CScript& scriptRet, std::string& strError)
{
    scriptRet = scriptChange;
    if (!IsAssetNameAnRestricted(name))
        return true;

    CNullAssetTxVerifierString verifier;
    if (!passets || !passets->GetAssetVerifierStringIfExists(name, verifier)) {
        strError = _("Verifier String for asset trasnfer, not found");
        return false;
    }
    std::vector<CTxDestination> vCandidates;
    CTxDestination dest;
    if (ExtractDestination(scriptChange, dest))
        vCandidates.push_back(dest);
    vCandidates.insert(vCandidates.end(), vFrom.begin(), vFrom.end());
    for (const CTxDestination& candidate : vCandidates) {
        std::string strReason;
        const std::string address = EncodeDestination(candidate);
        if (ContextualCheckVerifierString(passets, verifier.verifier_string, address, strReason) &&
            !passets->CheckForAddressRestriction(name, address, true)) {
            scriptRet = GetScriptForDestination(candidate);
            return true;
        }
    }
    strError = _("Failed to find restricted asset change address from inputs");
    return false;
}

bool FundPSBTTransaction(CWallet* pwallet, CMutableTransaction& tx, const std::map<COutPoint, CTxOut>& mapInputs, const PSBTFundOptions& options, PSBTFundResult& result, std::string& strError)
{
    AssertLockHeld(cs_main);
    LOCK(pwallet->cs_wallet);
    const CMutableTransaction txIn(tx);

    // What the outputs need
    CAmount nCoinOut = 0;
    std::map<std::string, CAmount> mapAssetNeed;
    bool fIssue = false;
    size_t nFirstAsset = tx.vout.size();
    for (size_t i = 0; i < tx.vout.size(); ++i) {
        const CTxOut& out = tx.vout[i];
        nCoinOut += out.nValue;
        if (!MoneyRange(out.nValue) || !MoneyRange(nCoinOut)) {
            strError = _("Transaction amounts must not be negative");
            return false;
        }
        int nType = 0;
        bool fIsOwner = false;
        const bool fAsset = out.scriptPubKey.IsAssetScript(nType, fIsOwner);
        if ((fAsset || out.scriptPubKey.IsNullAsset()) && nFirstAsset == tx.vout.size())
            nFirstAsset = i;
        if (!fAsset)
            continue;
        CAssetTransfer transfer;
        std::string strAddress;
        if (nType != TX_TRANSFER_ASSET) {
            fIssue = true;
        } else if (TransferAssetFromScript(out.scriptPubKey, transfer, strAddress)) {
            CAmount& nNeed = mapAssetNeed[transfer.strName];
            nNeed += transfer.nAmount;
            if (transfer.nAmount <= 0 || !MoneyRange(nNeed)) {
                strError = _("Asset Transfer amounts must be greater than 0");
                return false;
            }
        }
    }

    // What the inputs have
    CAmount nCoinIn = 0;
    std::map<std::string, CAmount> mapAssetIn;
    std::map<std::string, std::vector<CTxDestination>> mapAssetFrom;
    std::vector<CScript> vInputScripts;
    const auto addAsset = [&](const CTxOut& out) {
        CAssetOutputEntry data;
        if (!out.scriptPubKey.IsAssetScript() || !GetAssetData(out.scriptPubKey, data))
            return;
        mapAssetIn[data.assetName] += data.nAmount;
        mapAssetFrom[data.assetName].push_back(data.destination);
    };
    for (const CTxIn& txin : tx.vin) {
        auto it = mapInputs.find(txin.prevout);
        if (it == mapInputs.end()) {
            strError = strprintf(_("Input %s:%d was not found (already spent, or its transaction is unknown)"), txin.prevout.hash.ToString(), txin.prevout.n);
            return false;
        }
        nCoinIn += it->second.nValue;
        if (!MoneyRange(it->second.nValue) || !MoneyRange(nCoinIn)) {
            strError = _("Transaction amounts must not be negative");
            return false;
        }
        addAsset(it->second);
        vInputScripts.push_back(it->second.scriptPubKey);
    }

    const uint32_t nSequence = CTxIn::SEQUENCE_FINAL - 1;
    std::vector<CTxIn> vAdded;

    // Assets from the wallet
    std::map<std::string, CAmount> mapAssetMissing;
    for (const auto& need : mapAssetNeed) {
        const CAmount nMissing = need.second - (mapAssetIn.count(need.first) ? mapAssetIn[need.first] : 0);
        if (nMissing > 0)
            mapAssetMissing[need.first] = nMissing;
    }
    if (!mapAssetMissing.empty()) {
        std::map<std::string, std::vector<COutput>> mapAvailable, mapChoice;
        pwallet->AvailableAssets(mapAvailable, true, &options.coinControl);
        for (const auto& missing : mapAssetMissing) {
            for (const COutput& coin : mapAvailable[missing.first]) {
                if (!mapInputs.count(COutPoint(coin.tx->GetHash(), coin.i)))
                    mapChoice[missing.first].push_back(coin);
            }
        }
        std::set<CInputCoin> setAssets;
        std::map<std::string, CAmount> mapSelected;
        const bool fSelected = pwallet->SelectAssetsForPSBT(mapChoice, mapAssetMissing, setAssets, mapSelected);
        for (const auto& missing : mapAssetMissing) {
            if (!fSelected || !mapSelected.count(missing.first) || mapSelected[missing.first] < missing.second) {
                strError = strprintf(_("Insufficient asset funds: %s"), missing.first);
                return false;
            }
        }
        for (const CInputCoin& coin : setAssets) {
            vAdded.push_back(CTxIn(coin.outpoint, CScript(), nSequence));
            addAsset(coin.txout);
            nCoinIn += coin.txout.nValue;
            vInputScripts.push_back(coin.txout.scriptPubKey);
        }
    }

    // Change
    CReserveKey reservekey(pwallet);
    CScript scriptChange, scriptAssetChange;
    bool fReserved = false;
    if (!boost::get<CNoDestination>(&options.coinControl.destChange)) {
        scriptChange = GetScriptForDestination(options.coinControl.destChange);
    } else {
        CPubKey pubkey;
        if (!reservekey.GetReservedKey(pubkey, true)) {
            strError = _("Keypool ran out, please call keypoolrefill first");
            return false;
        }
        scriptChange = GetScriptForDestination(pubkey.GetID());
        fReserved = true;
    }
    scriptAssetChange = boost::get<CNoDestination>(&options.coinControl.assetDestChange) ? scriptChange : GetScriptForDestination(options.coinControl.assetDestChange);

    // An issue or reissue has to come last, its owner token just before it. Otherwise the outputs that are there stay
    // where they are, so that a signature of SINGLE fits
    std::vector<CTxOut> vAssetChange;
    for (const auto& in : mapAssetIn) {
        const CAmount nChange = in.second - (mapAssetNeed.count(in.first) ? mapAssetNeed[in.first] : 0);
        if (nChange <= 0)
            continue;
        CScript script;
        if (!GetAssetChangeScript(in.first, scriptAssetChange, mapAssetFrom[in.first], script, strError))
            return false;
        CAssetTransfer transfer(in.first, nChange);
        transfer.ConstructTransaction(script);
        vAssetChange.push_back(CTxOut(0, script));
    }
    const size_t nAssetChangeAt = fIssue ? nFirstAsset : tx.vout.size();
    tx.vout.insert(tx.vout.begin() + nAssetChangeAt, vAssetChange.begin(), vAssetChange.end());

    size_t nChangeAt;
    if (options.nChangePosition != -1) {
        if (options.nChangePosition < 0 || (size_t)options.nChangePosition > tx.vout.size()) {
            strError = _("Change index out of range");
            return false;
        }
        nChangeAt = options.nChangePosition;
    } else if (nFirstAsset == txIn.vout.size() && txIn.vin.empty()) {
        nChangeAt = GetRandInt(tx.vout.size() + 1);
    } else {
        nChangeAt = fIssue ? nFirstAsset : tx.vout.size();
    }

    const std::vector<CTxIn> vPreset = tx.vin;
    const std::vector<CTxOut> vOutputs = tx.vout;
    const CFeeRate discardRate = GetDiscardRate(::feeEstimator);
    const int nSubtract = options.setSubtractFeeFromOutputs.size();
    // Where an output of the caller is now
    const auto position = [&](int n) { return (size_t)n < nAssetChangeAt ? n : n + (int)vAssetChange.size(); };

    std::vector<COutput> vAvailable, vChoice;
    pwallet->AvailableCoins(vAvailable, true, &options.coinControl);
    for (const COutput& coin : vAvailable) {
        if (!mapInputs.count(COutPoint(coin.tx->GetHash(), coin.i)))
            vChoice.push_back(coin);
    }

    CAmount nFee = 0;
    bool fChange = false;
    for (int nTries = 0;; ++nTries) {
        if (nTries > 100) {
            strError = _("Transaction fee and change calculation failed");
            return false;
        }
        tx.vin = vPreset;
        tx.vin.insert(tx.vin.end(), vAdded.begin(), vAdded.end());
        tx.vout = vOutputs;
        std::vector<CScript> vScripts = vInputScripts;

        // Fee from the outputs, equally, the first pays the remainder
        bool fFirst = true;
        for (int n : options.setSubtractFeeFromOutputs) {
            CTxOut& out = tx.vout[position(n)];
            out.nValue -= nFee / nSubtract + (fFirst ? nFee % nSubtract : 0);
            fFirst = false;
            if (out.nValue < 0 || IsDust(out, ::dustRelayFee)) {
                strError = _("The transaction amount is too small to pay the fee");
                return false;
            }
        }

        const CAmount nTarget = nCoinOut + (nSubtract ? 0 : nFee);
        CAmount nValueIn = nCoinIn;
        if (nValueIn < nTarget) {
            std::set<CInputCoin> setCoins;
            CAmount nSelected = 0;
            if (!pwallet->SelectCoinsForPSBT(vChoice, nTarget - nValueIn, setCoins, nSelected)) {
                strError = _("Insufficient funds");
                return false;
            }
            for (const CInputCoin& coin : setCoins) {
                tx.vin.push_back(CTxIn(coin.outpoint, CScript(), nSequence));
                vScripts.push_back(coin.txout.scriptPubKey);
            }
            nValueIn += nSelected;
        }

        const CAmount nChange = nValueIn - nTarget;
        CTxOut txoutChange(nChange, scriptChange);
        fChange = nChange > 0 && !IsDust(txoutChange, discardRate);
        if (fChange)
            tx.vout.insert(tx.vout.begin() + nChangeAt, txoutChange);

        CMutableTransaction txDummy(tx);
        for (unsigned int i = 0; i < txDummy.vin.size(); ++i)
            AddDummyInput(pwallet, txDummy, i, vScripts[i]);
        const unsigned int nBytes = GetVirtualTransactionSize(CTransaction(txDummy));
        const CAmount nNeeded = GetMinimumFee(nBytes, options.coinControl, ::mempool, ::feeEstimator, nullptr);
        if (nNeeded < ::minRelayTxFee.GetFee(nBytes)) {
            strError = _("Transaction too large for fee policy");
            return false;
        }
        const CAmount nPaid = nFee + (fChange ? 0 : nChange);
        if (nPaid >= nNeeded) {
            CAmount nTooMuch = nFee - nNeeded;
            if (fChange && nTooMuch > 0 && !nSubtract) {
                tx.vout[nChangeAt].nValue += nTooMuch;
                nFee = nNeeded;
            }
            result.nFee = nFee + (fChange ? 0 : nChange);
            break;
        }
        nFee = nNeeded;
    }
    if (result.nFee > maxTxFee) {
        strError = strprintf(_("The fee of %s is more than -maxtxfee"), FormatMoney(result.nFee));
        return false;
    }

    result.nChangePosition = fChange ? (int)nChangeAt : -1;
    for (size_t i = 0; i < vAssetChange.size(); ++i) {
        size_t n = nAssetChangeAt + i;
        if (fChange && nChangeAt <= n)
            ++n;
        result.vAssetChangePositions.push_back(n);
    }
    bool fUsed = fChange;
    for (const CTxOut& out : vAssetChange)
        fUsed |= std::search(out.scriptPubKey.begin(), out.scriptPubKey.end(), scriptChange.begin(), scriptChange.end()) != out.scriptPubKey.end();
    if (fReserved && fUsed)
        reservekey.KeepKey();

    if (options.fLockUnspents) {
        for (size_t i = vPreset.size(); i < tx.vin.size(); ++i)
            pwallet->LockCoin(tx.vin[i].prevout);
    }
    return true;
}

/** Transactions of the outputs to spend, from the wallet, the mempool or the chain */
static std::map<COutPoint, CTxOut> GetInputs(const CWallet* pwallet, const CMutableTransaction& tx)
{
    std::map<COutPoint, CTxOut> result;
    for (const CTxIn& txin : tx.vin) {
        auto it = pwallet->mapWallet.find(txin.prevout.hash);
        CTransactionRef prev;
        uint256 hashBlock;
        if (it != pwallet->mapWallet.end())
            prev = it->second.tx;
        else if (!GetTransaction(txin.prevout.hash, prev, GetParams().GetConsensus(), hashBlock, true))
            continue;
        if (txin.prevout.n < prev->vout.size())
            result[txin.prevout] = prev->vout[txin.prevout.n];
    }
    return result;
}

UniValue walletprocesspsbt(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        return NullUniValue;

    if (request.fHelp || request.params.size() < 1 || request.params.size() > 5)
        throw std::runtime_error(
            "walletprocesspsbt \"psbt\" ( sign sighashtype bip32derivs finalize )\n"
            "\nUpdate a PSBT with input information from our wallet and then sign inputs that we can sign for.\n"
            "Implements the Updater, Signer and Finalizer roles. Look at decodepsbt first: it shows what the transaction does.\n"
            "A PSBT for another chain, with signatures that do not fit the transaction or with false claims about the outputs it\n"
            "spends is refused.\n"
            + HelpRequiringPassphrase(pwallet) + "\n"
            "\nArguments:\n"
            "1. \"psbt\"                      (string, required) The transaction base64 string\n"
            "2. sign                          (boolean, optional, default=true) Also sign the transaction when updating\n"
            "3. \"sighashtype\"            (string, optional, default=ALL) The signature hash type to sign with. An input of ours for which\n"
            "                                 the PSBT asks for another type is refused. Must be one of\n"
            "       \"ALL\"\n"
            "       \"NONE\"\n"
            "       \"SINGLE\"\n"
            "       \"ALL|ANYONECANPAY\"\n"
            "       \"NONE|ANYONECANPAY\"\n"
            "       \"SINGLE|ANYONECANPAY\"\n"
            "4. bip32derivs                   (boolean, optional, default=true) Include the derivation paths of public keys that we know\n"
            "5. finalize                      (boolean, optional, default=true) Also finalize inputs that are complete\n"
            "\nResult:\n"
            "{\n"
            "  \"psbt\" : \"value\",          (string) The base64-encoded partially signed transaction\n"
            "  \"complete\" : true|false,   (boolean) If the transaction has a complete set of signatures\n"
            "  \"signed\" : [ n, ... ],     (array) Inputs that were signed just now\n"
            "  \"warnings\" : [ \"text\" ]    (array) What decodepsbt warns of\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("walletprocesspsbt", "\"psbt\"")
        );

    RPCTypeCheck(request.params, {UniValue::VSTR, UniValue::VBOOL, UniValue::VSTR, UniValue::VBOOL, UniValue::VBOOL}, true);
    ObserveSafeMode();

    PartiallySignedTransaction psbt = PSBTFromParam(request.params[0]);
    const bool fSign = request.params[1].isNull() || request.params[1].get_bool();
    const int nHashType = PSBTSighashFromParam(request.params[2]);
    const bool fDerivs = request.params[3].isNull() || request.params[3].get_bool();
    const bool fFinalize = request.params[4].isNull() || request.params[4].get_bool();

    LOCK2(cs_main, pwallet->cs_wallet);
    if (fSign)
        EnsureWalletIsUnlocked(pwallet);

    std::string strError;
    FillPSBTInputsFromChain(psbt);
    if (!CheckPSBTSignatures(psbt, strError))
        throw JSONRPCError(RPC_INVALID_PARAMETER, strError);

    PartiallySignedTransaction filled(psbt);
    bool fComplete = false;
    std::vector<PSBTInputStatus> statuses;
    if (!FillPSBT(pwallet, filled, nHashType, fSign, fDerivs, fFinalize, fComplete, statuses, strError))
        throw JSONRPCError(RPC_INVALID_PARAMETER, strError);

    UniValue signedInputs(UniValue::VARR);
    for (unsigned int i = 0; i < statuses.size(); ++i) {
        if (statuses[i].sighash_mismatch)
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Input %u asks for a signature of type %s, which is not the one given (%s)", i, SighashToString(filled.inputs[i].sighash_type), SighashToString(nHashType)));
        if (statuses[i].bad_single)
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Input %u: SINGLE needs an output at the same index", i));
        if (!statuses[i].signed_keys.empty())
            signedInputs.push_back((int)i);
    }

    UniValue result(UniValue::VOBJ);
    result.pushKV("psbt", EncodeBase64PSBT(filled));
    result.pushKV("complete", UniValue(fComplete));
    result.pushKV("signed", signedInputs);
    result.pushKV("warnings", find_value(PSBTSummaryToUniv(filled, pwallet), "warnings"));
    return result;
}

UniValue walletcreatefundedpsbt(const JSONRPCRequest& request)
{
    CWallet* const pwallet = GetWalletForJSONRPCRequest(request);
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp))
        return NullUniValue;

    if (request.fHelp || request.params.size() < 2 || request.params.size() > 5)
        throw std::runtime_error(
            "walletcreatefundedpsbt [{\"txid\":\"id\",\"vout\":n},...] [{\"address\":(amount or object)},{\"data\":\"hex\"},...] ( locktime options bip32derivs )\n"
            "\nCreates and funds a transaction in the Partially Signed Transaction format. Inputs will be added if supplied inputs are not enough:\n"
            "coins, assets and owner tokens. Implements the Creator and Updater roles.\n"
            "The operations are those of createrawtransaction. An operation that needs an owner token or qualifier has an output for it, which\n"
            "makes the wallet add it as an input. Burn outputs have to be given, as in createrawtransaction.\n"
            "Inputs of others may be given. They are used in full, so the rest of their assets and coins is change.\n"
            "\nArguments:\n"
            "1. \"inputs\"                  (array, required) A json array of json objects, may be empty\n"
            "     [\n"
            "       {\n"
            "         \"txid\":\"id\",          (string, required) The transaction id\n"
            "         \"vout\":n,             (numeric, required) The output number\n"
            "         \"sequence\":n,         (numeric, optional) The sequence number\n"
            "         \"sighashtype\":\"type\"  (string, optional, default=ALL) The hash type that signers are to use\n"
            "       }\n"
            "       ,...\n"
            "     ]\n"
            "2. \"outputs\"                 (array or object, required) The outputs, as in createrawtransaction. In an array of such\n"
            "                               objects the order is kept, and an address may be there more than once.\n"
            "3. locktime                  (numeric, optional, default=0) Raw locktime. Non-0 value also locktime-activates inputs\n"
            "4. options                   (object, optional)\n"
            "   {\n"
            "     \"psbt\"                   (string, optional) A PSBT to start from, for example a swap offer. Its inputs and outputs come\n"
            "                              first and its version and lock time are kept, so signatures of SINGLE|ANYONECANPAY stay valid.\n"
            "                              Signatures that do not are removed\n"
            "     \"changeAddress\"          (string, optional, default pool address) The address to receive the change\n"
            "     \"assetChangeAddress\"     (string, optional, default changeAddress) The address to receive the change of assets. Change of a\n"
            "                              restricted asset goes to an address of its inputs if the verifier does not accept this one\n"
            "     \"changePosition\"         (numeric, optional, default random, or after the other coin outputs if there are assets) The index of\n"
            "                              the change output\n"
            "     \"includeWatching\"        (boolean, optional, default false) Also select inputs which are watch only\n"
            "     \"lockUnspents\"           (boolean, optional, default false) Lock selected unspent outputs\n"
            "     \"feeRate\"                (numeric, optional, default not set: makes wallet determine the fee) Set a specific fee rate in " + CURRENCY_UNIT + "/kB\n"
            "     \"subtractFeeFromOutputs\" (array, optional) A json array of integers.\n"
            "                              The fee will be equally deducted from the amount of each specified output.\n"
            "                              The outputs are specified by their zero-based index, before any change output is added.\n"
            "                                  [vout_index,...]\n"
            "     \"conf_target\"            (numeric, optional) Confirmation target (in blocks)\n"
            "     \"estimate_mode\"          (string, optional, default=UNSET) The fee estimate mode, must be one of:\n"
            "         \"UNSET\"\n"
            "         \"ECONOMICAL\"\n"
            "         \"CONSERVATIVE\"\n"
            "   }\n"
            "5. bip32derivs               (boolean, optional, default=true) Include the derivation paths of public keys that we know\n"
            "\nResult:\n"
            "{\n"
            "  \"psbt\": \"value\",        (string)  The resulting raw transaction (base64-encoded string)\n"
            "  \"fee\": n,               (numeric) Fee in " + CURRENCY_UNIT + " the resulting transaction pays\n"
            "  \"changepos\": n,         (numeric) The position of the added change output, or -1\n"
            "  \"assetchangepos\": [ n ] (array) The positions of the added outputs with asset change\n"
            "}\n"
            "\nExamples:\n"
            + HelpExampleCli("walletcreatefundedpsbt", "\"[]\" \"[{\\\"address\\\":0.5}]\"")
            + HelpExampleCli("walletcreatefundedpsbt", "\"[]\" \"[{\\\"address\\\":{\\\"transfer\\\":{\\\"MYASSET\\\":50}}}]\"")
        );

    ObserveSafeMode();
    RPCTypeCheckArgument(request.params[0], UniValue::VARR);
    if (!request.params[1].isArray() && !request.params[1].isObject())
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid parameter, outputs must be an array or an object");
    if (!request.params[2].isNull())
        RPCTypeCheckArgument(request.params[2], UniValue::VNUM);
    if (!request.params[4].isNull())
        RPCTypeCheckArgument(request.params[4], UniValue::VBOOL);

    CMutableTransaction tx = ConstructTransaction(request.params[0].get_array(), request.params[1], request.params[2]);
    PartiallySignedTransaction base;
    if (!request.params[3].isNull() && request.params[3].get_obj().exists("psbt")) {
        base = PSBTFromParam(request.params[3]["psbt"]);
        std::string strBaseError;
        if (!CheckPSBTSignatures(base, strBaseError))
            throw JSONRPCError(RPC_INVALID_PARAMETER, strBaseError);
        if (!request.params[2].isNull() && tx.nLockTime != base.tx->nLockTime)
            throw JSONRPCError(RPC_INVALID_PARAMETER, "The lock time is the one of the PSBT to start from");
        CMutableTransaction joined(*base.tx);
        joined.vin.insert(joined.vin.end(), tx.vin.begin(), tx.vin.end());
        joined.vout.insert(joined.vout.end(), tx.vout.begin(), tx.vout.end());
        tx = joined;
    }
    if (tx.vout.empty())
        throw JSONRPCError(RPC_INVALID_PARAMETER, "TX must have at least one output");

    PSBTFundOptions fund;
    if (!request.params[3].isNull()) {
        const UniValue& options = request.params[3].get_obj();
        RPCTypeCheckObj(options,
            {
                {"psbt", UniValueType(UniValue::VSTR)},
                {"changeAddress", UniValueType(UniValue::VSTR)},
                {"assetChangeAddress", UniValueType(UniValue::VSTR)},
                {"changePosition", UniValueType(UniValue::VNUM)},
                {"includeWatching", UniValueType(UniValue::VBOOL)},
                {"lockUnspents", UniValueType(UniValue::VBOOL)},
                {"feeRate", UniValueType()}, // will be checked below
                {"subtractFeeFromOutputs", UniValueType(UniValue::VARR)},
                {"conf_target", UniValueType(UniValue::VNUM)},
                {"estimate_mode", UniValueType(UniValue::VSTR)},
            },
            true, true);

        if (options.exists("changeAddress")) {
            fund.coinControl.destChange = DecodeDestination(options["changeAddress"].get_str());
            if (!IsValidDestination(fund.coinControl.destChange))
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "changeAddress is not a valid address");
        }
        if (options.exists("assetChangeAddress")) {
            fund.coinControl.assetDestChange = DecodeDestination(options["assetChangeAddress"].get_str());
            if (!IsValidDestination(fund.coinControl.assetDestChange))
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "assetChangeAddress is not a valid address");
        }
        if (options.exists("changePosition")) {
            fund.nChangePosition = options["changePosition"].get_int();
            if (fund.nChangePosition < 0)
                throw JSONRPCError(RPC_INVALID_PARAMETER, "changePosition out of bounds");
        }
        if (options.exists("includeWatching"))
            fund.coinControl.fAllowWatchOnly = options["includeWatching"].get_bool();
        if (options.exists("lockUnspents"))
            fund.fLockUnspents = options["lockUnspents"].get_bool();
        if (options.exists("feeRate")) {
            fund.coinControl.m_feerate = CFeeRate(AmountFromValue(options["feeRate"]));
            fund.coinControl.fOverrideFeeRate = true;
        }
        if (options.exists("subtractFeeFromOutputs")) {
            const UniValue& positions = options["subtractFeeFromOutputs"].get_array();
            for (unsigned int idx = 0; idx < positions.size(); idx++) {
                const int pos = positions[idx].get_int();
                if (pos < 0 || pos >= int(tx.vout.size()))
                    throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Invalid parameter, position out of range: %d", pos));
                if (!fund.setSubtractFeeFromOutputs.insert(pos).second)
                    throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Invalid parameter, duplicated position: %d", pos));
            }
        }
        if (options.exists("conf_target")) {
            if (options.exists("feeRate"))
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both conf_target and feeRate");
            fund.coinControl.m_confirm_target = ParseConfirmTarget(options["conf_target"]);
        }
        if (options.exists("estimate_mode")) {
            if (options.exists("feeRate"))
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot specify both estimate_mode and feeRate");
            if (!FeeModeFromString(options["estimate_mode"].get_str(), fund.coinControl.m_fee_mode))
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid estimate_mode parameter");
        }
    }

    LOCK2(cs_main, pwallet->cs_wallet);
    PSBTFundResult funded;
    std::string strError;
    if (!FundPSBTTransaction(pwallet, tx, GetInputs(pwallet, tx), fund, funded, strError))
        throw JSONRPCError(RPC_WALLET_ERROR, strError);

    PartiallySignedTransaction psbt = CreatePSBT(tx);
    if (base.tx) {
        // Nothing is added before its inputs. Its outputs stay in place too, unless the caller wants change there
        for (unsigned int i = 0; i < base.inputs.size(); ++i)
            psbt.inputs[i] = base.inputs[i];
        for (unsigned int i = 0; i < base.outputs.size() && psbt.tx->vout[i] == base.tx->vout[i]; ++i)
            psbt.outputs[i] = base.outputs[i];
        psbt.xpubs = base.xpubs;
        psbt.unknown.insert(base.unknown.begin(), base.unknown.end());
    }
    SetPSBTSighashTypes(psbt, request.params[0], base.inputs.size());
    FillPSBTInputsFromChain(psbt);
    RemoveInvalidPSBTSignatures(psbt);

    const bool fDerivs = request.params[4].isNull() || request.params[4].get_bool();
    bool fComplete;
    std::vector<PSBTInputStatus> statuses;
    if (!FillPSBT(pwallet, psbt, SIGHASH_ALL, false, fDerivs, false, fComplete, statuses, strError))
        throw JSONRPCError(RPC_WALLET_ERROR, strError);

    UniValue positions(UniValue::VARR);
    for (int n : funded.vAssetChangePositions)
        positions.push_back(n);
    UniValue result(UniValue::VOBJ);
    result.pushKV("psbt", EncodeBase64PSBT(psbt));
    result.pushKV("fee", ValueFromAmount(funded.nFee));
    result.pushKV("changepos", funded.nChangePosition);
    result.pushKV("assetchangepos", positions);
    return result;
}

static const CRPCCommand commands[] =
{ //  category              name                        actor (function)           argNames
  //  --------------------- ------------------------    -----------------------    ----------
    { "wallet",             "walletcreatefundedpsbt",   &walletcreatefundedpsbt,   {"inputs","outputs","locktime","options","bip32derivs"} },
    { "wallet",             "walletprocesspsbt",        &walletprocesspsbt,        {"psbt","sign","sighashtype","bip32derivs","finalize"} },
};

void RegisterPSBTWalletRPCCommands(CRPCTable& t)
{
    for (unsigned int vcidx = 0; vcidx < ARRAYLEN(commands); vcidx++)
        t.appendCommand(commands[vcidx].name, &commands[vcidx]);
}
