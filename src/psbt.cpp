// Copyright (c) 2009-2019 The Bitcoin Core developers
// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "psbt.h"

#include "hash.h"
#include "policy/policy.h"
#include "script/standard.h"
#include "tinyformat.h"
#include "utilstrencodings.h"

#include <algorithm>
#include <limits>

#include <boost/algorithm/string/split.hpp>
#include <boost/algorithm/string/classification.hpp>

// Serialized public keys
static const size_t PSBT_KEY_SIZE = 65;
static const size_t PSBT_COMPRESSED_KEY_SIZE = 33;

bool ParseHDKeypath(const std::string& strPath, std::vector<uint32_t>& path)
{
    path.clear();
    if (strPath.empty())
        return false;
    std::vector<std::string> items;
    boost::split(items, strPath, boost::is_any_of("/"));
    for (size_t i = 0; i < items.size(); ++i) {
        std::string item = items[i];
        if (i == 0 && item == "m")
            continue;
        bool hardened = false;
        if (!item.empty() && (item.back() == '\'' || item.back() == 'h')) {
            hardened = true;
            item.pop_back();
        }
        uint32_t number;
        if (item.empty() || item.find_first_not_of("0123456789") != std::string::npos || !ParseUInt32(item, &number) || number >= 0x80000000)
            return false;
        path.push_back(number | (hardened ? 0x80000000 : 0));
    }
    return true;
}

std::string WriteHDKeypath(const std::vector<uint32_t>& path)
{
    std::string result = "m";
    for (uint32_t i : path)
        result += strprintf("/%u%s", i & 0x7fffffff, (i & 0x80000000) ? "'" : "");
    return result;
}

PSBTBytes PSBTAssetsKey(uint64_t subtype)
{
    CDataStream ss(SER_NETWORK, PROTOCOL_VERSION);
    ss << PSBT_PROPRIETARY << std::string(PSBT_ASSETS_IDENTIFIER);
    WriteCompactSize(ss, subtype);
    return PSBTBytes(ss.begin(), ss.end());
}

PSBTBytes SerializeKeyOrigin(const KeyOriginInfo& origin)
{
    PSBTBytes value(origin.fingerprint, origin.fingerprint + 4);
    for (uint32_t step : origin.path) {
        const PSBTBytes bytes = PSBTToBytes(step);
        value.insert(value.end(), bytes.begin(), bytes.end());
    }
    return value;
}

KeyOriginInfo DeserializeKeyOrigin(const PSBTBytes& value)
{
    if (value.empty() || value.size() % 4)
        throw std::ios_base::failure("Invalid length for HD key path");
    KeyOriginInfo origin;
    std::copy(value.begin(), value.begin() + 4, origin.fingerprint);
    CDataStream ss(PSBTBytes(value.begin() + 4, value.end()), SER_NETWORK, PROTOCOL_VERSION);
    while (!ss.empty()) {
        uint32_t step;
        ss >> step;
        origin.path.push_back(step);
    }
    return origin;
}

static CPubKey PubKeyFromPSBTKey(const PSBTBytes& key, const std::string& what)
{
    // Make sure that the key is the size of pubkey + 1
    if (key.size() != PSBT_KEY_SIZE + 1 && key.size() != PSBT_COMPRESSED_KEY_SIZE + 1)
        throw std::ios_base::failure("Size of key was not the expected size for the type " + what);
    const CPubKey pubkey(key.begin() + 1, key.end());
    if (!pubkey.IsFullyValid())
        throw std::ios_base::failure("Invalid pubkey");
    return pubkey;
}

void DeserializeHDKeypath(const PSBTBytes& key, const PSBTBytes& value, std::map<CPubKey, KeyOriginInfo>& hd_keypaths)
{
    hd_keypaths[PubKeyFromPSBTKey(key, "BIP32 keypath")] = DeserializeKeyOrigin(value);
}

static void ReadUnknown(const PSBTBytes& key, const PSBTBytes& value, PSBTUnknownMap& unknown)
{
    unknown.emplace(key, value);
}

