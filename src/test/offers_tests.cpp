// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "offers.h"

#include "data/htlc_vectors.json.h"

#include "assets/assets.h"
#include "base58.h"
#include "chainparams.h"
#include "core_io.h"
#include "hash.h"
#include "key.h"
#include "keystore.h"
#include "policy/policy.h"
#include "script/interpreter.h"
#include "script/sign.h"
#include "script/standard.h"
#include "test/test_raven.h"
#include "validation.h"
#include "utilstrencodings.h"

#include <set>

#include <univalue.h>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(offers_tests, TestingSetup)

//! This chain's keys in htlc_vectors.json
static const char* const HTLC_VECTORS_MAIN = "xfer-main";
static const char* const HTLC_VECTORS_MARKER = "rvn";

static CKey KeyFromByte(unsigned char b)
{
    CKey key;
    std::vector<unsigned char> secret(32, 0);
    secret[31] = b;
    key.Set(secret.begin(), secret.end(), true);
    return key;
}

static std::string Hex(const std::vector<unsigned char>& v)
{
    return HexStr(v.begin(), v.end());
}

BOOST_AUTO_TEST_CASE(envelope_bytes)
{
    OfferEnvelope env;
    env.flags = OfferEnvelope::FLAG_EXPIRY | OfferEnvelope::FLAG_LADDER;
    env.expiry_height = 1000;
    env.created_height = 900;
    env.rung_index = 2;
    env.rung_count = 5;
    BOOST_CHECK_EQUAL(Hex(env.Body()), "0103e803000084030000" "0205");

    env.signature.assign(65, 0x1b);
    const std::vector<unsigned char> bytes = env.Serialize();
    BOOST_CHECK_EQUAL(bytes.size(), OFFER_ENVELOPE_SIZE);
    OfferEnvelope back;
    std::string error;
    BOOST_CHECK(back.Parse(bytes, error));
    BOOST_CHECK(back.Serialize() == bytes);
    BOOST_CHECK_EQUAL(back.expiry_height, 1000U);
    BOOST_CHECK_EQUAL(back.rung_count, 5);

    // Every malformed form is refused
    std::vector<unsigned char> bad = bytes;
    bad[0] = 2;
    BOOST_CHECK(!back.Parse(bad, error));
    BOOST_CHECK(error.find("version") != std::string::npos);
    bad = bytes;
    bad.push_back(0);
    BOOST_CHECK(!back.Parse(bad, error));
    bad = bytes;
    bad.pop_back();
    BOOST_CHECK(!back.Parse(bad, error));
    BOOST_CHECK(!back.Parse({}, error));
    bad = bytes;
    bad[1] = 0x07; // unknown flag
    BOOST_CHECK(!back.Parse(bad, error));
    bad = bytes;
    bad[1] = OfferEnvelope::FLAG_LADDER; // expiry height without the flag
    BOOST_CHECK(!back.Parse(bad, error));
    bad = bytes;
    bad[2] = bad[3] = 0; // expiry flag with height 0
    BOOST_CHECK(!back.Parse(bad, error));
    bad = bytes;
    bad[10] = 5; // index == count
    BOOST_CHECK(!back.Parse(bad, error));
    bad = bytes;
    bad[11] = 101; // too many rungs
    BOOST_CHECK(!back.Parse(bad, error));
    bad = bytes;
    bad[1] = OfferEnvelope::FLAG_EXPIRY; // not a rung, but index 2 count 5
    BOOST_CHECK(!back.Parse(bad, error));
    bad = bytes;
    bad[1] = OfferEnvelope::FLAG_EXPIRY;
    bad[10] = 0;
    bad[11] = 1;
    BOOST_CHECK(back.Parse(bad, error));
}

