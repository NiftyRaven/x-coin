// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "psbt.h"

#include "data/psbt_vectors.json.h"

#include "assets/assets.h"
#include "base58.h"
#include "chainparams.h"
#include "key.h"
#include "policy/policy.h"
#include "random.h"
#include "rpc/server.h"
#include "script/standard.h"
#include "test/test_raven.h"
#include "utilstrencodings.h"

#include <boost/test/unit_test.hpp>

#include <univalue.h>

namespace {

CKey NewKey()
{
    CKey key;
    key.MakeNewKey(true);
    return key;
}

/** Transaction with one output, and a transaction that spends it */
struct Spend
{
    CTransactionRef prev;
    PartiallySignedTransaction psbt;

    explicit Spend(const CScript& script, CAmount value = 0)
    {
        CMutableTransaction mtx;
        mtx.vin.resize(1);
        mtx.vin[0].prevout = COutPoint(InsecureRand256(), 0);
        mtx.vout.push_back(CTxOut(value, script));
        prev = MakeTransactionRef(mtx);

        CMutableTransaction tx;
        tx.vin.push_back(CTxIn(COutPoint(prev->GetHash(), 0)));
        tx.vout.push_back(CTxOut(value, GetScriptForDestination(NewKey().GetPubKey().GetID())));
        psbt = PartiallySignedTransaction(tx);
        psbt.inputs[0].non_witness_utxo = prev;
    }
};

PartiallySignedTransaction RoundTrip(const PartiallySignedTransaction& psbt)
{
    PartiallySignedTransaction result;
    std::string error;
    BOOST_CHECK_MESSAGE(DecodeBase64PSBT(result, EncodeBase64PSBT(psbt), error), error);
    BOOST_CHECK_EQUAL(EncodeBase64PSBT(result), EncodeBase64PSBT(psbt));
    return result;
}

CScript AssetScript(const CScript& base, const std::string& name, CAmount amount)
{
    CScript script = base;
    CAssetTransfer transfer(name, amount);
    transfer.ConstructTransaction(script);
    return script;
}

bool Sign(const CKeyStore& keystore, PartiallySignedTransaction& psbt, PSBTInputStatus& status, int sighash = SIGHASH_ALL, bool finalize = true)
{
    return SignPSBTInput(&keystore, psbt, 0, sighash, true, finalize, status);
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(psbt_tests, TestingSetup)

BOOST_AUTO_TEST_CASE(keypath_strings)
{
    std::vector<uint32_t> path;
    BOOST_CHECK(ParseHDKeypath("m/44'/175'/0'/1/7", path));
    BOOST_CHECK((path == std::vector<uint32_t>{0x8000002c, 0x800000af, 0x80000000, 1, 7}));
    BOOST_CHECK_EQUAL(WriteHDKeypath(path), "m/44'/175'/0'/1/7");
    BOOST_CHECK(ParseHDKeypath("44h/0", path));
    BOOST_CHECK_EQUAL(WriteHDKeypath(path), "m/44'/0");
    BOOST_CHECK(ParseHDKeypath("m", path) && path.empty());
    for (const char* bad : {"", "s", "m/", "/1", "1//2", "m/-1", "m/2147483648", "m/99999999999", "m/1''", "m/0x1", "m/ 1", "1/m"})
        BOOST_CHECK_MESSAGE(!ParseHDKeypath(bad, path), bad);
}

BOOST_AUTO_TEST_CASE(assets_fields)
{
    // fc || 06 "ASSETS" || 00
    BOOST_CHECK_EQUAL(HexStr(PSBTAssetsKey(PSBT_ASSETS_GLOBAL_CHAIN)), "fc0641535345545300");

    PartiallySignedTransaction psbt((CMutableTransaction()));
    uint256 chain;
    BOOST_CHECK(!psbt.GetChain(chain));
    const uint256 genesis = GetParams().GenesisBlock().GetHash();
    psbt.SetChain(genesis);
    psbt.unknown[ParseHex("fc0358595a01")] = ParseHex("0102");
    const PartiallySignedTransaction read = RoundTrip(psbt);
    BOOST_CHECK(read.GetChain(chain) && chain == genesis);
    // Bytes of the block header, not the printed order
    BOOST_CHECK_EQUAL(HexStr(read.unknown.at(PSBTAssetsKey(0))), HexStr(genesis.begin(), genesis.end()));
    BOOST_CHECK_EQUAL(HexStr(read.unknown.at(ParseHex("fc0358595a01"))), "0102");

    PartiallySignedTransaction other((CMutableTransaction()));
    other.SetChain(uint256S("11"));
    std::string error;
    BOOST_CHECK(!psbt.Merge(other, error));
    BOOST_CHECK_EQUAL(error, "PSBTs are for different chains");
}

BOOST_AUTO_TEST_CASE(sign_key_hash_asset)
{
    const CKey key = NewKey(), stranger = NewKey();
    CBasicKeyStore keystore, strangers;
    keystore.AddKey(key);
    strangers.AddKey(stranger);
    const CScript base = GetScriptForDestination(key.GetPubKey().GetID());

    for (const char* name : {"GOLD", "GOLD!", "$GOLD", "GOLD#1", "#TAG"}) {
        Spend spend(AssetScript(base, name, COIN));
        PSBTInputStatus status;
        PartiallySignedTransaction psbt = spend.psbt;
        BOOST_CHECK(!Sign(strangers, psbt, status));
        BOOST_CHECK(psbt.inputs[0].partial_sigs.empty());
        BOOST_CHECK(status.missing_pubkeys.count(key.GetPubKey().GetID()));

        BOOST_CHECK(Sign(keystore, psbt, status, SIGHASH_ALL, false));
        BOOST_CHECK_EQUAL(psbt.inputs[0].partial_sigs.size(), 1U);
        BOOST_CHECK_EQUAL(status.signed_keys.size(), 1U);
        BOOST_CHECK_EQUAL(psbt.inputs[0].sighash_type, 0U); // ALL isn't written
        std::string error;
        BOOST_CHECK(CheckPSBTSignatures(psbt, error));
        psbt = RoundTrip(psbt);

        CMutableTransaction result;
        PartiallySignedTransaction final = psbt;
        BOOST_CHECK(FinalizeAndExtractPSBT(final, result));
        BOOST_CHECK(VerifyFinalPSBTInput(final, 0));
        const CTransaction tx(result);
        BOOST_CHECK(VerifyScript(tx.vin[0].scriptSig, spend.prev->vout[0].scriptPubKey, nullptr, STANDARD_SCRIPT_VERIFY_FLAGS, TransactionSignatureChecker(&tx, 0, 0)));
        BOOST_CHECK(final.inputs[0].partial_sigs.empty() && final.inputs[0].non_witness_utxo);
        RoundTrip(final);

        // The signature commits to the asset data of the output that is spent ...
        PartiallySignedTransaction altered = psbt;
        CMutableTransaction prev(*spend.prev);
        prev.vout[0].scriptPubKey = AssetScript(base, name, 2 * COIN);
        altered.inputs[0].non_witness_utxo = MakeTransactionRef(prev);
        altered.tx->vin[0].prevout.hash = altered.inputs[0].non_witness_utxo->GetHash();
        BOOST_CHECK(!CheckPSBTSignatures(altered, error));
        // ... and to the outputs
        altered = psbt;
        altered.tx->vout[0].nValue += 1;
        BOOST_CHECK(!CheckPSBTSignatures(altered, error));
        BOOST_CHECK(!Sign(keystore, altered, status));
        BOOST_CHECK_EQUAL(status.invalid_sigs.size(), 1U);
        altered = final;
        altered.tx->vout[0].nValue += 1;
        BOOST_CHECK(!CheckPSBTSignatures(altered, error));
    }
}

BOOST_AUTO_TEST_CASE(claimed_outputs)
{
    const CKey key = NewKey();
    CBasicKeyStore keystore;
    keystore.AddKey(key);
    const CScript p2pkh = GetScriptForDestination(key.GetPubKey().GetID());
    const CScript p2wpkh = CScript() << OP_0 << ToByteVector(key.GetPubKey().GetID());
    PSBTInputStatus status;

    // Legacy: nothing but the transaction will do
    Spend legacy(p2pkh, COIN);
    legacy.psbt.inputs[0].non_witness_utxo = nullptr;
    BOOST_CHECK(!Sign(keystore, legacy.psbt, status) && !status.has_utxo);
    legacy.psbt.inputs[0].witness_utxo = legacy.prev->vout[0];
    BOOST_CHECK(!Sign(keystore, legacy.psbt, status) && status.need_non_witness_utxo);
    BOOST_CHECK(legacy.psbt.inputs[0].partial_sigs.empty());

    // Witness: the amount is signed
    Spend witness(p2wpkh, COIN);
    witness.psbt.inputs[0].non_witness_utxo = nullptr;
    witness.psbt.inputs[0].witness_utxo = witness.prev->vout[0];
    BOOST_CHECK(Sign(keystore, witness.psbt, status));
    BOOST_CHECK(VerifyFinalPSBTInput(witness.psbt, 0));
    RoundTrip(witness.psbt);

    // An output of an asset carries no coins, and no signature of a witness commits to its data
    Spend asset(AssetScript(p2pkh, "GOLD", COIN));
    asset.psbt.inputs[0].non_witness_utxo = nullptr;
    asset.psbt.inputs[0].witness_utxo = CTxOut(0, p2wpkh);
    BOOST_CHECK(!Sign(keystore, asset.psbt, status) && status.need_non_witness_utxo);

    // Wrong transactions
    Spend wrong(p2pkh, COIN), other(p2pkh, COIN);
    wrong.psbt.inputs[0].non_witness_utxo = other.prev;
    CTxOut utxo;
    BOOST_CHECK(!wrong.psbt.GetInputUTXO(utxo, 0));
    BOOST_CHECK(!Sign(keystore, wrong.psbt, status));
    PartiallySignedTransaction read;
    std::string error;
    BOOST_CHECK(!DecodeBase64PSBT(read, EncodeBase64PSBT(wrong.psbt), error));
    Spend both(p2pkh, COIN);
    both.psbt.inputs[0].witness_utxo = CTxOut(2 * COIN, p2pkh);
    BOOST_CHECK(!DecodeBase64PSBT(read, EncodeBase64PSBT(both.psbt), error));
    BOOST_CHECK(error.find("does not match the non-witness UTXO") != std::string::npos);
    Spend index(p2pkh, COIN);
    index.psbt.tx->vin[0].prevout.n = 7;
    BOOST_CHECK(!DecodeBase64PSBT(read, EncodeBase64PSBT(index.psbt), error));
}

BOOST_AUTO_TEST_CASE(multisig_any_order)
{
    std::vector<CKey> keys;
    std::vector<CPubKey> pubkeys;
    for (int i = 0; i < 3; ++i) {
        keys.push_back(NewKey());
        pubkeys.push_back(keys.back().GetPubKey());
    }
    const CScript multisig = GetScriptForMultisig(2, pubkeys);
    const CScript witnessProgram = GetScriptForWitness(multisig);

    for (int kind = 0; kind < 3; ++kind) {
        // P2SH, P2WSH, P2SH-P2WSH
        const CScript redeem = kind == 0 ? multisig : witnessProgram;
        const CScript script = kind == 1 ? witnessProgram : GetScriptForDestination(CScriptID(redeem));
        Spend spend(script, COIN);
        PSBTInputStatus status;
        CBasicKeyStore first;
        first.AddKey(keys[0]);
        PartiallySignedTransaction missing = spend.psbt;
        BOOST_CHECK(!Sign(first, missing, status));
        BOOST_CHECK(!status.missing_redeem_script.IsNull() || !status.missing_witness_script.IsNull());

        // An updater that has the scripts
        CBasicKeyStore scripts;
        scripts.AddCScript(multisig);
        scripts.AddCScript(witnessProgram);
        std::map<CKeyID, CPubKey> found;
        UpdatePSBTInput(scripts, spend.psbt, 0, found);
        BOOST_CHECK_EQUAL(found.size(), 3U);
        BOOST_CHECK_EQUAL(spend.psbt.inputs[0].redeem_script.empty(), kind == 1);
        BOOST_CHECK_EQUAL(spend.psbt.inputs[0].witness_script.empty(), kind == 0);

        std::vector<PartiallySignedTransaction> parts;
        for (int i = 0; i < 3; ++i) {
            CBasicKeyStore keystore;
            keystore.AddKey(keys[i]);
            PartiallySignedTransaction part = spend.psbt;
            BOOST_CHECK(!Sign(keystore, part, status));
            BOOST_CHECK_EQUAL(part.inputs[0].partial_sigs.size(), 1U);
            parts.push_back(RoundTrip(part));
        }
        for (const std::vector<int>& order : std::vector<std::vector<int>>{{0, 1}, {1, 0}, {2, 0}, {1, 2}, {2, 1, 0}, {0, 0, 2}}) {
            std::vector<PartiallySignedTransaction> chosen;
            for (int i : order)
                chosen.push_back(parts[i]);
            PartiallySignedTransaction combined;
            std::string error;
            BOOST_CHECK(CombinePSBTs(combined, chosen, error));
            BOOST_CHECK(CheckPSBTSignatures(combined, error));
            CMutableTransaction result;
            BOOST_CHECK(FinalizeAndExtractPSBT(combined, result));
            BOOST_CHECK(VerifyFinalPSBTInput(combined, 0));
        }
        std::string error;
        PartiallySignedTransaction combined;
        BOOST_CHECK(CombinePSBTs(combined, {parts[0], parts[0]}, error));
        BOOST_CHECK(!FinalizePSBT(combined));

        // A signature under the key of somebody else
        PartiallySignedTransaction swapped = parts[0];
        swapped.inputs[0].partial_sigs.clear();
        swapped.inputs[0].partial_sigs.emplace(pubkeys[1].GetID(), SigPair(pubkeys[1], parts[0].inputs[0].partial_sigs.begin()->second.second));
        BOOST_CHECK(!CheckPSBTSignatures(swapped, error));
        BOOST_CHECK(CombinePSBTs(combined, {swapped, parts[2]}, error));
        BOOST_CHECK(!CheckPSBTSignatures(combined, error));
        BOOST_CHECK(!FinalizePSBT(combined));

        // Contradictions
        PartiallySignedTransaction other = parts[1];
        other.inputs[0].sighash_type = SIGHASH_NONE;
        PartiallySignedTransaction one = parts[0];
        one.inputs[0].sighash_type = SIGHASH_ALL;
        BOOST_CHECK(!one.Merge(other, error));
        BOOST_CHECK(error.find("hash types") != std::string::npos);
    }
}

BOOST_AUTO_TEST_CASE(hash_types)
{
    const CKey key = NewKey();
    CBasicKeyStore keystore;
    keystore.AddKey(key);
    const CScript script = AssetScript(GetScriptForDestination(key.GetPubKey().GetID()), "GOLD", COIN);
    PSBTInputStatus status;
    std::string error;

    // Only the type that the caller names, if the PSBT asks for one
    Spend spend(script);
    spend.psbt.inputs[0].sighash_type = SIGHASH_SINGLE | SIGHASH_ANYONECANPAY;
    BOOST_CHECK(!Sign(keystore, spend.psbt, status));
    BOOST_CHECK(status.sighash_mismatch && spend.psbt.inputs[0].partial_sigs.empty());
    BOOST_CHECK(Sign(keystore, spend.psbt, status, SIGHASH_SINGLE | SIGHASH_ANYONECANPAY, false));

    // The offer stays valid when inputs and outputs are added, not when its own output changes
    PartiallySignedTransaction taken = spend.psbt;
    taken.tx->vin.push_back(CTxIn(COutPoint(InsecureRand256(), 1)));
    taken.inputs.push_back(PSBTInput());
    taken.tx->vout.push_back(CTxOut(0, script));
    taken.outputs.push_back(PSBTOutput());
    BOOST_CHECK(CheckPSBTSignatures(taken, error));
    taken.tx->vout[0].nValue += 1;
    BOOST_CHECK(!CheckPSBTSignatures(taken, error));
    taken = spend.psbt;
    taken.tx->nLockTime = 5;
    BOOST_CHECK(!CheckPSBTSignatures(taken, error));

    // SINGLE without an output
    Spend lone(script);
    lone.psbt.tx->vout.clear();
    lone.psbt.outputs.clear();
    BOOST_CHECK(!Sign(keystore, lone.psbt, status, SIGHASH_SINGLE));
    BOOST_CHECK(status.bad_single && lone.psbt.inputs[0].partial_sigs.empty());
    // nor is one accepted that somebody else made
    const CTransaction tx(*lone.psbt.tx);
    std::vector<unsigned char> sig;
    BOOST_CHECK(TransactionSignatureCreator(&keystore, &tx, 0, 0, SIGHASH_SINGLE).CreateSig(sig, key.GetPubKey().GetID(), script, SIGVERSION_BASE));
    lone.psbt.inputs[0].partial_sigs.emplace(key.GetPubKey().GetID(), SigPair(key.GetPubKey(), sig));
    BOOST_CHECK(!CheckPSBTSignatures(lone.psbt, error));
    BOOST_CHECK(!FinalizePSBT(lone.psbt));

    int sighash = 0;
    for (const char* name : {"ALL", "NONE", "SINGLE", "ALL|ANYONECANPAY", "NONE|ANYONECANPAY", "SINGLE|ANYONECANPAY"}) {
        BOOST_CHECK(SighashFromString(name, sighash));
        BOOST_CHECK_EQUAL(SighashToString(sighash), name);
    }
    BOOST_CHECK(!SighashFromString("all", sighash));
    BOOST_CHECK_EQUAL(SighashToString(0x41), "0x41");
}

BOOST_AUTO_TEST_CASE(key_expressions)
{
    CExtKey master;
    const std::vector<unsigned char> seed = ParseHex("000102030405060708090a0b0c0d0e0f");
    master.SetSeed(seed.data(), seed.size());
    CExtKey account, chain, child;
    BOOST_CHECK(master.Derive(account, 0x80000000 | 44));
    BOOST_CHECK(account.Derive(chain, 1));
    BOOST_CHECK(chain.Derive(child, 37));

    CMutableTransaction tx;
    tx.vout.push_back(CTxOut(COIN, GetScriptForDestination(child.key.GetPubKey().GetID())));
    tx.vout.push_back(CTxOut(0, AssetScript(GetScriptForDestination(child.key.GetPubKey().GetID()), "GOLD", COIN)));
    const std::string psbt = EncodeBase64PSBT(PartiallySignedTransaction(tx));
    const std::string xpub = CRavenExtPubKey(account.Neuter()).ToString();

    const auto update = [&psbt](const std::string& key) {
        JSONRPCRequest request;
        request.strMethod = "utxoupdatepsbt";
        request.params = UniValue(UniValue::VARR);
        request.params.push_back(psbt);
        UniValue keys(UniValue::VARR), value(UniValue::VOBJ);
        BOOST_CHECK(value.read(key));
        keys.push_back(value);
        request.params.push_back(keys);
        PartiallySignedTransaction result;
        std::string error;
        BOOST_CHECK(DecodeBase64PSBT(result, tableRPC["utxoupdatepsbt"]->actor(request).get_str(), error));
        return result;
    };

    PartiallySignedTransaction result = update("\"[3442193e/44']" + xpub + "/1/*\"");
    for (const PSBTOutput& output : result.outputs) {
        BOOST_CHECK_EQUAL(output.hd_keypaths.size(), 1U);
        BOOST_CHECK(output.hd_keypaths.begin()->first == child.key.GetPubKey());
        BOOST_CHECK_EQUAL(HexStr(output.hd_keypaths.begin()->second.fingerprint, output.hd_keypaths.begin()->second.fingerprint + 4), "3442193e");
        BOOST_CHECK_EQUAL(WriteHDKeypath(output.hd_keypaths.begin()->second.path), "m/44'/1/37");
    }
    BOOST_CHECK_EQUAL(update("\"" + xpub + "/1/37\"").outputs[0].hd_keypaths.size(), 1U);
    BOOST_CHECK_EQUAL(update("{\"key\":\"" + xpub + "/1/*\",\"range\":36}").outputs[0].hd_keypaths.size(), 0U);
    BOOST_CHECK_EQUAL(update("{\"key\":\"" + xpub + "/1/*\",\"range\":[37,37]}").outputs[0].hd_keypaths.size(), 1U);
    BOOST_CHECK_EQUAL(update("\"" + xpub + "/0/*\"").outputs[0].hd_keypaths.size(), 0U);
    for (const std::string bad : {"\"" + xpub + "/1'/*\"", "\"" + xpub + "/*/1\"", "\"" + xpub + "/\"", "{\"key\":\"" + xpub + "\",\"range\":[5,4]}", "{\"key\":\"" + xpub + "\",\"range\":-1}", std::string("5"), std::string("{}")}) {
        bool thrown = false;
        try {
            update(bad);
        } catch (const UniValue&) {
            thrown = true;
        } catch (const std::exception&) {
            thrown = true;
        }
        BOOST_CHECK_MESSAGE(thrown, bad);
    }
}

/** BIP174 vectors. Signatures are deterministic (RFC 6979); Bitcoin Core then searches for a small R, this wallet does not */
BOOST_AUTO_TEST_CASE(bip174_vectors)
{
    UniValue vectors(UniValue::VOBJ);
    BOOST_CHECK(vectors.read(std::string(json_tests::psbt_vectors, json_tests::psbt_vectors + sizeof(json_tests::psbt_vectors))));
    std::string error;

    const UniValue& invalid = find_value(vectors, "invalid");
    for (unsigned int i = 0; i < invalid.size(); ++i) {
        PartiallySignedTransaction psbt;
        BOOST_CHECK_MESSAGE(!DecodeBase64PSBT(psbt, invalid[i].get_str(), error), i);
    }
    const UniValue& valid = find_value(vectors, "valid");
    for (unsigned int i = 0; i < valid.size(); ++i) {
        PartiallySignedTransaction psbt;
        BOOST_CHECK_MESSAGE(DecodeBase64PSBT(psbt, valid[i].get_str(), error), error);
        BOOST_CHECK_EQUAL(EncodeBase64PSBT(psbt), valid[i].get_str());
    }

    const UniValue& signer = find_value(vectors, "signer");
    BOOST_CHECK(signer.size() > 0);
    for (unsigned int n = 0; n < signer.size(); ++n) {
        CBasicKeyStore keystore;
        const UniValue& privkeys = find_value(signer[n], "privkeys");
        for (unsigned int i = 0; i < privkeys.size(); ++i) {
            // Keys of a test network: version byte, key, 01, checksum
            std::vector<unsigned char> data;
            BOOST_CHECK(DecodeBase58(privkeys[i].get_str().c_str(), data) && data.size() == 38);
            CKey key;
            key.Set(data.begin() + 1, data.begin() + 33, true);
            BOOST_CHECK(keystore.AddKey(key));
        }
        PartiallySignedTransaction psbt;
        BOOST_CHECK(DecodeBase64PSBT(psbt, find_value(signer[n], "psbt").get_str(), error));
        for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
            PSBTInputStatus status;
            SignPSBTInput(&keystore, psbt, i, SIGHASH_ALL, true, false, status);
        }
        const std::string strResult = find_value(signer[n], "result").get_str();
        if (strResult == find_value(signer[n], "psbt").get_str()) {
            // Scripts that don't fit their hash: nothing is signed
            BOOST_CHECK_EQUAL(EncodeBase64PSBT(psbt), strResult);
            continue;
        }
        PartiallySignedTransaction want;
        BOOST_CHECK(DecodeBase64PSBT(want, strResult, error));
        BOOST_CHECK(CheckPSBTSignatures(psbt, error));
        BOOST_CHECK(CheckPSBTSignatures(want, error));
        // Byte for byte, except where Bitcoin Core searched for a small R (its signature is 71 bytes, ours 72) and this
        // signer does not
        for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
            BOOST_CHECK_EQUAL(psbt.inputs[i].partial_sigs.size(), want.inputs[i].partial_sigs.size());
            for (const auto& sig : want.inputs[i].partial_sigs) {
                const PSBTBytes& ours = psbt.inputs[i].partial_sigs.at(sig.first).second;
                const PSBTBytes& theirs = sig.second.second;
                BOOST_CHECK(ours == theirs || (theirs[3] == 0x20 && ours[3] == 0x21));
                if (ours != theirs)
                    psbt.inputs[i].partial_sigs[sig.first] = sig.second;
            }
        }
        BOOST_CHECK_EQUAL(EncodeBase64PSBT(psbt), strResult);
    }
}