void PSBTInput::Read(uint8_t type, const PSBTBytes& key, const PSBTBytes& value)
{
    switch (type) {
    case PSBT_IN_NON_WITNESS_UTXO: {
        CheckPSBTKeySize(key, 1, "Non-witness utxo");
        // Always a valid network transaction, so with its witness
        CMutableTransaction mtx;
        PSBTFromBytes(value, mtx);
        non_witness_utxo = MakeTransactionRef(std::move(mtx));
        break;
    }
    case PSBT_IN_WITNESS_UTXO:
        CheckPSBTKeySize(key, 1, "Witness utxo");
        PSBTFromBytes(value, witness_utxo);
        if (!MoneyRange(witness_utxo.nValue))
            throw std::ios_base::failure("Witness utxo value out of range");
        break;
    case PSBT_IN_PARTIAL_SIG: {
        const CPubKey pubkey = PubKeyFromPSBTKey(key, "partial signature pubkey");
        // DER encoded ECDSA signature and hash type
        if (value.size() < 9 || value.size() > 73)
            throw std::ios_base::failure("Size of partial signature is wrong");
        if (!partial_sigs.emplace(pubkey.GetID(), SigPair(pubkey, value)).second)
            throw std::ios_base::failure("Duplicate Key, input partial signature for pubkey already provided");
        break;
    }
    case PSBT_IN_SIGHASH:
        CheckPSBTKeySize(key, 1, "Sighash type");
        PSBTFromBytes(value, sighash_type);
        break;
    case PSBT_IN_REDEEMSCRIPT:
        CheckPSBTKeySize(key, 1, "Input redeemScript");
        redeem_script = CScript(value.begin(), value.end());
        break;
    case PSBT_IN_WITNESSSCRIPT:
        CheckPSBTKeySize(key, 1, "Input witnessScript");
        witness_script = CScript(value.begin(), value.end());
        break;
    case PSBT_IN_BIP32_DERIVATION:
        DeserializeHDKeypath(key, value, hd_keypaths);
        break;
    case PSBT_IN_SCRIPTSIG:
        CheckPSBTKeySize(key, 1, "Final scriptSig");
        final_script_sig = CScript(value.begin(), value.end());
        break;
    case PSBT_IN_SCRIPTWITNESS:
        CheckPSBTKeySize(key, 1, "Final scriptWitness");
        PSBTFromBytes(value, final_script_witness.stack);
        break;
    case PSBT_IN_HASH160: {
        CheckPSBTKeySize(key, 1 + uint160().size(), "Hash160 preimage");
        const uint160 hash(PSBTBytes(key.begin() + 1, key.end()));
        if (Hash160(value) != hash)
            throw std::ios_base::failure("Hash160 preimage does not have the hash");
        hash160_preimages[hash] = value;
        break;
    }
    default:
        ReadUnknown(key, value, unknown);
    }
}

void PSBTOutput::Read(uint8_t type, const PSBTBytes& key, const PSBTBytes& value)
{
    switch (type) {
    case PSBT_OUT_REDEEMSCRIPT:
        CheckPSBTKeySize(key, 1, "Output redeemScript");
        redeem_script = CScript(value.begin(), value.end());
        break;
    case PSBT_OUT_WITNESSSCRIPT:
        CheckPSBTKeySize(key, 1, "Output witnessScript");
        witness_script = CScript(value.begin(), value.end());
        break;
    case PSBT_OUT_BIP32_DERIVATION:
        DeserializeHDKeypath(key, value, hd_keypaths);
        break;
    default:
        ReadUnknown(key, value, unknown);
    }
}

void PartiallySignedTransaction::Read(uint8_t type, const PSBTBytes& key, const PSBTBytes& value)
{
    switch (type) {
    case PSBT_GLOBAL_UNSIGNED_TX: {
        CheckPSBTKeySize(key, 1, "Global unsigned tx");
        CMutableTransaction mtx;
        // Non-witness, as this one never has a witness
        PSBTFromBytes(value, mtx, PROTOCOL_VERSION | SERIALIZE_TRANSACTION_NO_WITNESS);
        // Make sure that all scriptSigs and scriptWitnesses are empty
        for (const CTxIn& txin : mtx.vin) {
            if (!txin.scriptSig.empty() || !txin.scriptWitness.IsNull())
                throw std::ios_base::failure("Unsigned tx does not have empty scriptSigs and scriptWitnesses.");
        }
        tx = std::move(mtx);
        break;
    }
    case PSBT_GLOBAL_XPUB:
        CheckPSBTKeySize(key, 1 + 78, "Global xpub");
        xpubs[PSBTBytes(key.begin() + 1, key.end())] = DeserializeKeyOrigin(value);
        break;
    case PSBT_GLOBAL_VERSION: {
        CheckPSBTKeySize(key, 1, "Global version");
        uint32_t version;
        PSBTFromBytes(value, version);
        if (version > PSBT_HIGHEST_VERSION)
            throw std::ios_base::failure("Unsupported version number");
        break;
    }
    default:
        if (key == PSBTAssetsKey(PSBT_ASSETS_GLOBAL_CHAIN) && value.size() != uint256().size())
            throw std::ios_base::failure("Size of the chain field is wrong");
        ReadUnknown(key, value, unknown);
    }
}