BOOST_AUTO_TEST_CASE(envelope_signature)
{
    const uint256 genesis = uint256S("00000000000000000000000000000000000000000000000000000000000000aa");
    const COutPoint prevout(uint256S("1111111111111111111111111111111111111111111111111111111111111111"), 3);
    OfferEnvelope env;
    env.flags = OfferEnvelope::FLAG_EXPIRY;
    env.expiry_height = 500;
    env.created_height = 400;

    // The hash, assembled by hand
    std::vector<unsigned char> msg;
    const std::string magic = "Asset offer envelope:\n";
    msg.push_back((unsigned char)magic.size());
    msg.insert(msg.end(), magic.begin(), magic.end());
    msg.insert(msg.end(), genesis.begin(), genesis.end());
    msg.insert(msg.end(), prevout.hash.begin(), prevout.hash.end());
    msg.insert(msg.end(), {3, 0, 0, 0});
    const std::vector<unsigned char> body = env.Body();
    msg.insert(msg.end(), body.begin(), body.end());
    uint256 expected;
    CHash256().Write(msg.data(), msg.size()).Finalize(expected.begin());
    BOOST_CHECK(OfferEnvelopeHash(genesis, prevout, body) == expected);

    const CKey key = KeyFromByte(7);
    BOOST_CHECK(SignOfferEnvelope(key, genesis, prevout, env));
    BOOST_CHECK(VerifyOfferEnvelope(env, genesis, prevout, key.GetPubKey()));
    BOOST_CHECK(!VerifyOfferEnvelope(env, genesis, prevout, KeyFromByte(8).GetPubKey()));
    BOOST_CHECK(!VerifyOfferEnvelope(env, uint256S("ab"), prevout, key.GetPubKey()));
    BOOST_CHECK(!VerifyOfferEnvelope(env, genesis, COutPoint(prevout.hash, 4), key.GetPubKey()));
    OfferEnvelope altered = env;
    altered.expiry_height = 501;
    BOOST_CHECK(!VerifyOfferEnvelope(altered, genesis, prevout, key.GetPubKey()));
    // Not a message signature: the signmessage hash differs
    CHashWriter ss(SER_GETHASH, 0);
    ss << strMessageMagic << std::string("x");
    BOOST_CHECK(ss.GetHash() != OfferEnvelopeHash(genesis, prevout, body));
}

