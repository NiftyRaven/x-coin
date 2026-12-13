// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <lottery.h>
#include <assets/xaccount.h>
#include <xlookup.h>
#include <base58.h>
#include <key.h>
#include <pubkey.h>
#include <rpc/server.h>
#include <script/standard.h>
#include <univalue.h>
#include <utilstrencodings.h>
#include <utiltime.h>

#include <test/test_raven.h>

#include <boost/test/unit_test.hpp>

UniValue relayphonehb(const JSONRPCRequest& request);

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

BOOST_FIXTURE_TEST_SUITE(lottery_bind_tests, BasicTestingSetup)

static CScript Payout(const CKey& key)
{
    return GetScriptForDestination(key.GetPubKey().GetID());
}

static std::vector<unsigned char> SignBind(const CKey& key, uint8_t keyId, uint64_t userId,
                                           const uint160& id, const std::string& handle, uint32_t expiry)
{
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(key.SignCompact(lottery::HatBindDigest(keyId, userId, id, handle, expiry), sig));
    std::vector<unsigned char> payload;
    BOOST_REQUIRE(lottery::BuildHatBindPayload(keyId, userId, expiry, sig, payload));
    return payload;
}

struct BindGuard : public BasicTestingSetup {
    BindGuard() : BasicTestingSetup()
    {
        lottery::GetRegistry().Reset();
        lottery::ResetAttestations();
        lottery::ResetHatBind();
        xlookup::ClearLookupMocks();
        xlookup::ResetLookupCallCount();
    }
    ~BindGuard()
    {
        lottery::GetRegistry().Reset();
        lottery::ResetAttestations();
        lottery::ResetHatBind();
        lottery::SetAttestorPubForTest(CPubKey());
        lottery::SetAttestorKeyForTest(CKey());
        xlookup::ClearLookupMocks();
        unsetenv("XCOIN_X_BEARER");
        SetMockTime(0);
    }
};

BOOST_FIXTURE_TEST_CASE(digest_vector, BindGuard)
{
    fs::path jsonPath = fs::path(__FILE__).parent_path() / "data" / "hpf1-vector.json";
    if (!fs::exists(jsonPath))
        jsonPath = fs::path("src/test/data/hpf1-vector.json");
    std::ifstream in(jsonPath.string());
    BOOST_REQUIRE(in.good());
    std::stringstream buf;
    buf << in.rdbuf();
    UniValue v;
    BOOST_REQUIRE(v.read(buf.str()));
    const std::vector<unsigned char> raw = ParseHex(v["hash160"].get_str());
    BOOST_REQUIRE_EQUAL(raw.size(), 20U);
    uint160 id;
    memcpy(id.begin(), raw.data(), 20);
    const uint256 digest = lottery::HatBindDigest(
        (uint8_t)v["keyId"].get_int(), (uint64_t)v["userId"].get_int64(), id,
        v["handle"].get_str(), (uint32_t)v["expiry"].get_int64());
    BOOST_CHECK_EQUAL(HexStr(digest.begin(), digest.end()), v["digest"].get_str());

    const UniValue hb = v["heartbeat"];
    const std::vector<unsigned char> scriptRaw = ParseHex(hb["script"].get_str());
    const CScript script(scriptRaw.begin(), scriptRaw.end());
    const uint256 hbDigest = lottery::HeartbeatDigest(
        hb["time"].get_int64(), script, hb["handle"].get_str(),
        (uint64_t)hb["userId"].get_int64(), hb["verified"].get_bool());
    BOOST_CHECK_EQUAL(HexStr(hbDigest.begin(), hbDigest.end()), hb["digest"].get_str());
    BOOST_CHECK_EQUAL(lottery::SEAT_SILENCE_SECONDS, 600);
}