void PartiallySignedTransaction::CheckUTXO(unsigned int index, const PSBTInput& input) const
{
    if (!input.non_witness_utxo)
        return;
    const COutPoint& prevout = tx->vin[index].prevout;
    if (input.non_witness_utxo->GetHash() != prevout.hash)
        throw std::ios_base::failure("Non-witness UTXO does not match outpoint hash");
    if (prevout.n >= input.non_witness_utxo->vout.size())
        throw std::ios_base::failure("Input specifies output index that does not exist");
    if (!input.witness_utxo.IsNull() && input.witness_utxo != input.non_witness_utxo->vout[prevout.n])
        throw std::ios_base::failure("Witness UTXO does not match the non-witness UTXO");
}

PartiallySignedTransaction::PartiallySignedTransaction(const CMutableTransaction& txIn) : tx(txIn)
{
    inputs.resize(txIn.vin.size());
    outputs.resize(txIn.vout.size());
}

/** Takes over a value that isn't there yet. False if both have one and they differ */
template <typename T>
static bool MergeValue(T& a, const T& b, bool aNull, bool bNull)
{
    if (aNull)
        a = b;
    else if (!bNull && !(a == b))
        return false;
    return true;
}

bool PSBTInput::Merge(const PSBTInput& input, std::string& error)
{
    // Both have the transaction id of the outpoint, so there is nothing to compare
    if (!non_witness_utxo)
        non_witness_utxo = input.non_witness_utxo;

    if (!MergeValue(witness_utxo, input.witness_utxo, witness_utxo.IsNull(), input.witness_utxo.IsNull())) {
        error = "different witness UTXOs";
        return false;
    }
    if (!MergeValue(redeem_script, input.redeem_script, redeem_script.empty(), input.redeem_script.empty())) {
        error = "different redeem scripts";
        return false;
    }
    if (!MergeValue(witness_script, input.witness_script, witness_script.empty(), input.witness_script.empty())) {
        error = "different witness scripts";
        return false;
    }
    if (!MergeValue(sighash_type, input.sighash_type, sighash_type == 0, input.sighash_type == 0)) {
        error = "different signature hash types";
        return false;
    }
    if (!IsFinal()) {
        final_script_sig = input.final_script_sig;
        final_script_witness = input.final_script_witness;
    }
    partial_sigs.insert(input.partial_sigs.begin(), input.partial_sigs.end());
    hd_keypaths.insert(input.hd_keypaths.begin(), input.hd_keypaths.end());
    hash160_preimages.insert(input.hash160_preimages.begin(), input.hash160_preimages.end());
    unknown.insert(input.unknown.begin(), input.unknown.end());
    return true;
}

bool PSBTOutput::Merge(const PSBTOutput& output, std::string& error)
{
    if (!MergeValue(redeem_script, output.redeem_script, redeem_script.empty(), output.redeem_script.empty())) {
        error = "different redeem scripts";
        return false;
    }
    if (!MergeValue(witness_script, output.witness_script, witness_script.empty(), output.witness_script.empty())) {
        error = "different witness scripts";
        return false;
    }
    hd_keypaths.insert(output.hd_keypaths.begin(), output.hd_keypaths.end());
    unknown.insert(output.unknown.begin(), output.unknown.end());
    return true;
}