BOOST_AUTO_TEST_CASE(htlc_scripts)
{
    const CKey recipient = KeyFromByte(1), refund = KeyFromByte(2);
    BOOST_CHECK_EQUAL(HexStr(recipient.GetPubKey()), "0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798");
    BOOST_CHECK_EQUAL(HexStr(refund.GetPubKey()), "02c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5");
    const std::vector<unsigned char> secret(32, 0x42);
    HTLCContract c;
    c.hash = HTLCHashSecret(secret);
    c.recipient = recipient.GetPubKey();
    c.refund = refund.GetPubKey();
    c.locktime = 1000;
    const std::string H = HexStr(c.hash.begin(), c.hash.end());
    const std::string R = HexStr(c.recipient), F = HexStr(c.refund);

    // EvrLight (seller.js generateHtlc): OP_SIZE 32 OP_EQUALVERIFY OP_SHA256 H OP_EQUAL OP_IF R OP_ELSE lock CLTV DROP F OP_ENDIF OP_CHECKSIG
    c.tmpl = HTLCTemplate::EVRLIGHT;
    CScript s = c.Script();
    BOOST_CHECK_EQUAL(HexStr(s.begin(), s.end()), "82012088a820" + H + "876321" + R + "6702e803b17521" + F + "68ac");
    // Sisyphus wallet (htlc/script.go)
    c.tmpl = HTLCTemplate::SISYPHUS;
    s = c.Script();
    BOOST_CHECK_EQUAL(HexStr(s.begin(), s.end()), "6382012088a820" + H + "8821" + R + "6702e803b17521" + F + "68ac");

    // Time locks and small heights are encoded minimally
    c.locktime = 1700000000;
    s = c.Script();
    BOOST_CHECK(HexStr(s.begin(), s.end()).find("670400f15365b175") != std::string::npos);
    BOOST_CHECK(c.IsTimeLock());
    c.locktime = 16;
    s = c.Script();
    BOOST_CHECK(HexStr(s.begin(), s.end()).find("6760b175") != std::string::npos);
    c.locktime = 0x80;
    s = c.Script();
    BOOST_CHECK(HexStr(s.begin(), s.end()).find("67028000b175") != std::string::npos);

    // Parse gives back what was built, for both templates
    for (HTLCTemplate t : {HTLCTemplate::EVRLIGHT, HTLCTemplate::SISYPHUS}) {
        for (int64_t lock : {1LL, 16LL, 17LL, 1000LL, 499999999LL, 500000000LL, 4294967295LL}) {
            c.tmpl = t;
            c.locktime = lock;
            HTLCContract back;
            std::string error;
            BOOST_CHECK_MESSAGE(back.Parse(c.Script(), error), error);
            BOOST_CHECK(back.tmpl == t && back.locktime == lock && back.hash == c.hash && back.recipient == c.recipient && back.refund == c.refund);
        }
    }

    // Variants are refused
    c.tmpl = HTLCTemplate::EVRLIGHT;
    c.locktime = 1000;
    std::string error;
    HTLCContract back;
    std::vector<unsigned char> v(s.begin(), s.end());
    s = c.Script();
    v.assign(s.begin(), s.end());
    std::vector<unsigned char> bad = v;
    bad[2] = 0x21; // size 33
    BOOST_CHECK(!back.Parse(CScript(bad.begin(), bad.end()), error));
    bad = v;
    bad.push_back(0x75); // trailing op
    BOOST_CHECK(!back.Parse(CScript(bad.begin(), bad.end()), error));
    // Non-minimal locktime: 1000 as three bytes
    CScript nonminimal;
    nonminimal << OP_SIZE << std::vector<unsigned char>(1, 32) << OP_EQUALVERIFY << OP_SHA256 << std::vector<unsigned char>(c.hash.begin(), c.hash.end())
               << OP_EQUAL << OP_IF << ToByteVector(c.recipient) << OP_ELSE << std::vector<unsigned char>{0xe8, 0x03, 0x00}
               << OP_CHECKLOCKTIMEVERIFY << OP_DROP << ToByteVector(c.refund) << OP_ENDIF << OP_CHECKSIG;
    BOOST_CHECK(!back.Parse(nonminimal, error));
    // Same keys, zero hash, bad locktime
    HTLCContract same = c;
    same.refund = same.recipient;
    BOOST_CHECK(!same.Check(error));
    HTLCContract zero = c;
    zero.hash = HTLCHashSecret(std::vector<unsigned char>(32, 0));
    BOOST_CHECK(!zero.Check(error));
    HTLCContract neg = c;
    neg.locktime = 0;
    BOOST_CHECK(!neg.Check(error));
    neg.locktime = 4294967296LL;
    BOOST_CHECK(!neg.Check(error));
    // An uncompressed key
    HTLCContract unc = c;
    CKey ukey;
    ukey.MakeNewKey(false);
    unc.refund = ukey.GetPubKey();
    BOOST_CHECK(!unc.Check(error));

    std::string name;
    HTLCTemplate t;
    BOOST_CHECK(HTLCTemplateFromName("evrlight", t) && t == HTLCTemplate::EVRLIGHT);
    BOOST_CHECK(HTLCTemplateFromName("sisyphus", t) && t == HTLCTemplate::SISYPHUS);
    BOOST_CHECK(!HTLCTemplateFromName("EvrLight", t));
}

/** Spends a contract output in a transaction and runs the script */
static bool RunHTLCSpend(const HTLCContract& c, const CKey& key, bool fRefund, const std::vector<unsigned char>& secret, uint32_t nLockTime, uint32_t nSequence, CScript* pScriptSig = nullptr)
{
    const CScript p2sh = c.P2SHScript();
    const CAmount amount = 100000;
    CMutableTransaction spend;
    spend.nLockTime = nLockTime;
    spend.vin.push_back(CTxIn(COutPoint(uint256S("01"), 0), CScript(), nSequence));
    spend.vout.push_back(CTxOut(amount - 1000, CScript() << OP_TRUE));
    const CScript redeem = c.Script();
    const uint256 hash = SignatureHash(redeem, spend, 0, SIGHASH_ALL, amount, SIGVERSION_BASE);
    std::vector<unsigned char> sig;
    key.Sign(hash, sig);
    sig.push_back(SIGHASH_ALL);
    spend.vin[0].scriptSig = fRefund ? HTLCRefundScriptSig(c, sig) : HTLCClaimScriptSig(c, sig, secret);
    if (pScriptSig)
        *pScriptSig = spend.vin[0].scriptSig;
    ScriptError err;
    return VerifyScript(spend.vin[0].scriptSig, p2sh, nullptr, STANDARD_SCRIPT_VERIFY_FLAGS, MutableTransactionSignatureChecker(&spend, 0, amount), &err);
}