BOOST_FIXTURE_TEST_CASE(bind_rejects_bad_payloads, BindGuard)
{
    CKey site;
    site.MakeNewKey(true);
    CKey other;
    other.MakeNewKey(true);
    CKey user;
    user.MakeNewKey(true);
    std::map<uint8_t, CPubKey> pubs;
    pubs[1] = site.GetPubKey();
    pubs[2] = other.GetPubKey();
    SetXClaimProofPubsForTest(pubs);
    const int64_t now = 1700000000;
    const uint160 id = user.GetPubKey().GetID();
    const uint32_t expiry = (uint32_t)(now + 3600);
    const std::vector<unsigned char> good = SignBind(site, 1, 42, id, "alice", expiry);
    lottery::HatBind parsed;
    BOOST_CHECK(lottery::VerifyHatBind(good, id, "alice", now, parsed));
    BOOST_CHECK_EQUAL(parsed.userId, 42U);
    BOOST_CHECK_EQUAL(parsed.keyId, 1);

    const std::vector<unsigned char> standby = SignBind(other, 2, 42, id, "alice", expiry);
    BOOST_CHECK(lottery::VerifyHatBind(standby, id, "alice", now, parsed));

    BOOST_CHECK(!lottery::VerifyHatBind(good, other.GetPubKey().GetID(), "alice", now, parsed));
    BOOST_CHECK(!lottery::VerifyHatBind(good, id, "bob", now, parsed));
    BOOST_CHECK(!lottery::VerifyHatBind(good, id, "alice", expiry, parsed));
    BOOST_CHECK(!lottery::VerifyHatBind(good, id, "alice", now + lottery::HAT_BIND_TTL_SECONDS + lottery::SEAT_SILENCE_SECONDS + 1, parsed));

    std::vector<unsigned char> flipped = good;
    flipped.back() ^= 0x01;
    BOOST_CHECK(!lottery::VerifyHatBind(flipped, id, "alice", now, parsed));

    std::vector<unsigned char> wrongId = SignBind(site, 2, 42, id, "alice", expiry);
    BOOST_CHECK(!lottery::VerifyHatBind(wrongId, id, "alice", now, parsed));
    BOOST_CHECK(!lottery::HatBindRules());
}

BOOST_FIXTURE_TEST_CASE(missing_bind_does_not_look_up, BindGuard)
{
    setenv("XCOIN_X_BEARER", "test", 1);
    CKey attestor;
    attestor.MakeNewKey(true);
    lottery::SetAttestorKeyForTest(attestor);
    lottery::SetAttestorPubForTest(attestor.GetPubKey());
    BOOST_REQUIRE(lottery::IsXLookupNode());
    BOOST_REQUIRE(lottery::RequireXAttestation());
    xlookup::SetLookupMock("alice", xlookup::VERIFIED);

    CKey site;
    site.MakeNewKey(true);
    CKey user;
    user.MakeNewKey(true);
    std::map<uint8_t, CPubKey> pubs;
    pubs[1] = site.GetPubKey();
    SetXClaimProofPubsForTest(pubs);
    lottery::SetHatBindRulesForTest(true);

    const CScript script = Payout(user);
    const int64_t now = 1700000000;
    SetMockTime(now);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(lottery::SignHeartbeat(user, now, script, "alice", 0, sig, true));
    xlookup::ResetLookupCallCount();
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now, "alice", 0, true, sig, {},
                                         lottery::EntrySource::Desktop) == lottery::HbStatus::Ignored);
    BOOST_CHECK_EQUAL(xlookup::LookupCallCount(), 0U);

    std::vector<unsigned char> bad = SignBind(site, 1, 7, user.GetPubKey().GetID(), "alice", (uint32_t)(now + 1000));
    bad.back() ^= 0x01;
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now, "alice", 0, true, sig, bad,
                                         lottery::EntrySource::Phone) == lottery::HbStatus::BadBind);
    BOOST_CHECK_EQUAL(xlookup::LookupCallCount(), 0U);

    const std::vector<unsigned char> bind = SignBind(site, 1, 7, user.GetPubKey().GetID(), "alice", (uint32_t)(now + 1000));
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now, "alice", 0, true, sig, bind,
                                         lottery::EntrySource::Phone) == lottery::HbStatus::Ok);
    BOOST_CHECK(xlookup::LookupCallCount() > 0);
    lottery::EntrySource src;
    BOOST_CHECK(lottery::GetRegistry().EntrySourceFor("alice", src));
    BOOST_CHECK(src == lottery::EntrySource::Phone);

    xlookup::ResetLookupCallCount();
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now, "alice", 0, true, sig, bind,
                                         lottery::EntrySource::Phone) == lottery::HbStatus::Replay);
    BOOST_CHECK_EQUAL(xlookup::LookupCallCount(), 0U);
    std::vector<unsigned char> later;
    BOOST_REQUIRE(lottery::SignHeartbeat(user, now + 1, script, "alice", 0, later, true));
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now + 1, "alice", 0, true, later, bind,
                                         lottery::EntrySource::Desktop) == lottery::HbStatus::Ok);
    BOOST_CHECK(lottery::GetRegistry().EntrySourceFor("alice", src));
    BOOST_CHECK(src == lottery::EntrySource::Desktop);
}