bool PartiallySignedTransaction::Merge(const PartiallySignedTransaction& psbt, std::string& error)
{
    // Prohibited to merge two PSBTs over different transactions
    if (tx->GetHash() != psbt.tx->GetHash()) {
        error = "PSBTs do not refer to the same transaction";
        return false;
    }
    uint256 chain, chainOther;
    if (GetChain(chain) && psbt.GetChain(chainOther) && chain != chainOther) {
        error = "PSBTs are for different chains";
        return false;
    }

    for (unsigned int i = 0; i < inputs.size(); ++i) {
        std::string reason;
        if (!inputs[i].Merge(psbt.inputs[i], reason)) {
            error = strprintf("PSBTs contradict each other: input %u has %s", i, reason);
            return false;
        }
        try {
            CheckUTXO(i, inputs[i]);
        } catch (const std::ios_base::failure&) {
            error = strprintf("PSBTs contradict each other: input %u has different outputs to spend", i);
            return false;
        }
    }
    for (unsigned int i = 0; i < outputs.size(); ++i) {
        std::string reason;
        if (!outputs[i].Merge(psbt.outputs[i], reason)) {
            error = strprintf("PSBTs contradict each other: output %u has %s", i, reason);
            return false;
        }
    }
    xpubs.insert(psbt.xpubs.begin(), psbt.xpubs.end());
    unknown.insert(psbt.unknown.begin(), psbt.unknown.end());
    return true;
}

bool PartiallySignedTransaction::GetInputUTXO(CTxOut& utxo, unsigned int index) const
{
    const PSBTInput& input = inputs.at(index);
    const COutPoint& prevout = tx->vin[index].prevout;
    if (input.non_witness_utxo) {
        if (input.non_witness_utxo->GetHash() != prevout.hash || prevout.n >= input.non_witness_utxo->vout.size())
            return false;
        utxo = input.non_witness_utxo->vout[prevout.n];
        return true;
    }
    if (!input.witness_utxo.IsNull()) {
        utxo = input.witness_utxo;
        return true;
    }
    return false;
}

bool PartiallySignedTransaction::GetChain(uint256& hashGenesis) const
{
    auto it = unknown.find(PSBTAssetsKey(PSBT_ASSETS_GLOBAL_CHAIN));
    if (it == unknown.end() || it->second.size() != hashGenesis.size())
        return false;
    hashGenesis = uint256(it->second);
    return true;
}

void PartiallySignedTransaction::SetChain(const uint256& hashGenesis)
{
    unknown[PSBTAssetsKey(PSBT_ASSETS_GLOBAL_CHAIN)] = PSBTBytes(hashGenesis.begin(), hashGenesis.end());
}

std::string PSBTRoleName(PSBTRole role)
{
    switch (role) {
    case PSBTRole::CREATOR: return "creator";
    case PSBTRole::UPDATER: return "updater";
    case PSBTRole::SIGNER: return "signer";
    case PSBTRole::FINALIZER: return "finalizer";
    case PSBTRole::EXTRACTOR: return "extractor";
    }
    return "unknown";
}

static const std::map<std::string, int> mapSighashNames = {
    {"ALL", SIGHASH_ALL},
    {"ALL|ANYONECANPAY", SIGHASH_ALL | SIGHASH_ANYONECANPAY},
    {"NONE", SIGHASH_NONE},
    {"NONE|ANYONECANPAY", SIGHASH_NONE | SIGHASH_ANYONECANPAY},
    {"SINGLE", SIGHASH_SINGLE},
    {"SINGLE|ANYONECANPAY", SIGHASH_SINGLE | SIGHASH_ANYONECANPAY},
};

std::string SighashToString(int sighash)
{
    for (const auto& entry : mapSighashNames) {
        if (entry.second == sighash)
            return entry.first;
    }
    return strprintf("0x%02x", (unsigned int)sighash);
}

bool SighashFromString(const std::string& str, int& sighash)
{
    auto it = mapSighashNames.find(str);
    if (it == mapSighashNames.end())
        return false;
    sighash = it->second;
    return true;
}

void GetScriptKeys(const CScript& script, std::set<CKeyID>& ids, std::map<CKeyID, CPubKey>& pubkeys)
{
    // A key hash, asset data may follow
    if (script.size() >= 25 && script[0] == OP_DUP && script[1] == OP_HASH160 && script[2] == 20 &&
        script[23] == OP_EQUALVERIFY && script[24] == OP_CHECKSIG) {
        ids.insert(CKeyID(uint160(PSBTBytes(script.begin() + 3, script.begin() + 23))));
        return;
    }
    int version;
    PSBTBytes program;
    if (script.IsWitnessProgram(version, program)) {
        if (version == 0 && program.size() == 20)
            ids.insert(CKeyID(uint160(program)));
        return;
    }
    CScript::const_iterator pc = script.begin();
    opcodetype opcode;
    PSBTBytes data;
    while (pc < script.end() && script.GetOp(pc, opcode, data)) {
        if (data.size() != PSBT_COMPRESSED_KEY_SIZE && data.size() != PSBT_KEY_SIZE)
            continue;
        const CPubKey pubkey(data);
        if (pubkey.IsValid()) {
            ids.insert(pubkey.GetID());
            pubkeys[pubkey.GetID()] = pubkey;
        }
    }
}