BOOST_AUTO_TEST_CASE(htlc_spends)
{
    const CKey recipient = KeyFromByte(3), refund = KeyFromByte(4);
    const std::vector<unsigned char> secret(32, 0x5a);
    for (HTLCTemplate t : {HTLCTemplate::EVRLIGHT, HTLCTemplate::SISYPHUS}) {
        HTLCContract c;
        c.tmpl = t;
        c.hash = HTLCHashSecret(secret);
        c.recipient = recipient.GetPubKey();
        c.refund = refund.GetPubKey();
        c.locktime = 1000;

        // Claim: right secret and key, at any time
        CScript claim;
        BOOST_CHECK(RunHTLCSpend(c, recipient, false, secret, 0, CTxIn::SEQUENCE_FINAL, &claim));
        std::vector<unsigned char> found;
        BOOST_CHECK(ExtractHTLCSecret(c, claim, found) && found == secret);
        BOOST_CHECK(!IsHTLCRefund(c, claim));
        // Wrong secret, wrong key, a 33 byte secret
        std::vector<unsigned char> wrong = secret;
        wrong[0] ^= 1;
        BOOST_CHECK(!RunHTLCSpend(c, recipient, false, wrong, 0, CTxIn::SEQUENCE_FINAL));
        BOOST_CHECK(!RunHTLCSpend(c, refund, false, secret, 0, CTxIn::SEQUENCE_FINAL));
        std::vector<unsigned char> longer = secret;
        longer.push_back(0);
        BOOST_CHECK(!RunHTLCSpend(c, recipient, false, longer, 0, CTxIn::SEQUENCE_FINAL));

        // Refund: needs the lock time and a non-final sequence
        CScript refundSig;
        BOOST_CHECK(RunHTLCSpend(c, refund, true, {}, 1000, CTxIn::SEQUENCE_FINAL - 1, &refundSig));
        BOOST_CHECK(IsHTLCRefund(c, refundSig));
        BOOST_CHECK(!ExtractHTLCSecret(c, refundSig, found));
        BOOST_CHECK(!RunHTLCSpend(c, refund, true, {}, 999, CTxIn::SEQUENCE_FINAL - 1));
        BOOST_CHECK(!RunHTLCSpend(c, refund, true, {}, 1000, CTxIn::SEQUENCE_FINAL));
        BOOST_CHECK(!RunHTLCSpend(c, recipient, true, {}, 1000, CTxIn::SEQUENCE_FINAL - 1));
        // A height lock is not met by a time
        BOOST_CHECK(!RunHTLCSpend(c, refund, true, {}, 1700000000, CTxIn::SEQUENCE_FINAL - 1));

        // A time lock
        c.locktime = 1700000000;
        BOOST_CHECK(RunHTLCSpend(c, refund, true, {}, 1700000000, CTxIn::SEQUENCE_FINAL - 1));
        BOOST_CHECK(!RunHTLCSpend(c, refund, true, {}, 1699999999, CTxIn::SEQUENCE_FINAL - 1));
        BOOST_CHECK(!RunHTLCSpend(c, refund, true, {}, 1000, CTxIn::SEQUENCE_FINAL - 1));
    }
}

/** An offer of a coin output with one asset output asked, signed like createoffer does */
static PartiallySignedTransaction MakeOffer(const CKey& key, CMutableTransaction& prev, int nSighash, OfferEnvelope* pEnv, bool fSignEnvelope = true)
{
    const CScript spk = GetScriptForDestination(key.GetPubKey().GetID());
    prev = CMutableTransaction();
    prev.vin.push_back(CTxIn(COutPoint(uint256S("02"), 0)));
    prev.vout.push_back(CTxOut(5 * COIN, spk));
    const CTransactionRef prevRef = MakeTransactionRef(prev);
    CMutableTransaction otx;
    otx.vin.push_back(CTxIn(COutPoint(prevRef->GetHash(), 0), CScript(), CTxIn::SEQUENCE_FINAL));
    otx.vout.push_back(CTxOut(2 * COIN, GetScriptForDestination(KeyFromByte(9).GetPubKey().GetID())));
    CBasicKeyStore keystore;
    keystore.AddKey(key);
    const CTransaction txConst(otx);
    SignatureData sigdata;
    ProduceSignature(TransactionSignatureCreator(&keystore, &txConst, 0, 5 * COIN, nSighash), spk, sigdata);
    PartiallySignedTransaction psbt(otx);
    psbt.inputs[0].non_witness_utxo = prevRef;
    psbt.inputs[0].final_script_sig = sigdata.scriptSig;
    psbt.SetChain(GetParams().GenesisBlock().GetHash());
    if (pEnv) {
        if (fSignEnvelope)
            SignOfferEnvelope(key, GetParams().GenesisBlock().GetHash(), otx.vin[0].prevout, *pEnv);
        psbt.unknown[PSBTAssetsKey(PSBT_ASSETS_GLOBAL_OFFER)] = pEnv->Serialize();
    }
    return psbt;
}

