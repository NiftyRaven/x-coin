// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "payjoin.h"

#include "data/payjoin_vectors.json.h"

#include "test/test_raven.h"
#include "utilstrencodings.h"

#include <boost/test/unit_test.hpp>

#include <univalue.h>

static UniValue ReadVectors()
{
    UniValue v;
    BOOST_REQUIRE(v.read(std::string(json_tests::payjoin_vectors, json_tests::payjoin_vectors + sizeof(json_tests::payjoin_vectors))));
    return v;
}

static PartiallySignedTransaction Decode(const std::string& b64)
{
    PartiallySignedTransaction psbt;
    std::string error;
    BOOST_REQUIRE_MESSAGE(DecodeBase64PSBT(psbt, b64, error), error);
    return psbt;
}

static CScript ScriptFromHex(const std::string& hex)
{
    std::vector<unsigned char> data = ParseHex(hex);
    return CScript(data.begin(), data.end());
}

BOOST_FIXTURE_TEST_SUITE(payjoin_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(payjoin_uri_query_endpoint)
{
    const UniValue v = ReadVectors();
    for (const UniValue& c : v["uri"].getValues()) {
        PayjoinURI uri;
        std::string error;
        const bool ok = ParsePayjoinURI(c["uri"].get_str(), c["scheme"].get_str(), uri, error);
        BOOST_CHECK_MESSAGE(ok == c["ok"].get_bool(), c["uri"].get_str() + ": " + error);
        if (!ok || !c["ok"].get_bool()) continue;
        BOOST_CHECK_EQUAL(uri.address, c["address"].get_str());
        BOOST_CHECK_EQUAL(uri.amount, c["amount"].get_int64());
        BOOST_CHECK_EQUAL(uri.endpoint, c["endpoint"].get_str());
        BOOST_CHECK_EQUAL(uri.fOutputSubstitution, c["output_substitution"].get_bool());
    }
    for (const UniValue& c : v["query"].getValues()) {
        PayjoinParams p;
        std::string error;
        const bool ok = p.FromQuery(c["query"].get_str(), error);
        BOOST_CHECK_MESSAGE(ok == c["ok"].get_bool(), c["query"].get_str() + ": " + error);
        if (!ok || !c["ok"].get_bool()) continue;
        BOOST_CHECK_EQUAL(p.nVersion, c["v"].get_int());
        BOOST_CHECK_EQUAL(p.nFeeOutput, c["fee_output"].get_int());
        BOOST_CHECK_EQUAL(p.nMaxFeeContribution, c["max_fee_contribution"].get_int64());
        BOOST_CHECK_EQUAL(p.nMinFeeRatePerK, c["min_fee_rate_per_k"].get_int64());
        BOOST_CHECK_EQUAL(p.fDisableOutputSubstitution, c["disable_output_substitution"].get_bool());
        // and back
        PayjoinParams again;
        BOOST_CHECK(again.FromQuery(p.ToQuery(), error));
        BOOST_CHECK_EQUAL(again.ToQuery(), p.ToQuery());
    }
    for (const UniValue& c : v["endpoint"].getValues()) {
        PayjoinEndpoint ep;
        std::string error;
        const bool ok = ParsePayjoinEndpoint(c["url"].get_str(), ep, error);
        BOOST_CHECK_MESSAGE(ok == c["ok"].get_bool(), c["url"].get_str() + ": " + error);
        if (!ok || !c["ok"].get_bool()) continue;
        BOOST_CHECK_EQUAL(ep.host, c["host"].get_str());
        BOOST_CHECK_EQUAL(ep.port, c["port"].get_int());
        BOOST_CHECK_EQUAL(ep.path, c["path"].get_str());
        BOOST_CHECK_EQUAL(ep.fLoopback, c["loopback"].get_bool());
    }
}

BOOST_AUTO_TEST_CASE(payjoin_sender_checks)
{
    const UniValue v = ReadVectors();
    BOOST_CHECK(v["sender"].size() >= 20);
    for (const UniValue& c : v["sender"].getValues()) {
        const PartiallySignedTransaction original = Decode(c["original"].get_str());
        const PartiallySignedTransaction proposal = Decode(c["proposal"].get_str());
        PayjoinParams params;
        std::string error, id, message;
        BOOST_REQUIRE(params.FromQuery(c["query"].get_str(), error));
        const bool ok = CheckPayjoinProposal(original, proposal, params, ScriptFromHex(c["payment_script"].get_str()), id, message);
        const std::string got = ok ? "ok" : id;
        BOOST_CHECK_MESSAGE(got == c["result"].get_str(), c["name"].get_str() + ": got " + got + " (" + message + "), want " + c["result"].get_str());
    }
}

BOOST_AUTO_TEST_CASE(payjoin_receiver_builds_the_same_proposal)
{
    const UniValue v = ReadVectors();
    const UniValue& c = v["sender"][0];
    BOOST_REQUIRE_EQUAL(c["result"].get_str(), "ok");
    const PartiallySignedTransaction original = Decode(c["original"].get_str());
    const PartiallySignedTransaction proposal = Decode(c["proposal"].get_str());
    const CScript pay = ScriptFromHex(c["payment_script"].get_str());
    PayjoinParams params;
    std::string error, code, message;
    BOOST_REQUIRE(params.FromQuery(c["query"].get_str(), error));

    int nPayment;
    BOOST_REQUIRE_MESSAGE(CheckPayjoinOriginal(original, pay, 0, nPayment, code, message), message);
    BOOST_CHECK(!CheckPayjoinOriginal(original, CScript() << OP_TRUE, 0, nPayment, code, message));
    BOOST_CHECK_EQUAL(code, PAYJOIN_ERR_REJECTED);
    BOOST_CHECK(!CheckPayjoinOriginal(original, pay, MAX_MONEY, nPayment, code, message));
    BOOST_REQUIRE(CheckPayjoinOriginal(original, pay, 0, nPayment, code, message));
    // an original whose inputs are not finalized is refused
    PartiallySignedTransaction unfinal = original;
    unfinal.inputs[0].final_script_sig.clear();
    int n2;
    BOOST_CHECK(!CheckPayjoinOriginal(unfinal, pay, 0, n2, code, message));

    // the receiver's coin and position, from the proposal
    unsigned int pos = 0;
    for (; pos < proposal.tx->vin.size(); ++pos)
        if (proposal.inputs[pos].non_witness_utxo) break;
    BOOST_REQUIRE(pos < proposal.tx->vin.size());
    const COutPoint coin = proposal.tx->vin[pos].prevout;
    PartiallySignedTransaction built;
    BOOST_REQUIRE_MESSAGE(BuildPayjoinProposal(original, params, nPayment, proposal.inputs[pos].non_witness_utxo, coin.n, pos,
                                               546, built, code, message), message);
    BOOST_CHECK(built.tx->GetHash() == proposal.tx->GetHash());
    BOOST_CHECK(built.inputs[pos].non_witness_utxo);
    for (unsigned int i = 0; i < built.inputs.size(); ++i)
        if (i != pos) BOOST_CHECK(!built.inputs[i].non_witness_utxo && !built.inputs[i].IsFinal());

    // a coin too small to pay for itself
    CMutableTransaction tiny;
    tiny.vout.push_back(CTxOut(1, proposal.inputs[pos].non_witness_utxo->vout[coin.n].scriptPubKey));
    PayjoinParams nofee;
    BOOST_CHECK(!BuildPayjoinProposal(original, nofee, nPayment, MakeTransactionRef(tiny), 0, 0, 546, built, code, message));
    BOOST_CHECK_EQUAL(code, PAYJOIN_ERR_NOT_ENOUGH_MONEY);
}

BOOST_AUTO_TEST_CASE(payjoin_coin_scripts)
{
    CScript p2pkh = CScript() << OP_DUP << OP_HASH160 << std::vector<unsigned char>(20, 1) << OP_EQUALVERIFY << OP_CHECKSIG;
    CScript p2sh = CScript() << OP_HASH160 << std::vector<unsigned char>(20, 1) << OP_EQUAL;
    BOOST_CHECK(IsPayjoinCoinScript(p2pkh));
    BOOST_CHECK(IsPayjoinCoinScript(p2sh));
    CScript asset = p2pkh;
    asset << OP_RVN_ASSET << std::vector<unsigned char>(10, 2) << OP_DROP;
    BOOST_CHECK(!IsPayjoinCoinScript(asset));
    BOOST_CHECK(!IsPayjoinCoinScript(CScript() << OP_RETURN << std::vector<unsigned char>(4, 0)));
    BOOST_CHECK(!IsPayjoinCoinScript(CScript() << OP_RVN_ASSET << std::vector<unsigned char>(10, 2)));
    BOOST_CHECK(!IsPayjoinCoinScript(CScript()));
    std::string out;
    BOOST_CHECK(PayjoinPercentDecode("a%2Fb%3d", out) && out == "a/b=");
    BOOST_CHECK(!PayjoinPercentDecode("a%2", out));
    BOOST_CHECK(!PayjoinPercentDecode("%zz", out));
    BOOST_CHECK_EQUAL(PayjoinPercentEncode("http://a/b c"), "http%3A%2F%2Fa%2Fb%20c");
    BOOST_CHECK_EQUAL(PayjoinWellKnownErrorText("something-else"), "");
    BOOST_CHECK(!PayjoinWellKnownErrorText(PAYJOIN_ERR_UNAVAILABLE).empty());
}

BOOST_AUTO_TEST_SUITE_END()