BOOST_FIXTURE_TEST_CASE(proven_replaces_unproven_and_user_id_is_one_entry, BindGuard)
{
    const int64_t now = 1700000000;
    CKey a;
    a.MakeNewKey(true);
    CKey b;
    b.MakeNewKey(true);
    CKey c;
    c.MakeNewKey(true);
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(Payout(a), now, "alice", 9, true));
    lottery::SetHatBindRulesForTest(true);
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(Payout(b), now + 1, "alice", 9, true, true,
                                                 lottery::EntrySource::Phone, now + 1, true));
    BOOST_CHECK(lottery::GetRegistry().IsSameEntry(Payout(b), "alice"));
    BOOST_CHECK(!lottery::GetRegistry().IsSameEntry(Payout(a), "alice"));
    BOOST_CHECK(!lottery::GetRegistry().Heartbeat(Payout(c), now + 2, "alice", 9, true, false,
                                                  lottery::EntrySource::Desktop, now + 2, false));
    BOOST_CHECK(lottery::GetRegistry().IsSameEntry(Payout(b), "alice"));

    CKey d;
    d.MakeNewKey(true);
    BOOST_CHECK(!lottery::GetRegistry().Heartbeat(Payout(d), now + 3, "renamed", 9, true, true,
                                                  lottery::EntrySource::Desktop, now + 3, true));
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(Payout(d), now + lottery::HEARTBEAT_TTL_SECONDS + 5,
                                                 "renamed", 9, true, true, lottery::EntrySource::Desktop,
                                                 now + lottery::HEARTBEAT_TTL_SECONDS + 5, true));
    BOOST_CHECK(lottery::GetRegistry().IsSameEntry(Payout(d), "renamed"));
    BOOST_CHECK(!lottery::GetRegistry().IsSameEntry(Payout(b), "alice"));
}

BOOST_FIXTURE_TEST_CASE(old_unbound_timestamp_does_not_refresh, BindGuard)
{
    CKey user;
    user.MakeNewKey(true);
    const CScript script = Payout(user);
    const int64_t now = 1700000000;
    SetMockTime(now);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(lottery::SignHeartbeat(user, now, script, "alice", 0, sig, true));
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now, "alice", 0, true, sig, {},
                                         lottery::EntrySource::Desktop) == lottery::HbStatus::Ok);
    std::vector<unsigned char> oldSig;
    BOOST_REQUIRE(lottery::SignHeartbeat(user, now - 30, script, "alice", 0, oldSig, true));
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now - 30, "alice", 0, true, oldSig, {},
                                         lottery::EntrySource::Desktop) == lottery::HbStatus::Replay);
    BOOST_CHECK(lottery::GetRegistry().Heard(lottery::IdFromScript(script), "alice", now, 0));
    SetMockTime(now + lottery::HEARTBEAT_TTL_SECONDS + 5);
    BOOST_CHECK(!lottery::GetRegistry().Heard(lottery::IdFromScript(script), "alice", GetTime(), lottery::HEARTBEAT_TTL_SECONDS));
}