/** What a reader must survive: any bytes. What it accepts, it must write again and read to the same */
static void Survive(const PSBTBytes& data)
{
    PartiallySignedTransaction psbt;
    std::string error;
    if (!DecodeRawPSBT(psbt, data, error))
        return;
    const std::string text = EncodeBase64PSBT(psbt);
    PartiallySignedTransaction again;
    BOOST_CHECK_MESSAGE(DecodeBase64PSBT(again, text, error), error);
    BOOST_CHECK_EQUAL(EncodeBase64PSBT(again), text);
    CheckPSBTSignatures(psbt, error);
    for (unsigned int i = 0; i < psbt.inputs.size(); ++i) {
        PSBTInputStatus status;
        SignPSBTInput(nullptr, again, i, SIGHASH_ALL, true, true, status);
    }
    PartiallySignedTransaction merged = psbt;
    merged.Merge(again, error);
}

BOOST_AUTO_TEST_CASE(malformed)
{
    std::vector<CPubKey> pubkeys;
    std::vector<CKey> keys;
    for (int i = 0; i < 2; ++i) {
        keys.push_back(NewKey());
        pubkeys.push_back(keys[i].GetPubKey());
    }
    CBasicKeyStore keystore;
    keystore.AddKey(keys[0]);
    const CScript multisig = GetScriptForMultisig(2, pubkeys);
    keystore.AddCScript(multisig);

    std::vector<PSBTBytes> seeds;
    for (const CScript& script : {GetScriptForDestination(CScriptID(multisig)), AssetScript(GetScriptForDestination(pubkeys[0].GetID()), "GOLD", COIN), CScript() << OP_0 << ToByteVector(pubkeys[0].GetID())}) {
        Spend spend(script, script.IsAssetScript() ? 0 : COIN);
        spend.psbt.SetChain(GetParams().GenesisBlock().GetHash());
        spend.psbt.inputs[0].hd_keypaths[pubkeys[0]].path = {1, 2};
        spend.psbt.inputs[0].hash160_preimages[Hash160(PSBTBytes(3, 1))] = PSBTBytes(3, 1);
        spend.psbt.xpubs[PSBTBytes(78, 4)].path = {0x80000000};
        std::map<CKeyID, CPubKey> found;
        UpdatePSBTInput(keystore, spend.psbt, 0, found);
        for (int step = 0; step < 3; ++step) {
            CDataStream ss(SER_NETWORK, PROTOCOL_VERSION);
            ss << spend.psbt;
            seeds.push_back(PSBTBytes(ss.begin(), ss.end()));
            Survive(seeds.back());
            PSBTInputStatus status;
            Sign(keystore, spend.psbt, status, SIGHASH_ALL, step == 1);
        }
    }

    SeedInsecureRand(true);
    for (const PSBTBytes& seed : seeds) {
        for (size_t n = 0; n < seed.size(); ++n)
            Survive(PSBTBytes(seed.begin(), seed.begin() + n));
        for (int n = 0; n < 1500; ++n) {
            PSBTBytes data = seed;
            for (int changes = 1 + InsecureRandRange(4); changes > 0; --changes) {
                const size_t at = InsecureRandRange(data.size());
                switch (InsecureRandRange(4)) {
                case 0: data[at] = InsecureRandBits(8); break;
                case 1: data.insert(data.begin() + at, InsecureRandBits(8)); break;
                case 2: data.erase(data.begin() + at); break;
                case 3: { // lengths that lie
                    static const PSBTBytes big[] = {{0xfd, 0xff, 0xff}, {0xfe, 0xff, 0xff, 0xff, 0x01}, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}};
                    const PSBTBytes& value = big[InsecureRandRange(3)];
                    data.insert(data.begin() + at, value.begin(), value.end());
                    break;
                }
                }
                if (data.empty())
                    break;
            }
            Survive(data);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()