void PSBTKeyStore::AddScript(const CScript& script)
{
    if (script.empty())
        return;
    mapScripts[CScriptID(script)] = script;
    AddPubKeysOfScript(script);
}

void PSBTKeyStore::AddPubKeysOfScript(const CScript& script)
{
    std::set<CKeyID> ids;
    GetScriptKeys(script, ids, mapPubKeys);
}

PSBTKeyStore::PSBTKeyStore(const CKeyStore* baseIn, const PSBTInput& input) : base(baseIn)
{
    AddScript(input.redeem_script);
    AddScript(input.witness_script);
    for (const auto& keypath : input.hd_keypaths)
        mapPubKeys[keypath.first.GetID()] = keypath.first;
    for (const auto& sig : input.partial_sigs)
        mapPubKeys[sig.first] = sig.second.first;
}

PSBTKeyStore::PSBTKeyStore(const CKeyStore* baseIn, const PSBTOutput& output) : base(baseIn)
{
    AddScript(output.redeem_script);
    AddScript(output.witness_script);
    for (const auto& keypath : output.hd_keypaths)
        mapPubKeys[keypath.first.GetID()] = keypath.first;
}

bool PSBTKeyStore::HaveKey(const CKeyID& address) const
{
    return base && base->HaveKey(address);
}

bool PSBTKeyStore::GetKey(const CKeyID& address, CKey& keyOut) const
{
    return base && base->GetKey(address, keyOut);
}

std::set<CKeyID> PSBTKeyStore::GetKeys() const
{
    return base ? base->GetKeys() : std::set<CKeyID>();
}

bool PSBTKeyStore::GetPubKey(const CKeyID& address, CPubKey& vchPubKeyOut) const
{
    auto it = mapPubKeys.find(address);
    if (it != mapPubKeys.end()) {
        vchPubKeyOut = it->second;
        return true;
    }
    return base && base->GetPubKey(address, vchPubKeyOut);
}

bool PSBTKeyStore::HaveCScript(const CScriptID& hash) const
{
    return mapScripts.count(hash) || (base && base->HaveCScript(hash));
}

bool PSBTKeyStore::GetCScript(const CScriptID& hash, CScript& redeemScriptOut) const
{
    auto it = mapScripts.find(hash);
    if (it != mapScripts.end()) {
        redeemScriptOut = it->second;
        return true;
    }
    return base && base->GetCScript(hash, redeemScriptOut);
}

/** P2SH, and on chains with assets on P2SH those too: the script hash is in bytes 2 to 21 of both */
static bool IsScriptHashScript(const CScript& script)
{
    return script.IsPayToScriptHash();
}

PSBTSpendInfo GetPSBTSpendInfo(const CScript& scriptPubKey, const CKeyStore& keystore)
{
    PSBTSpendInfo info;
    info.script = scriptPubKey;
    if (IsScriptHashScript(scriptPubKey)) {
        info.script_hash = true;
        info.script_id = CScriptID(uint160(PSBTBytes(scriptPubKey.begin() + 2, scriptPubKey.begin() + 22)));
        info.script.clear();
        if (!keystore.GetCScript(info.script_id, info.redeem_script))
            return info;
        info.script = info.redeem_script;
    }
    int version;
    PSBTBytes program;
    if (info.script.IsWitnessProgram(version, program)) {
        info.witness = true;
        if (version == 0 && program.size() == 32) {
            info.witness_script_hash = true;
            // The key store knows scripts by their Hash160, which is RIPEMD160 of the program
            uint160 hash;
            CRIPEMD160().Write(program.data(), program.size()).Finalize(hash.begin());
            info.witness_script_id = CScriptID(hash);
            info.script.clear();
            if (keystore.GetCScript(info.witness_script_id, info.witness_script))
                info.script = info.witness_script;
        }
    }
    return info;
}