static bool HasError(const OfferInfo& info, const std::string& part)
{
    for (const std::string& e : info.errors)
        if (e.find(part) != std::string::npos)
            return true;
    return false;
}

BOOST_AUTO_TEST_CASE(offer_checks)
{
    const CKey key = KeyFromByte(11);
    CMutableTransaction prev;
    OfferEnvelope env;
    env.flags = OfferEnvelope::FLAG_EXPIRY;
    env.expiry_height = 100000;
    PartiallySignedTransaction psbt = MakeOffer(key, prev, OFFER_SIGHASH, &env);
    const std::string text = EncodeOffer(psbt);
    BOOST_CHECK(text.substr(0, 7) == "cHNidP8");

    OfferInfo info;
    std::string error;
    BOOST_REQUIRE(DecodeOffer(text, info, error));
    BOOST_CHECK(!info.legacy && info.fEnvelope && info.fChain);
    CheckOffer(info);
    // The previous output is not in this node's UTXO set, so it counts as spent; nothing else is wrong with the form
    BOOST_CHECK(info.fSpent);
    BOOST_CHECK(HasError(info, "spent"));
    BOOST_CHECK(!HasError(info, "signature"));
    BOOST_CHECK(!HasError(info, "envelope"));
    BOOST_CHECK(HasError(info, "coins for coins"));
    BOOST_CHECK_EQUAL(info.give.amount, 5 * COIN);
    BOOST_CHECK_EQUAL(info.want.amount, 2 * COIN);

    // Output altered after signing
    PartiallySignedTransaction altered = psbt;
    altered.tx->vout[0].nValue += 1;
    BOOST_REQUIRE(DecodeOffer(EncodeOffer(altered), info, error));
    CheckOffer(info);
    BOOST_CHECK(HasError(info, "signature doesn't verify"));

    // Envelope altered
    altered = psbt;
    std::vector<unsigned char>& envBytes = altered.unknown[PSBTAssetsKey(PSBT_ASSETS_GLOBAL_OFFER)];
    envBytes[2] ^= 1;
    BOOST_REQUIRE(DecodeOffer(EncodeOffer(altered), info, error));
    CheckOffer(info);
    BOOST_CHECK(HasError(info, "envelope is not signed"));

    // Envelope signed by another key
    OfferEnvelope other = env;
    SignOfferEnvelope(KeyFromByte(12), GetParams().GenesisBlock().GetHash(), psbt.tx->vin[0].prevout, other);
    altered = psbt;
    altered.unknown[PSBTAssetsKey(PSBT_ASSETS_GLOBAL_OFFER)] = other.Serialize();
    BOOST_REQUIRE(DecodeOffer(EncodeOffer(altered), info, error));
    CheckOffer(info);
    BOOST_CHECK(HasError(info, "envelope is not signed"));

    // Another chain
    altered = psbt;
    altered.SetChain(uint256S("0123"));
    BOOST_REQUIRE(DecodeOffer(EncodeOffer(altered), info, error));
    CheckOffer(info);
    BOOST_CHECK(HasError(info, "another chain"));

    // No chain field
    altered = psbt;
    altered.unknown.erase(PSBTAssetsKey(PSBT_ASSETS_GLOBAL_CHAIN));
    BOOST_REQUIRE(DecodeOffer(EncodeOffer(altered), info, error));
    CheckOffer(info);
    BOOST_CHECK(HasError(info, "doesn't name its chain"));

    // Signed ALL instead of SINGLE|ANYONECANPAY
    PartiallySignedTransaction all = MakeOffer(key, prev, SIGHASH_ALL, &env);
    BOOST_REQUIRE(DecodeOffer(EncodeOffer(all), info, error));
    CheckOffer(info);
    BOOST_CHECK(HasError(info, "hash type"));

    // Lock time
    altered = psbt;
    altered.tx->nLockTime = 5;
    BOOST_REQUIRE(DecodeOffer(EncodeOffer(altered), info, error));
    CheckOffer(info);
    BOOST_CHECK(HasError(info, "lock time"));

    // Not finalized
    altered = psbt;
    altered.inputs[0].final_script_sig.clear();
    BOOST_REQUIRE(DecodeOffer(EncodeOffer(altered), info, error));
    CheckOffer(info);
    BOOST_CHECK(HasError(info, "not signed"));

    // Two outputs
    altered = psbt;
    altered.tx->vout.push_back(altered.tx->vout[0]);
    altered.outputs.push_back(PSBTOutput());
    BOOST_CHECK(!DecodeOffer(EncodeOffer(altered), info, error));

    // A bad envelope doesn't read
    altered = psbt;
    altered.unknown[PSBTAssetsKey(PSBT_ASSETS_GLOBAL_OFFER)] = std::vector<unsigned char>(10, 1);
    BOOST_CHECK(!DecodeOffer(EncodeOffer(altered), info, error));

    // Legacy: the raw signed partial in hex
    CMutableTransaction raw = *psbt.tx;
    raw.vin[0].scriptSig = psbt.inputs[0].final_script_sig;
    BOOST_REQUIRE(DecodeOffer(EncodeHexTx(CTransaction(raw)), info, error));
    BOOST_CHECK(info.legacy && !info.fEnvelope);
    CheckOffer(info);
    BOOST_CHECK(!HasError(info, "signature"));
    BOOST_CHECK(!info.warnings.empty());

    // Garbage
    BOOST_CHECK(!DecodeOffer("", info, error));
    BOOST_CHECK(!DecodeOffer("hello", info, error));
    BOOST_CHECK(!DecodeOffer("00", info, error));
}