BOOST_FIXTURE_TEST_CASE(restart_does_not_hear_a_stale_unbound_heartbeat, BindGuard)
{
    lottery::GetRegistry().Reset();
    const int64_t now = 1700000000;
    SetMockTime(now);
    auto submit = [&](int64_t signedTime, const std::string& handle, lottery::EntrySource source) {
        CKey key;
        key.MakeNewKey(true);
        const CScript script = Payout(key);
        std::vector<unsigned char> sig;
        BOOST_REQUIRE(lottery::SignHeartbeat(key, signedTime, script, handle, 0, sig, true));
        BOOST_CHECK(lottery::SubmitHeartbeat(script, signedTime, handle, 0, true, sig, {},
                                             source, false) == lottery::HbStatus::Ok);
        return lottery::GetRegistry().Heard(lottery::IdFromScript(script), handle, now, lottery::HEARTBEAT_TTL_SECONDS);
    };
    BOOST_CHECK(submit(now - 179, "age179", lottery::EntrySource::Desktop));
    BOOST_CHECK(submit(now - 180, "age180", lottery::EntrySource::Desktop));
    BOOST_CHECK(!submit(now - 181, "age181", lottery::EntrySource::Desktop));
    BOOST_CHECK(!submit(now - 300, "age300", lottery::EntrySource::Desktop));
    BOOST_CHECK(!submit(now - 500, "age500", lottery::EntrySource::Desktop));
    SetMockTime(0);
}

BOOST_FIXTURE_TEST_CASE(phone_replay_cannot_unhear_a_live_holder, BindGuard)
{
    const int64_t now = 1700000000;
    SetMockTime(now);
    CKey key;
    key.MakeNewKey(true);
    const std::string address = EncodeDestination(key.GetPubKey().GetID());
    auto rejectPhone = [&](int64_t ts) {
        JSONRPCRequest req;
        req.params = UniValue(UniValue::VARR);
        req.params.push_back("phone0");
        req.params.push_back(address);
        req.params.push_back(ts);
        req.params.push_back("00");
        req.params.push_back("00");
        BOOST_CHECK_EXCEPTION(relayphonehb(req), UniValue, [](const UniValue& e) {
            return find_value(e, "message").get_str().find("timestamp") != std::string::npos;
        });
    };
    rejectPhone(0);
    rejectPhone(now - 700);

    const CScript script = Payout(key);
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, now - 10, "holder", 0, true));
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(lottery::SignHeartbeat(key, now - 300, script, "holder", 0, sig, true));
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now - 300, "holder", 0, true, sig, {},
                                         lottery::EntrySource::Phone, false) == lottery::HbStatus::Ok);
    BOOST_CHECK(lottery::GetRegistry().Heard(lottery::IdFromScript(script), "holder", now, lottery::HEARTBEAT_TTL_SECONDS));
    SetMockTime(0);
}

BOOST_FIXTURE_TEST_CASE(slow_signed_time_is_heard_at_receipt, BindGuard)
{
    CKey user;
    user.MakeNewKey(true);
    const CScript script = Payout(user);
    const int64_t now = 1700000000;
    SetMockTime(now);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(lottery::SignHeartbeat(user, now - 120, script, "alice", 0, sig, true));
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now - 120, "alice", 0, true, sig, {},
                                         lottery::EntrySource::Desktop, false) == lottery::HbStatus::Ok);
    BOOST_CHECK(lottery::GetRegistry().Heard(lottery::IdFromScript(script), "alice", now, 0));
    SetMockTime(0);
}

BOOST_FIXTURE_TEST_CASE(bind_fetch_backs_off, BindGuard)
{
    BOOST_CHECK_EQUAL(lottery::BindFetchNotBefore(false, 1000, 0), 1300);
    BOOST_CHECK_EQUAL(lottery::BindFetchNotBefore(true, 1000, 1000 + 3600), 1000 + 3600 - 600);
    BOOST_CHECK_EQUAL(lottery::BindFetchNotBefore(true, 1000, 1500), 1300);
}

BOOST_FIXTURE_TEST_CASE(bind_refresh_fires_inside_ten_minutes, BindGuard)
{
    const int64_t now = 1000;
    BOOST_CHECK(!lottery::HatBindFetchDue(true, now + 3600, now, 0));
    BOOST_CHECK(!lottery::HatBindFetchDue(true, now + 601, now, 0));
    BOOST_CHECK(lottery::HatBindFetchDue(true, now + 600, now, 0));
    BOOST_CHECK(lottery::HatBindFetchDue(true, now + 500, now, 0));
    BOOST_CHECK(!lottery::HatBindFetchDue(true, now + 500, now, now + 300));
    BOOST_CHECK(lottery::HatBindFetchDue(true, now + 500, now + 300, now + 300));
    BOOST_CHECK(lottery::HatBindFetchDue(false, 0, now, 0));
    BOOST_CHECK(!lottery::HatBindFetchDue(false, 0, now, now + 300));
}