namespace {

/** Uses the partial signatures of an input, and makes new ones with the keys there are */
class PSBTSignatureCreator : public BaseSignatureCreator
{
private:
    const CTransaction txConst;
    const unsigned int nIn;
    const int sighash;
    const bool fSign;
    PSBTInput& input;
    PSBTInputStatus& status;
    const TransactionSignatureChecker checker;
    const TransactionSignatureCreator creator;

    bool IsUsable(const SigPair& sig, const CScript& scriptCode, SigVersion sigversion) const
    {
        if (!CheckSignatureEncoding(sig.second, STANDARD_SCRIPT_VERIFY_FLAGS, nullptr))
            return false;
        const int type = sig.second.back();
        if (input.sighash_type && (uint32_t)type != input.sighash_type)
            return false;
        if ((type & 0x1f) == SIGHASH_SINGLE && nIn >= txConst.vout.size())
            return false;
        return checker.CheckSig(sig.second, ToByteVector(sig.first), scriptCode, sigversion);
    }

public:
    PSBTSignatureCreator(const PSBTKeyStore* keystoreIn, const CMutableTransaction& tx, unsigned int nInIn, const CAmount& amount, int sighashIn, bool fSignIn, PSBTInput& inputIn, PSBTInputStatus& statusIn) :
        BaseSignatureCreator(keystoreIn), txConst(tx), nIn(nInIn), sighash(sighashIn), fSign(fSignIn), input(inputIn), status(statusIn),
        checker(&txConst, nIn, amount), creator(keystoreIn, &txConst, nIn, amount, sighashIn) {}

    const BaseSignatureChecker& Checker() const override { return checker; }

    bool CreateSig(std::vector<unsigned char>& vchSig, const CKeyID& keyid, const CScript& scriptCode, SigVersion sigversion) const override
    {
        auto it = input.partial_sigs.find(keyid);
        if (it != input.partial_sigs.end()) {
            if (IsUsable(it->second, scriptCode, sigversion)) {
                vchSig = it->second.second;
                return true;
            }
            status.invalid_sigs.insert(keyid);
            return false;
        }

        CPubKey pubkey;
        if (!keystore->GetPubKey(keyid, pubkey)) {
            status.missing_pubkeys.insert(keyid);
            return false;
        }
        status.missing_sigs.insert(keyid);
        if (!fSign || !keystore->HaveKey(keyid))
            return false;
        if (input.sighash_type && input.sighash_type != (uint32_t)sighash) {
            status.sighash_mismatch = true;
            return false;
        }
        if ((sighash & 0x1f) == SIGHASH_SINGLE && nIn >= txConst.vout.size()) {
            status.bad_single = true;
            return false;
        }
        if (!creator.CreateSig(vchSig, keyid, scriptCode, sigversion))
            return false;
        status.missing_sigs.erase(keyid);
        status.signed_keys.insert(keyid);
        input.partial_sigs.emplace(keyid, SigPair(pubkey, vchSig));
        // The default isn't written, as signers take a missing field as ALL
        if (sighash != SIGHASH_ALL)
            input.sighash_type = sighash;
        return true;
    }
};

} // namespace

bool SignPSBTInput(const CKeyStore* keystore, PartiallySignedTransaction& psbt, unsigned int index, int sighash, bool sign, bool finalize, PSBTInputStatus& status)
{
    status = PSBTInputStatus();
    PSBTInput& input = psbt.inputs.at(index);

    CTxOut utxo;
    status.has_utxo = psbt.GetInputUTXO(utxo, index);
    if (input.IsFinal()) {
        status.complete = true;
        return true;
    }
    if (!status.has_utxo)
        return false;

    PSBTKeyStore overlay(keystore, input);
    overlay.AddPubKeysOfScript(utxo.scriptPubKey);
    const PSBTSpendInfo info = GetPSBTSpendInfo(utxo.scriptPubKey, overlay);
    if (info.script_hash && info.redeem_script.empty()) {
        status.missing_redeem_script = info.script_id;
        return false;
    }
    if (info.witness_script_hash && info.witness_script.empty()) {
        status.missing_witness_script = info.witness_script_id;
        return false;
    }
    overlay.AddPubKeysOfScript(info.script);

    // A witness signature commits to the amount, but nothing commits to asset data, and a legacy signature commits to
    // neither. What is only claimed isn't enough for those.
    if (!input.non_witness_utxo && (!info.witness || utxo.scriptPubKey.IsAssetScript() || utxo.nValue == 0)) {
        status.need_non_witness_utxo = true;
        return false;
    }

    PSBTSignatureCreator creator(&overlay, *psbt.tx, index, utxo.nValue, sighash, sign, input, status);
    SignatureData sigdata;
    status.complete = ProduceSignature(creator, utxo.scriptPubKey, sigdata);
    if (!status.complete)
        return false;
    status.missing_pubkeys.clear();
    status.missing_sigs.clear();

    if (finalize) {
        input.final_script_sig = sigdata.scriptSig;
        input.final_script_witness = sigdata.scriptWitness;
        // Everything but the UTXO and unknown fields goes
        input.partial_sigs.clear();
        input.sighash_type = 0;
        input.redeem_script.clear();
        input.witness_script.clear();
        input.hd_keypaths.clear();
        input.hash160_preimages.clear();
    }
    return true;
}