BOOST_AUTO_TEST_CASE(trade_legs)
{
    const CScript spk = GetScriptForDestination(KeyFromByte(5).GetPubKey().GetID());
    TradeLeg coins;
    coins.amount = 3 * COIN;
    TradeLeg back;
    BOOST_CHECK(TradeLegFromTxOut(TradeLegToTxOut(coins, spk), back) && back == coins);
    TradeLeg asset;
    asset.fAsset = true;
    asset.asset = "GOLD";
    asset.amount = 125000000;
    const CTxOut out = TradeLegToTxOut(asset, spk);
    BOOST_CHECK_EQUAL(out.nValue, 0);
    BOOST_CHECK(TradeLegFromTxOut(out, back) && back == asset);
    BOOST_CHECK_EQUAL(back.ToString(), "1.25 GOLD");
    BOOST_CHECK_EQUAL(coins.ToString(), "3.00 coins");
    BOOST_CHECK(!TradeLegFromTxOut(CTxOut(0, CScript() << OP_RETURN), back));
    BOOST_CHECK_EQUAL(OfferAssetKind("GOLD!"), "owner token");
    BOOST_CHECK_EQUAL(OfferAssetKind("GOLD#X"), "unique");
    BOOST_CHECK_EQUAL(OfferAssetKind("$GOLD"), "restricted");
    BOOST_CHECK_EQUAL(OfferAssetKind("#KYC"), "qualifier");
    BOOST_CHECK_EQUAL(OfferAssetKind("GOLD/SUB"), "sub");
}

BOOST_AUTO_TEST_CASE(owner_token_texts)
{
    // An identity root's owner token: no reissue, and the root's X account for anything created under it
    const std::string root = OfferOwnerTokenText("GOLD!");
    BOOST_CHECK(root.find("GOLD is an identity root and can't be reissued") == 0);
    BOOST_CHECK(root.find("GOLD's X account can't create any while someone else holds it") != std::string::npos);
    BOOST_CHECK(root.find("signed in with GOLD's X account") != std::string::npos);
    BOOST_CHECK(root.find("reissue GOLD") == std::string::npos);
    // A sub-asset's (also deeper ones): reissue it, create under it only with the top root's X account
    const std::string sub = OfferOwnerTokenText("GOLD/BAR/SUB!");
    BOOST_CHECK(sub.find("whoever holds it can reissue GOLD/BAR/SUB;") == 0);
    BOOST_CHECK(sub.find("creating GOLD/BAR/SUB's sub-assets and unique assets needs it too") != std::string::npos);
    BOOST_CHECK(sub.find("signed in with GOLD's X account") != std::string::npos);
    BOOST_CHECK(sub.find("identity root") == std::string::npos);
}