BOOST_FIXTURE_TEST_CASE(expired_bind_keeps_a_known_entry, BindGuard)
{
    CKey site;
    site.MakeNewKey(true);
    CKey user;
    user.MakeNewKey(true);
    std::map<uint8_t, CPubKey> pubs;
    pubs[1] = site.GetPubKey();
    SetXClaimProofPubsForTest(pubs);
    lottery::SetHatBindRulesForTest(true);
    const int64_t now = 1700000000;
    SetMockTime(now);
    const CScript script = Payout(user);
    const uint160 id = user.GetPubKey().GetID();
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(lottery::SignHeartbeat(user, now, script, "alice", 0, sig, true));
    const std::vector<unsigned char> bind = SignBind(site, 1, 7, id, "alice", (uint32_t)(now + 1000));
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now, "alice", 0, true, sig, bind,
                                         lottery::EntrySource::Desktop) == lottery::HbStatus::Ok);
    const std::vector<unsigned char> expired = SignBind(site, 1, 7, id, "alice", (uint32_t)now);
    std::vector<unsigned char> later;
    BOOST_REQUIRE(lottery::SignHeartbeat(user, now + 1, script, "alice", 0, later, true));
    BOOST_CHECK(lottery::SubmitHeartbeat(script, now + 1, "alice", 0, true, later, expired,
                                         lottery::EntrySource::Desktop) == lottery::HbStatus::Ok);

    CKey stranger;
    stranger.MakeNewKey(true);
    const CScript other = Payout(stranger);
    std::vector<unsigned char> strangerSig;
    BOOST_REQUIRE(lottery::SignHeartbeat(stranger, now + 1, other, "bob", 0, strangerSig, true));
    const std::vector<unsigned char> strangerBind = SignBind(site, 1, 8, stranger.GetPubKey().GetID(), "bob", (uint32_t)now);
    BOOST_CHECK(lottery::SubmitHeartbeat(other, now + 1, "bob", 0, true, strangerSig, strangerBind,
                                         lottery::EntrySource::Desktop) == lottery::HbStatus::BadBind);
}

BOOST_FIXTURE_TEST_CASE(claim_signature_is_not_a_bind, BindGuard)
{
    CKey site;
    site.MakeNewKey(true);
    CKey user;
    user.MakeNewKey(true);
    std::map<uint8_t, CPubKey> pubs;
    pubs[1] = site.GetPubKey();
    SetXClaimProofPubsForTest(pubs);
    const int64_t now = 1700000000;
    const uint160 id = user.GetPubKey().GetID();
    const uint32_t expiry = (uint32_t)(now + 1000);
    const std::vector<unsigned char> bind = SignBind(site, 1, 42, id, "alice", expiry);
    lottery::HatBind parsed;
    BOOST_CHECK(lottery::VerifyHatBind(bind, id, "alice", now, parsed));
    const uint256 claimDigest = XClaimProofDigest("alice", 42, id, "ALICE", expiry, 1);
    CPubKey rec;
    BOOST_CHECK(!rec.RecoverCompact(claimDigest, parsed.sig) || rec != site.GetPubKey());

    std::vector<unsigned char> claimSig;
    BOOST_REQUIRE(site.SignCompact(claimDigest, claimSig));
    std::vector<unsigned char> asBind;
    BOOST_REQUIRE(lottery::BuildHatBindPayload(1, 42, expiry, claimSig, asBind));
    BOOST_CHECK(!lottery::VerifyHatBind(asBind, id, "alice", now, parsed));
}

BOOST_FIXTURE_TEST_CASE(rules_off_matches_a_plain_heartbeat, BindGuard)
{
    CKey user;
    user.MakeNewKey(true);
    BOOST_CHECK(!lottery::HatBindRules());
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(Payout(user), 1700000000, "alice", 0, true));
    lottery::EntrySource src;
    BOOST_CHECK(lottery::GetRegistry().EntrySourceFor("alice", src));
    BOOST_CHECK(src == lottery::EntrySource::Desktop);
}

BOOST_AUTO_TEST_SUITE_END()