bool VerifyFinalPSBTInput(const PartiallySignedTransaction& psbt, unsigned int index)
{
    const PSBTInput& input = psbt.inputs.at(index);
    CTxOut utxo;
    if (!input.IsFinal() || !psbt.GetInputUTXO(utxo, index))
        return false;
    const CTransaction tx(*psbt.tx);
    return VerifyScript(input.final_script_sig, utxo.scriptPubKey, &input.final_script_witness, STANDARD_SCRIPT_VERIFY_FLAGS,
                        TransactionSignatureChecker(&tx, index, utxo.nValue));
}

/** Scripts and keys of an output that is spent or created */
static void UpdateScripts(const PSBTKeyStore& keystore, const CScript& scriptPubKey, CScript& redeem_script, CScript& witness_script, std::map<CKeyID, CPubKey>& pubkeys)
{
    const PSBTSpendInfo info = GetPSBTSpendInfo(scriptPubKey, keystore);
    if (!info.redeem_script.empty())
        redeem_script = info.redeem_script;
    if (!info.witness_script.empty())
        witness_script = info.witness_script;

    std::set<CKeyID> ids;
    GetScriptKeys(info.script, ids, pubkeys);
    for (const CKeyID& id : ids) {
        CPubKey pubkey;
        if (!pubkeys.count(id) && keystore.GetPubKey(id, pubkey))
            pubkeys[id] = pubkey;
    }
}

void UpdatePSBTInput(const CKeyStore& keystore, PartiallySignedTransaction& psbt, unsigned int index, std::map<CKeyID, CPubKey>& pubkeys)
{
    PSBTInput& input = psbt.inputs.at(index);
    CTxOut utxo;
    if (input.IsFinal() || !psbt.GetInputUTXO(utxo, index))
        return;
    UpdateScripts(PSBTKeyStore(&keystore, input), utxo.scriptPubKey, input.redeem_script, input.witness_script, pubkeys);
}

void UpdatePSBTOutput(const CKeyStore& keystore, PartiallySignedTransaction& psbt, unsigned int index, std::map<CKeyID, CPubKey>& pubkeys)
{
    PSBTOutput& output = psbt.outputs.at(index);
    UpdateScripts(PSBTKeyStore(&keystore, output), psbt.tx->vout.at(index).scriptPubKey, output.redeem_script, output.witness_script, pubkeys);
}