static std::vector<unsigned char> VecHex(const UniValue& o, const std::string& key)
{
    BOOST_REQUIRE(o[key].isStr());
    return ParseHex(o[key].get_str());
}

/** The HTLC vectors in data/htlc_vectors.json, made without this code (contrib/testgen/htlc_vectors_gen.py): scripts,
 *  P2SH scripts, addresses and asset locks are built again here, and each signed claim and refund is run through the
 *  interpreter and signed again with this code, which must give the same scriptSig byte for byte. */
BOOST_AUTO_TEST_CASE(htlc_vectors)
{
    UniValue file;
    BOOST_REQUIRE(file.read(std::string(json_tests::htlc_vectors, json_tests::htlc_vectors + sizeof(json_tests::htlc_vectors))));
    const std::vector<unsigned char> secret = VecHex(file, "secret");
    BOOST_CHECK_EQUAL(HTLCHashSecret(secret).GetHex(), uint256(VecHex(file, "hash")).GetHex());
    CKey recipient, refund;
    const std::vector<unsigned char> r = VecHex(file["private_keys"], "recipient"), f = VecHex(file["private_keys"], "refund");
    recipient.Set(r.begin(), r.end(), true);
    refund.Set(f.begin(), f.end(), true);
    BOOST_CHECK_EQUAL(HexStr(recipient.GetPubKey()), file["recipient_pubkey"].get_str());
    BOOST_CHECK_EQUAL(HexStr(refund.GetPubKey()), file["refund_pubkey"].get_str());

    const UniValue& vectors = file["vectors"].get_array();
    BOOST_REQUIRE(vectors.size() >= 6);
    std::set<std::string> seen;
    int nWallet = 0;
    for (size_t i = 0; i < vectors.size(); i++) {
        const UniValue& v = vectors[i];
        BOOST_TEST_MESSAGE("vector " << i);
        HTLCContract c;
        BOOST_REQUIRE(HTLCTemplateFromName(v["template"].get_str(), c.tmpl));
        seen.insert(v["template"].get_str() + "/" + v["lock_kind"].get_str());
        c.hash = HTLCHashSecret(secret);
        c.recipient = recipient.GetPubKey();
        c.refund = refund.GetPubKey();
        c.locktime = v["locktime"].get_int64();
        std::string error;
        BOOST_CHECK_MESSAGE(c.Check(error), error);
        BOOST_CHECK_EQUAL(c.IsTimeLock(), v["lock_kind"].get_str() == "time");
        const CScript script = c.Script();
        BOOST_CHECK_EQUAL(HexStr(script), v["script"].get_str());
        HTLCContract parsed;
        BOOST_CHECK_MESSAGE(parsed.Parse(script, error), error);
        BOOST_CHECK(parsed.tmpl == c.tmpl && parsed.hash == c.hash && parsed.locktime == c.locktime && parsed.recipient == c.recipient && parsed.refund == c.refund);
        const CScript p2sh = c.P2SHScript();
        BOOST_CHECK_EQUAL(HexStr(p2sh), v["p2sh_script"].get_str());
        BOOST_CHECK_EQUAL(EncodeDestination(CScriptID(script)), v["addresses"][HTLC_VECTORS_MAIN].get_str());
        SelectParams(CBaseChainParams::TESTNET);
        BOOST_CHECK_EQUAL(EncodeDestination(CScriptID(script)), v["addresses"]["xfer-regtest"].get_str());
        SelectParams(CBaseChainParams::REGTEST);
        BOOST_CHECK_EQUAL(EncodeDestination(CScriptID(script)), v["addresses"]["xfer-regtest"].get_str());
        SelectParams(CBaseChainParams::MAIN);
        CScript lock = p2sh;
        CAssetTransfer("GOLD", 500000000).ConstructTransaction(lock);
        BOOST_CHECK_EQUAL(HexStr(lock), v["asset_locks"][HTLC_VECTORS_MARKER].get_str());

        for (const char* kind : {"claim", "refund"}) {
            const UniValue& s = v[kind];
            const bool fRefund = std::string(kind) == "refund";
            CMutableTransaction tx;
            BOOST_REQUIRE(DecodeHexTx(tx, s["tx"].get_str()));
            BOOST_REQUIRE(tx.vin.size() == 1 && tx.vout.size() == 1);
            BOOST_CHECK_EQUAL(EncodeHexTx(CTransaction(tx)), s["tx"].get_str());
            const CAmount amount = s["amount"].get_int64();
            BOOST_CHECK_EQUAL(tx.vin[0].prevout.hash.GetHex() + ":" + std::to_string(tx.vin[0].prevout.n), s["outpoint"].get_str());
            BOOST_CHECK_EQUAL(HexStr(tx.vout[0].scriptPubKey), s["payout_script"].get_str());
            BOOST_CHECK_EQUAL(tx.vout[0].nValue, s["payout"].get_int64());
            BOOST_CHECK_EQUAL((int64_t)tx.nLockTime, s["locktime"].get_int64());
            BOOST_CHECK_EQUAL((int64_t)tx.vin[0].nSequence, s["sequence"].get_int64());
            BOOST_CHECK_EQUAL(HexStr(tx.vin[0].scriptSig), s["script_sig"].get_str());
            ScriptError err;
            BOOST_CHECK_MESSAGE(VerifyScript(tx.vin[0].scriptSig, p2sh, nullptr, STANDARD_SCRIPT_VERIFY_FLAGS, MutableTransactionSignatureChecker(&tx, 0, amount), &err), ScriptErrorString(err));
            std::vector<unsigned char> found;
            BOOST_CHECK_EQUAL(ExtractHTLCSecret(c, tx.vin[0].scriptSig, found), !fRefund);
            BOOST_CHECK(fRefund || found == secret);
            BOOST_CHECK_EQUAL(IsHTLCRefund(c, tx.vin[0].scriptSig), fRefund);
            // The same signature hash, signature (RFC 6979, low S) and scriptSig from this code
            const uint256 hash = SignatureHash(script, tx, 0, SIGHASH_ALL, amount, SIGVERSION_BASE);
            BOOST_CHECK_EQUAL(hash.GetHex(), s["sighash"].get_str());
            std::vector<unsigned char> sig;
            BOOST_REQUIRE((fRefund ? refund : recipient).Sign(hash, sig));
            sig.push_back(SIGHASH_ALL);
            const CScript mine = fRefund ? HTLCRefundScriptSig(c, sig) : HTLCClaimScriptSig(c, sig, secret);
            BOOST_CHECK_EQUAL(HexStr(mine), s["script_sig"].get_str());
            if (fRefund) {
                // Not with an earlier nLockTime
                CMutableTransaction early = tx;
                early.nLockTime = c.locktime - 1;
                BOOST_CHECK(!VerifyScript(tx.vin[0].scriptSig, p2sh, nullptr, STANDARD_SCRIPT_VERIFY_FLAGS, MutableTransactionSignatureChecker(&early, 0, amount), &err));
            }
        }
        // Spends another implementation signed (its own fee, sequence and payout): valid, and the same bytes from here
        if (v.exists("wallet_spends")) {
            nWallet++;
            for (const char* kind : {"claim", "refund"}) {
                const bool fRefund = std::string(kind) == "refund";
                CMutableTransaction tx;
                BOOST_REQUIRE(DecodeHexTx(tx, v["wallet_spends"][kind].get_str()));
                BOOST_REQUIRE(tx.vin.size() == 1);
                ScriptError err;
                BOOST_CHECK_MESSAGE(VerifyScript(tx.vin[0].scriptSig, p2sh, nullptr, STANDARD_SCRIPT_VERIFY_FLAGS, MutableTransactionSignatureChecker(&tx, 0, 0), &err), ScriptErrorString(err));
                BOOST_CHECK_EQUAL(IsHTLCRefund(c, tx.vin[0].scriptSig), fRefund);
                std::vector<unsigned char> sig;
                BOOST_REQUIRE((fRefund ? refund : recipient).Sign(SignatureHash(script, tx, 0, SIGHASH_ALL, 0, SIGVERSION_BASE), sig));
                sig.push_back(SIGHASH_ALL);
                BOOST_CHECK_EQUAL(HexStr(fRefund ? HTLCRefundScriptSig(c, sig) : HTLCClaimScriptSig(c, sig, secret)), HexStr(tx.vin[0].scriptSig));
            }
        }
    }
    BOOST_CHECK_EQUAL(seen.size(), 4U); // both templates, height and time locks
    BOOST_CHECK(nWallet >= 3);
}

BOOST_AUTO_TEST_SUITE_END()