bool CheckPSBTInputSignatures(const PartiallySignedTransaction& psbt, unsigned int index, std::string& error)
{
    const PSBTInput& input = psbt.inputs.at(index);
    CTxOut utxo;
    if (!psbt.GetInputUTXO(utxo, index))
        return true; // nothing to check against
    if (input.IsFinal()) {
        if (!VerifyFinalPSBTInput(psbt, index)) {
            error = strprintf("Input %u: the final scripts do not spend the output (PSBT altered after signing, or not for this transaction)", index);
            return false;
        }
        return true;
    }
    if (!input.redeem_script.empty() && IsScriptHashScript(utxo.scriptPubKey) &&
        !std::equal(utxo.scriptPubKey.begin() + 2, utxo.scriptPubKey.begin() + 22, CScriptID(input.redeem_script).begin())) {
        error = strprintf("Input %u: the redeem script is not the one of the output", index);
        return false;
    }

    // One by one: building the whole input stops as soon as there are enough
    const PSBTSpendInfo info = GetPSBTSpendInfo(utxo.scriptPubKey, PSBTKeyStore(nullptr, input));
    if (input.partial_sigs.empty() || info.script.empty() || info.script.Find(OP_CODESEPARATOR))
        return true;
    CScript scriptCode = info.script;
    int version;
    PSBTBytes program;
    if (info.witness && scriptCode.IsWitnessProgram(version, program))
        scriptCode = GetScriptForDestination(CKeyID(uint160(program)));
    const CTransaction tx(*psbt.tx);
    const TransactionSignatureChecker checker(&tx, index, utxo.nValue);
    for (const auto& sig : input.partial_sigs) {
        const int type = sig.second.second.back();
        if (!CheckSignatureEncoding(sig.second.second, STANDARD_SCRIPT_VERIFY_FLAGS, nullptr) ||
            (input.sighash_type && (uint32_t)type != input.sighash_type) ||
            ((type & 0x1f) == SIGHASH_SINGLE && index >= tx.vout.size()) ||
            !checker.CheckSig(sig.second.second, ToByteVector(sig.second.first), scriptCode, info.witness ? SIGVERSION_WITNESS_V0 : SIGVERSION_BASE)) {
            error = strprintf("Input %u: the signature of %s is not valid (PSBT altered after signing, or not for this transaction)", index, HexStr(sig.second.first));
            return false;
        }
    }
    return true;
}

bool CheckPSBTSignatures(const PartiallySignedTransaction& psbt, std::string& error)
{
    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        if (!CheckPSBTInputSignatures(psbt, i, error))
            return false;
    }
    return true;
}

bool FinalizePSBT(PartiallySignedTransaction& psbtx)
{
    // Finalize input signatures -- in case we have partial signatures that add up to a complete
    //   signature, but have not combined them yet (e.g. because the combiner that created this
    //   PartiallySignedTransaction did not understand them), this will combine them into a final
    //   script.
    bool complete = true;
    for (unsigned int i = 0; i < psbtx.tx->vin.size(); ++i) {
        PSBTInputStatus status;
        complete &= SignPSBTInput(nullptr, psbtx, i, SIGHASH_ALL, false, true, status);
    }
    return complete;
}

bool FinalizeAndExtractPSBT(PartiallySignedTransaction& psbtx, CMutableTransaction& result)
{
    // It's not safe to extract a PSBT that isn't finalized, and there's no easy way to check
    //   whether a PSBT is finalized without finalizing it, so we just do this.
    if (!FinalizePSBT(psbtx))
        return false;

    result = *psbtx.tx;
    for (unsigned int i = 0; i < result.vin.size(); ++i) {
        result.vin[i].scriptSig = psbtx.inputs[i].final_script_sig;
        result.vin[i].scriptWitness = psbtx.inputs[i].final_script_witness;
    }
    return true;
}

bool CombinePSBTs(PartiallySignedTransaction& out, const std::vector<PartiallySignedTransaction>& psbtxs, std::string& error)
{
    out = psbtxs.at(0); // Copy the first one
    for (size_t i = 1; i < psbtxs.size(); ++i) {
        if (!out.Merge(psbtxs[i], error))
            return false;
    }
    return true;
}

bool DecodeBase64PSBT(PartiallySignedTransaction& psbt, const std::string& base64_tx, std::string& error)
{
    bool invalid = false;
    const PSBTBytes tx_data = DecodeBase64(base64_tx.c_str(), &invalid);
    if (invalid || base64_tx.find('\0') != std::string::npos) {
        error = "invalid base64";
        return false;
    }
    return DecodeRawPSBT(psbt, tx_data, error);
}

bool DecodeRawPSBT(PartiallySignedTransaction& psbt, const PSBTBytes& tx_data, std::string& error)
{
    CDataStream ss_data(tx_data, SER_NETWORK, PROTOCOL_VERSION);
    try {
        ss_data >> psbt;
        if (!ss_data.empty()) {
            error = "extra data after PSBT";
            return false;
        }
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    return true;
}

std::string EncodeBase64PSBT(const PartiallySignedTransaction& psbt)
{
    CDataStream ssTx(SER_NETWORK, PROTOCOL_VERSION);
    ssTx << psbt;
    return EncodeBase64((const unsigned char*)ssTx.data(), ssTx.size());
}
