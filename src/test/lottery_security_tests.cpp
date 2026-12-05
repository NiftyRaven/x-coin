// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <test/test_raven.h>
#include <lottery.h>
#include <xlookup.h>
#include <xsession.h>
#include <key.h>
#include <script/standard.h>
#include <consensus/validation.h>
#include <chain.h>
#include <chainparams.h>
#include <miner.h>
#include <validation.h>
#include <utiltime.h>
#include <pow.h>
#include <thread>
#include <atomic>
#include <wallet/wallet.h>
#include <wallet/test/wallet_test_fixture.h>

#include <boost/test/unit_test.hpp>

extern CWallet* pwalletMain;

static CScript P2PKHFromKey(const CKey& key)
{
    return GetScriptForDestination(CKeyID(key.GetPubKey().GetID()));
}

BOOST_FIXTURE_TEST_SUITE(lottery_security_tests, TestingSetup)

BOOST_AUTO_TEST_CASE(allowlist_requires_handle_not_userid_alone)
{
    lottery::GetAllowlist().Reset();
    std::string err;
    BOOST_CHECK(lottery::GetAllowlist().Add("alice", 99, err, false));
    BOOST_CHECK(lottery::GetAllowlist().Contains("alice", 99));
    BOOST_CHECK(lottery::GetAllowlist().Contains("alice", 0));
    BOOST_CHECK(!lottery::GetAllowlist().Contains("alice", 100));
    BOOST_CHECK(!lottery::GetAllowlist().Contains("eve", 99));
    BOOST_CHECK(!lottery::GetAllowlist().Contains("eve", 0));
}

BOOST_AUTO_TEST_CASE(heartbeat_signature_binds_payout_key)
{
    CKey key;
    key.MakeNewKey(true);
    const CScript script = P2PKHFromKey(key);
    const int64_t t = 1'700'000'000;
    std::vector<unsigned char> sig;
    BOOST_CHECK(lottery::SignHeartbeat(key, t, script, "alice", 99, sig, true));
    BOOST_CHECK(lottery::VerifyHeartbeatSig(script, t, "alice", 99, sig, true));
    BOOST_CHECK(lottery::VerifyHeartbeatSig(script, t, "ALICE", 99, sig));
    BOOST_CHECK(!lottery::VerifyHeartbeatSig(script, t, "alice", 99, sig, false));
    BOOST_CHECK(!lottery::VerifyHeartbeatSig(script, t, "alice", 98, sig));
    BOOST_CHECK(!lottery::VerifyHeartbeatSig(script, t + 1, "alice", 99, sig));
    BOOST_CHECK(!lottery::VerifyHeartbeatSig(script, t, "bob", 99, sig));
    std::vector<unsigned char> empty;
    BOOST_CHECK(!lottery::VerifyHeartbeatSig(script, t, "alice", 99, empty));
    std::vector<unsigned char> sigUnverified;
    BOOST_CHECK(lottery::SignHeartbeat(key, t, script, "alice", 99, sigUnverified, false));
    BOOST_CHECK(lottery::VerifyHeartbeatSig(script, t, "alice", 99, sigUnverified, false));
    BOOST_CHECK(!lottery::VerifyHeartbeatSig(script, t, "alice", 99, sigUnverified, true));

    CKey other;
    other.MakeNewKey(true);
    BOOST_CHECK(!lottery::VerifyHeartbeatSig(P2PKHFromKey(other), t, "alice", 99, sig));
}

BOOST_AUTO_TEST_CASE(live_handle_cannot_be_stolen_by_another_script)
{
    lottery::GetAllowlist().Reset();
    lottery::GetRegistry().Reset();
    std::string err;
    BOOST_CHECK(lottery::GetAllowlist().Add("alice", 0, err, false));
    BOOST_CHECK(lottery::GetAllowlist().Add("eve", 0, err, false));

    CKey aliceKey;
    aliceKey.MakeNewKey(true);
    const CScript aliceScript = P2PKHFromKey(aliceKey);
    const int64_t now = 1'800'000'000;
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(aliceScript, now, "alice", 0));

    CKey eveKey;
    eveKey.MakeNewKey(true);
    const CScript eveScript = P2PKHFromKey(eveKey);
    BOOST_CHECK(!lottery::GetRegistry().Heartbeat(eveScript, now + 1, "alice", 0));

    const auto nodes = lottery::GetRegistry().ActiveNodes(now + 1);
    BOOST_REQUIRE_EQUAL(nodes.size(), 1U);
    BOOST_CHECK(nodes[0].script == aliceScript);
    BOOST_CHECK_EQUAL(nodes[0].x.handle, "alice");

    // After TTL the handle can be rebound (first-seen residual; pin closes it).
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(eveScript, now + lottery::HEARTBEAT_TTL_SECONDS + 1,
                                                 "alice", 0));
}

BOOST_AUTO_TEST_CASE(allowlist_pin_rejects_other_payout)
{
    lottery::GetAllowlist().Reset();
    lottery::GetRegistry().Reset();
    CKey aliceKey;
    aliceKey.MakeNewKey(true);
    const CScript aliceScript = P2PKHFromKey(aliceKey);
    std::string err;
    BOOST_CHECK(lottery::GetAllowlist().Add("alice", 0, err, false, aliceScript));
    BOOST_CHECK(lottery::GetAllowlist().PinnedScript("alice") == aliceScript);

    CKey eveKey;
    eveKey.MakeNewKey(true);
    BOOST_CHECK(!lottery::GetRegistry().Heartbeat(P2PKHFromKey(eveKey), 10, "alice", 0));
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(aliceScript, 10, "alice", 0));
}

BOOST_AUTO_TEST_CASE(unverified_heartbeat_has_zero_chance)
{
    lottery::GetAllowlist().Reset();
    lottery::GetRegistry().Reset();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = P2PKHFromKey(key);
    BOOST_CHECK(!lottery::GetRegistry().Heartbeat(script, 10, "ghost", 0, false));
    BOOST_CHECK_EQUAL(lottery::GetRegistry().Count(10), 0U);
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(script, 10, "ghost", 0, true));
    BOOST_CHECK_EQUAL(lottery::GetRegistry().Count(10), 1U);
}

BOOST_AUTO_TEST_CASE(invite_list_cannot_exclude_verified_wallet)
{
    lottery::GetAllowlist().Reset();
    lottery::GetRegistry().Reset();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = P2PKHFromKey(key);
    std::string err;
    BOOST_CHECK(lottery::GetAllowlist().Add("alice", 0, err, false));
    BOOST_CHECK(lottery::GetAllowlist().Allows("ghost", 0));
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(script, 10, "ghost", 0, true));
    BOOST_CHECK_EQUAL(lottery::GetRegistry().Count(10), 1U);
}

BOOST_AUTO_TEST_CASE(slot_seconds_is_sixty_and_compile_time)
{
    BOOST_CHECK_EQUAL(lottery::SLOT_SECONDS, 60);
    BOOST_CHECK_EQUAL(lottery::MAX_FUTURE_SLOTS, 1);
}

BOOST_AUTO_TEST_CASE(block_time_must_sit_in_height_slot)
{
    const int64_t genesis = 1789197360; // frozen main genesis nTime
    const int height = 1;
    const int64_t slotStart = lottery::SlotStartTime(height, genesis);
    const int64_t now = slotStart + 5;
    CValidationState state;

    BOOST_CHECK(lottery::CheckBlockTime(height, slotStart, genesis, now, false, state));
    BOOST_CHECK(lottery::CheckBlockTime(height, slotStart + 59, genesis, now, false, state));

    CValidationState tooOld;
    BOOST_CHECK(!lottery::CheckBlockTime(height, slotStart - 1, genesis, now, false, tooOld));
    BOOST_CHECK_EQUAL(tooOld.GetRejectReason(), "bad-lottery-slot-time");

    CValidationState tooNewSlot;
    BOOST_CHECK(!lottery::CheckBlockTime(height, slotStart + 60, genesis, now, false, tooNewSlot));
    BOOST_CHECK_EQUAL(tooNewSlot.GetRejectReason(), "bad-lottery-slot-time");
}

BOOST_AUTO_TEST_CASE(catchup_template_time_clamps_into_past_slot)
{
    // Mainnet 2026-11-17: tip 94646, seed offline ~16h. The next template must
    // still carry a time inside height 94647's slot, and peers must accept it.
    const int64_t genesis = 1789197360;
    const int height = 94647;
    const int64_t slotStart = lottery::SlotStartTime(height, genesis);
    BOOST_CHECK_EQUAL(slotStart, genesis + (int64_t)height * 60);
    const int64_t wallNow = slotStart + 16 * 3600;
    const int64_t mtp = slotStart - 6 * 60;

    CValidationState unclamped;
    BOOST_CHECK(!lottery::CheckBlockTime(height, wallNow, genesis, wallNow, false, unclamped));
    BOOST_CHECK_EQUAL(unclamped.GetRejectReason(), "bad-lottery-slot-time");

    const int64_t t = lottery::ClampTimeToSlot(height, genesis, wallNow, mtp);
    BOOST_CHECK_EQUAL(t, slotStart + 59);
    BOOST_CHECK(t > mtp);
    CValidationState clamped;
    BOOST_CHECK(lottery::CheckBlockTime(height, t, genesis, wallNow, false, clamped));

    // In real time the clamp is a no-op.
    BOOST_CHECK_EQUAL(lottery::ClampTimeToSlot(height, genesis, slotStart + 7, mtp), slotStart + 7);
}

BOOST_AUTO_TEST_CASE(clock_advance_cannot_mint_many_future_slots)
{
    const int64_t genesis = 1789197360;
    const int64_t now = lottery::SlotStartTime(1, genesis) + 10;
    CValidationState state;
    // Height 3 is two slots ahead of height 1 — rejected.
    const int64_t futureStart = lottery::SlotStartTime(3, genesis);
    BOOST_CHECK(!lottery::CheckBlockTime(3, futureStart, genesis, now, false, state));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "time-too-new");
}

BOOST_AUTO_TEST_CASE(regtest_skips_slot_lock)
{
    CValidationState state;
    BOOST_CHECK(lottery::CheckBlockTime(99, 1, 1789197360, 10, true, state));
}

BOOST_AUTO_TEST_CASE(historical_slot_is_a_function_of_height_not_peer_data)
{
    const int64_t genesis = 1789197360;
    BOOST_CHECK_EQUAL(lottery::SlotFromHeight(1, genesis), lottery::SlotFromTime(genesis) + 1);
    BOOST_CHECK_EQUAL(lottery::SlotStartTime(2, genesis), lottery::SlotStartTime(1, genesis) + lottery::SLOT_SECONDS);
    // Peer messages cannot change SLOT_SECONDS; it is a compile-time constant.
    BOOST_CHECK_EQUAL(lottery::SLOT_SECONDS, 60);
}

BOOST_AUTO_TEST_SUITE_END()

struct LotteryForkTestingSetup : public TestingSetup {
    LotteryForkTestingSetup() : TestingSetup(CBaseChainParams::REGTEST)
    {
        // DisconnectBlock always reads asset undo via passetsdb. Unit
        // TestingSetup never allocated it; a same-height reorg needs it.
        passetsdb = new CAssetsDB(1 << 20, true);
    }
    ~LotteryForkTestingSetup()
    {
        lottery::ResetAttestations();
        lottery::SetAttestorPubForTest(CPubKey());
        lottery::SetAttestorKeyForTest(CKey());
        delete passetsdb;
        passetsdb = nullptr;
    }
};

BOOST_FIXTURE_TEST_SUITE(lottery_fork_tests, LotteryForkTestingSetup)

static CBlock AssembleNextBlock(const CChainParams& chainparams, const CScript& script)
{
    std::unique_ptr<CBlockTemplate> tmpl;
    {
        LOCK(cs_main);
        tmpl = BlockAssembler(chainparams).CreateNewBlock(script);
    }
    BOOST_REQUIRE(tmpl);
    CBlock assembled = tmpl->block;
    unsigned int extraNonce = 0;
    {
        LOCK(cs_main);
        IncrementExtraNonce(&assembled, chainActive.Tip(), extraNonce);
    }
    return assembled;
}

// Returns a copy of `original` that differs only in nNonce and has a smaller hash.
static CBlock SmallerHashCopy(const CBlock& original)
{
    CBlock copy = original;
    do {
        copy.nNonce++;
    } while (!(copy.GetHash() < original.GetHash()));
    return copy;
}

// A then B, same parent, equal work, hash(B) < hash(A): the first-seen tip A stays.
// B is unrequested, so it is not stored or processed.
BOOST_AUTO_TEST_CASE(acceptblock_equal_work_keeps_first_seen_tip)
{
    const CChainParams& chainparams = GetParams();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = P2PKHFromKey(key);
    lottery::GetRegistry().Reset();
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));

    const CBlock blockA = AssembleNextBlock(chainparams, script);
    const CBlock blockB = SmallerHashCopy(blockA);
    BOOST_REQUIRE(blockB.GetHash() < blockA.GetHash());
    BOOST_REQUIRE(blockA.hashPrevBlock == blockB.hashPrevBlock);
    BOOST_REQUIRE(blockA.hashPrevBlock == chainActive.Tip()->GetBlockHash());

    const uint256 hashA = blockA.GetHash();
    const uint256 hashB = blockB.GetHash();

    bool fNew = false;
    BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(blockA), true, &fNew));
    {
        LOCK(cs_main);
        BOOST_REQUIRE(chainActive.Tip()->GetBlockHash() == hashA);
        BOOST_CHECK(GetBlockProof(*chainActive.Tip()) == arith_uint256(1));
    }

    fNew = false;
    BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(blockB), false, &fNew));
    BOOST_CHECK(!fNew);
    {
        LOCK(cs_main);
        BOOST_CHECK(chainActive.Tip()->GetBlockHash() == hashA);
        BOOST_REQUIRE(mapBlockIndex.count(hashB));
        BOOST_CHECK(!(mapBlockIndex[hashB]->nStatus & BLOCK_HAVE_DATA));
        BOOST_CHECK(mapBlockIndex[hashB]->nChainWork == mapBlockIndex[hashA]->nChainWork);
    }

    // Even when the copy is processed (e.g. it was requested), the tip stays.
    fNew = false;
    BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(blockB), true, &fNew));
    {
        LOCK(cs_main);
        BOOST_CHECK(chainActive.Tip()->GetBlockHash() == hashA);
    }
}

// Block producer with attestation required: an equal-work copy of its own block
// that carries the same valid signed commitments does not replace the tip.
BOOST_AUTO_TEST_CASE(attested_producer_keeps_tip_against_equal_work_copy)
{
    const CChainParams& chainparams = GetParams();
    CKey attestor;
    attestor.MakeNewKey(true);
    lottery::ResetAttestations();
    lottery::SetAttestorKeyForTest(attestor);
    lottery::SetAttestorPubForTest(attestor.GetPubKey());
    BOOST_REQUIRE(lottery::RequireXAttestation());
    BOOST_REQUIRE(lottery::IsBakedSeed());

    CKey userKey;
    userKey.MakeNewKey(true);
    const CScript userScript = P2PKHFromKey(userKey);
    const uint160 userId = lottery::IdFromScript(userScript);
    std::vector<unsigned char> stamp;
    BOOST_REQUIRE(lottery::SignAttestation(userId, "alice", stamp));
    lottery::StoreAttestation(userId, "alice", stamp);
    BOOST_REQUIRE(lottery::HasAttestation(userId));
    lottery::GetRegistry().Reset();
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(userScript, GetTime(), "alice", 0, true));

    const CScript producerScript = P2PKHFromKey(attestor);
    const CBlock blockA = AssembleNextBlock(chainparams, producerScript);
    const CBlock blockB = SmallerHashCopy(blockA);
    const uint256 hashA = blockA.GetHash();
    const uint256 hashB = blockB.GetHash();

    int nextHeight = 0;
    uint256 prevHash;
    {
        LOCK(cs_main);
        nextHeight = chainActive.Height() + 1;
        prevHash = chainActive.Tip()->GetBlockHash();
    }
    const CAmount subsidy = GetBlockSubsidy(nextHeight, chainparams.GetConsensus());
    // The copy carries a coinbase that passes the attested lottery checks.
    {
        CValidationState state;
        BOOST_REQUIRE(lottery::CheckLotteryCoinbase(blockB, nextHeight, prevHash,
                                                    chainparams.GenesisBlock().nTime,
                                                    chainparams.GetConsensus().nSubsidyHalvingInterval,
                                                    subsidy, state));
    }

    bool fNew = false;
    BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(blockA), true, &fNew));
    {
        LOCK(cs_main);
        BOOST_REQUIRE(chainActive.Tip()->GetBlockHash() == hashA);
    }

    fNew = false;
    BOOST_CHECK(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(blockB), false, &fNew));
    BOOST_CHECK(!fNew);
    {
        LOCK(cs_main);
        BOOST_CHECK(chainActive.Tip()->GetBlockHash() == hashA);
        BOOST_REQUIRE(mapBlockIndex.count(hashB));
        BOOST_CHECK(!(mapBlockIndex[hashB]->nStatus & BLOCK_HAVE_DATA));
    }

    lottery::ResetAttestations();
    lottery::SetAttestorPubForTest(CPubKey());
    lottery::SetAttestorKeyForTest(CKey());
    BOOST_CHECK(!lottery::RequireXAttestation());
}

// A stored equal-work sibling must not replace the active tip after the block
// index is reloaded from disk.
BOOST_AUTO_TEST_CASE(reload_keeps_tip_over_stored_equal_work_sibling)
{
    const CChainParams& chainparams = GetParams();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = P2PKHFromKey(key);
    lottery::GetRegistry().Reset();
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));

    const CBlock blockA = AssembleNextBlock(chainparams, script);
    const CBlock blockB = SmallerHashCopy(blockA);
    const uint256 hashA = blockA.GetHash();
    const uint256 hashB = blockB.GetHash();

    bool fNew = false;
    BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(blockA), true, &fNew));
    // Force-store the sibling so it is on disk alongside the tip.
    BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(blockB), true, &fNew));
    {
        LOCK(cs_main);
        BOOST_REQUIRE(chainActive.Tip()->GetBlockHash() == hashA);
        BOOST_REQUIRE(mapBlockIndex[hashB]->nStatus & BLOCK_HAVE_DATA);
        BOOST_REQUIRE(mapBlockIndex[hashB]->IsValid(BLOCK_VALID_TRANSACTIONS));
    }

    FlushStateToDisk();
    {
        LOCK(cs_main);
        UnloadBlockIndex();
        BOOST_REQUIRE(LoadBlockIndex(chainparams));
        BOOST_REQUIRE(LoadChainTip(chainparams));
        BOOST_REQUIRE(chainActive.Tip()->GetBlockHash() == hashA);
        // Loaded blocks are id 1; the restored tip is id 0, so a regression
        // of that ranking is caught even when pointer order would keep the tip.
        BOOST_CHECK_EQUAL(chainActive.Tip()->nSequenceId, 0);
        BOOST_CHECK_EQUAL(mapBlockIndex[hashB]->nSequenceId, 1);
        BOOST_CHECK(mapBlockIndex[hashB]->nStatus & BLOCK_HAVE_DATA);
        BOOST_CHECK(mapBlockIndex[hashB]->nChainWork == chainActive.Tip()->nChainWork);
    }
    CValidationState state;
    BOOST_REQUIRE(ActivateBestChain(state, chainparams));
    {
        LOCK(cs_main);
        BOOST_CHECK(chainActive.Tip()->GetBlockHash() == hashA);
        BOOST_CHECK_EQUAL(chainActive.Tip()->nSequenceId, 0);
        BOOST_CHECK_EQUAL(mapBlockIndex[hashB]->nSequenceId, 1);
    }
}

BOOST_AUTO_TEST_CASE(x_lookup_rejects_unverified_handle)
{
    xlookup::ClearLookupMocks();
    xlookup::SetLookupMock("ghost", xlookup::NOT_VERIFIED);
    xlookup::SetLookupMock("nftrvn", xlookup::VERIFIED);
    std::string err;
    BOOST_CHECK_EQUAL(xlookup::LookupHandle("ghost", err), xlookup::NOT_VERIFIED);
    BOOST_CHECK_EQUAL(xlookup::LookupHandle("NFTRVN", err), xlookup::VERIFIED);
    xlookup::ClearLookupMocks();
}

BOOST_AUTO_TEST_CASE(seed_stamp_binds_payout_and_handle)
{
    lottery::ResetAttestations();
    CKey key;
    key.MakeNewKey(true);
    lottery::SetAttestorKeyForTest(key);
    const CScript script = P2PKHFromKey(key);
    const uint160 id = lottery::IdFromScript(script);
    std::vector<unsigned char> sig;
    BOOST_CHECK(lottery::SignAttestation(id, "alice", sig));
    BOOST_CHECK(lottery::VerifyAttestationPub(key.GetPubKey(), id, "alice", sig));
    BOOST_CHECK(!lottery::VerifyAttestationPub(key.GetPubKey(), id, "bob", sig));
    CKey other;
    other.MakeNewKey(true);
    BOOST_CHECK(!lottery::VerifyAttestationPub(other.GetPubKey(), id, "alice", sig));
    lottery::ResetAttestations();
    CKey empty;
    lottery::SetAttestorKeyForTest(empty);
}

BOOST_AUTO_TEST_CASE(baked_seed_produce_does_not_need_session)
{
    BOOST_CHECK(!xsession::SessionIsXVerified());
    BOOST_CHECK(!lottery::GetRegistry().LocalEligible());
    BOOST_CHECK(!lottery::IsBakedSeed());
    BOOST_CHECK(!lottery::MayProduceBlock());

    lottery::SetBakedSeedForTest(true);
    BOOST_CHECK(lottery::IsBakedSeed());
    BOOST_CHECK(!xsession::SessionIsXVerified());
    BOOST_CHECK(!lottery::GetRegistry().LocalEligible());
    BOOST_CHECK(lottery::MayProduceBlock());
    BOOST_CHECK(!lottery::GetRegistry().HeartbeatLocal(10));
    lottery::SetBakedSeedForTest(false);
    BOOST_CHECK(!lottery::IsBakedSeed());
    BOOST_CHECK(!lottery::MayProduceBlock());
}

BOOST_AUTO_TEST_CASE(observer_live_count_includes_nodes_first_seen_this_slot)
{
    lottery::GetRegistry().Reset();
    CKey aliceKey, bobKey;
    aliceKey.MakeNewKey(true);
    bobKey.MakeNewKey(true);
    const int64_t now = GetTime();
    BOOST_REQUIRE(now > lottery::SLOT_SECONDS);
    const int64_t slot = lottery::SlotFromTime(now);
    const int64_t slotStart = slot * lottery::SLOT_SECONDS;
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(P2PKHFromKey(aliceKey), slotStart - 5, "alice", 0, true));
    BOOST_CHECK(lottery::GetRegistry().Heartbeat(P2PKHFromKey(bobKey), now, "bob", 0, true));
    BOOST_CHECK_EQUAL(lottery::GetRegistry().ActiveIdsForSlot(slot).size(), 1U);
    BOOST_CHECK_EQUAL(lottery::GetRegistry().Count(now), 2U);
    BOOST_CHECK_EQUAL(lottery::CountAttestedActive(now), 2U);
}

BOOST_AUTO_TEST_CASE(baked_seed_block_sig_binds_height_and_set)
{
    CKey key;
    key.MakeNewKey(true);
    lottery::SetAttestorKeyForTest(key);
    std::vector<uint160> ids;
    ids.push_back(lottery::IdFromScript(P2PKHFromKey(key)));
    const uint256 prev = uint256S("aa");
    const uint256 d = lottery::SeedBlockDigest(1, prev, ids);
    std::vector<unsigned char> sig;
    BOOST_CHECK(key.SignCompact(d, sig));
    BOOST_CHECK(lottery::VerifySeedBlockSig(key.GetPubKey(), 1, prev, ids, sig));
    BOOST_CHECK(!lottery::VerifySeedBlockSig(key.GetPubKey(), 2, prev, ids, sig));
    CKey other;
    other.MakeNewKey(true);
    BOOST_CHECK(!lottery::VerifySeedBlockSig(other.GetPubKey(), 1, prev, ids, sig));
    CKey empty;
    lottery::SetAttestorKeyForTest(empty);
}

BOOST_AUTO_TEST_SUITE_END()

struct LotteryMainOutageSetup : public TestingSetup {
    LotteryMainOutageSetup() : TestingSetup(CBaseChainParams::MAIN)
    {
        passetsdb = new CAssetsDB(1 << 20, true);
    }
    ~LotteryMainOutageSetup()
    {
        SetMockTime(0);
        lottery::GetRegistry().Reset();
        lottery::ResetAttestations();
        lottery::SetAttestorPubForTest(CPubKey());
        lottery::SetAttestorKeyForTest(CKey());
        lottery::SetBakedSeedForTest(false);
        delete passetsdb;
        passetsdb = nullptr;
    }
};

BOOST_FIXTURE_TEST_SUITE(outage_drill_tests, LotteryMainOutageSetup)

static void MineToTarget(CBlock& block, const Consensus::Params& consensus)
{
    while (!CheckProofOfWork(block.GetHash(), block.nBits, consensus))
        ++block.nNonce;
}

static void ArmSeedProducer(CKey& attestor, CScript& producerScript, CScript& userScript)
{
    attestor.MakeNewKey(true);
    lottery::ResetAttestations();
    lottery::SetAttestorKeyForTest(attestor);
    lottery::SetAttestorPubForTest(attestor.GetPubKey());
    BOOST_REQUIRE(lottery::RequireXAttestation());
    BOOST_REQUIRE(lottery::IsBakedSeed());

    CKey userKey;
    userKey.MakeNewKey(true);
    userScript = P2PKHFromKey(userKey);
    const uint160 userId = lottery::IdFromScript(userScript);
    std::vector<unsigned char> stamp;
    BOOST_REQUIRE(lottery::SignAttestation(userId, "alice", stamp));
    lottery::StoreAttestation(userId, "alice", stamp);
    producerScript = P2PKHFromKey(attestor);
}

static CBlock ProduceNextOrFail(const CChainParams& chainparams, const CScript& script, bool expectOk)
{
    CBlock assembled;
    std::unique_ptr<CBlockTemplate> tmpl;
    try {
        LOCK(cs_main);
        tmpl = BlockAssembler(chainparams).CreateNewBlock(script);
    } catch (const std::exception&) {
        BOOST_REQUIRE(!expectOk);
        return assembled;
    }
    if (!tmpl) {
        BOOST_REQUIRE(!expectOk);
        return assembled;
    }
    BOOST_REQUIRE(expectOk);
    assembled = tmpl->block;
    unsigned int extraNonce = 0;
    {
        LOCK(cs_main);
        IncrementExtraNonce(&assembled, chainActive.Tip(), extraNonce);
    }
    MineToTarget(assembled, chainparams.GetConsensus());
    return assembled;
}

// After a multi-minute gap, an unclamped wall-clock template is rejected
// (the 1.0.28 CreateNewBlock path). The 1.0.29 path clamps into the next
// height's slot, ProcessNewBlock accepts the blocks, and the chain catches
// up to real time without a hand fix. Catch-up pacing is CATCHUP_SPACING_MS.
BOOST_AUTO_TEST_CASE(producer_recovers_after_multi_minute_gap)
{
    BOOST_CHECK_EQUAL(lottery::CATCHUP_SPACING_MS, 2000);

    const CChainParams& chainparams = GetParams();
    BOOST_REQUIRE_EQUAL(chainparams.NetworkIDString(), CBaseChainParams::MAIN);
    BOOST_REQUIRE(!chainparams.MineBlocksOnDemand());

    const int64_t genesis = chainparams.GenesisBlock().nTime;
    CKey attestor;
    CScript producerScript, userScript;
    ArmSeedProducer(attestor, producerScript, userScript);

    // Build three blocks in real time (inside height 1..3 slots).
    for (int h = 1; h <= 3; ++h) {
        SetMockTime(lottery::SlotStartTime(h, genesis) + 10);
        lottery::GetRegistry().Reset();
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(userScript, GetTime(), "alice", 0, true));
        CBlock block = ProduceNextOrFail(chainparams, producerScript, true);
        BOOST_CHECK_EQUAL(block.nTime, GetTime());
        bool fNew = false;
        BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(block), true, &fNew));
        LOCK(cs_main);
        BOOST_REQUIRE_EQUAL(chainActive.Height(), h);
    }

    // Outage: clock jumps five minutes. Next height is 4; wall time is in slot 8.
    const int64_t wallAfterGap = lottery::SlotStartTime(8, genesis) + 10;
    SetMockTime(wallAfterGap);
    lottery::GetRegistry().Reset();
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(userScript, GetTime(), "alice", 0, true));

    CValidationState unclamped;
    BOOST_CHECK(!lottery::CheckBlockTime(4, wallAfterGap, genesis, wallAfterGap, false, unclamped));
    BOOST_CHECK_EQUAL(unclamped.GetRejectReason(), "bad-lottery-slot-time");

    const int startHeight = 3;
    const int catchUpTo = 8;
    for (int h = startHeight + 1; h <= catchUpTo; ++h) {
        lottery::GetRegistry().Reset();
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(userScript, GetTime(), "alice", 0, true));
        CBlock block = ProduceNextOrFail(chainparams, producerScript, true);
        const int64_t slotStart = lottery::SlotStartTime(h, genesis);
        BOOST_CHECK_GE(block.nTime, slotStart);
        BOOST_CHECK_LT(block.nTime, slotStart + lottery::SLOT_SECONDS);
        CValidationState ok;
        BOOST_CHECK(lottery::CheckBlockTime(h, block.nTime, genesis, wallAfterGap, false, ok));
        bool fNew = false;
        BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(block), true, &fNew));
        LOCK(cs_main);
        BOOST_REQUIRE_EQUAL(chainActive.Height(), h);
    }
    {
        LOCK(cs_main);
        BOOST_CHECK_EQUAL(chainActive.Height(), catchUpTo);
    }
}

BOOST_AUTO_TEST_SUITE_END()

// Live ProducerThread outage drill (MAIN params, throwaway test attestor).
// Must fail on 07689146 (stays 1 slot behind) and pass after the latch fix.
struct QaMainWalletSetup : public WalletTestingSetup {
    QaMainWalletSetup() : WalletTestingSetup(CBaseChainParams::MAIN)
    {
        passetsdb = new CAssetsDB(1 << 20, true);
    }
    ~QaMainWalletSetup()
    {
        lottery::StopProducer();
        vpwallets.clear();
        SetMockTime(0);
        lottery::GetRegistry().Reset();
        lottery::ResetAttestations();
        lottery::SetAttestorPubForTest(CPubKey());
        lottery::SetAttestorKeyForTest(CKey());
        delete passetsdb;
        passetsdb = nullptr;
    }
};

BOOST_FIXTURE_TEST_SUITE(qa_outage_live, QaMainWalletSetup)

BOOST_AUTO_TEST_CASE(qa_live_producer_outage)
{
    const CChainParams& chainparams = GetParams();
    BOOST_REQUIRE_EQUAL(chainparams.NetworkIDString(), CBaseChainParams::MAIN);
    BOOST_REQUIRE(!chainparams.MineBlocksOnDemand());
    const int64_t genesis = chainparams.GenesisBlock().nTime;
    const int64_t gapMin = 6;

    CKey attestor;
    attestor.MakeNewKey(true);
    lottery::ResetAttestations();
    lottery::SetAttestorKeyForTest(attestor);
    lottery::SetAttestorPubForTest(attestor.GetPubKey());
    BOOST_REQUIRE(lottery::IsBakedSeed());

    CKey userKey;
    userKey.MakeNewKey(true);
    const CScript userScript = P2PKHFromKey(userKey);
    const uint160 userId = lottery::IdFromScript(userScript);
    std::vector<unsigned char> stamp;
    BOOST_REQUIRE(lottery::SignAttestation(userId, "alice", stamp));
    lottery::StoreAttestation(userId, "alice", stamp);

    BOOST_REQUIRE(pwalletMain);
    vpwallets.push_back(pwalletMain);
    {
        LOCK(pwalletMain->cs_wallet);
        pwalletMain->TopUpKeyPool();
    }
    const CScript producerScript = P2PKHFromKey(attestor);

    for (int h = 1; h <= 3; ++h) {
        SetMockTime(lottery::SlotStartTime(h, genesis) + 10);
        lottery::GetRegistry().Reset();
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(userScript, GetTime(), "alice", 0, true));
        std::unique_ptr<CBlockTemplate> tmpl;
        {
            LOCK(cs_main);
            tmpl = BlockAssembler(chainparams).CreateNewBlock(producerScript);
        }
        BOOST_REQUIRE(tmpl);
        CBlock block = tmpl->block;
        unsigned int extraNonce = 0;
        {
            LOCK(cs_main);
            IncrementExtraNonce(&block, chainActive.Tip(), extraNonce);
        }
        BOOST_REQUIRE(ProcessNewBlock(chainparams, std::make_shared<const CBlock>(block), true, nullptr));
    }

    // Outage of gapMin minutes. Mock time then advances at real speed and
    // the real ProducerThread runs.
    const int64_t mockStart = lottery::SlotStartTime(3, genesis) + 10 + gapMin * 60;
    const int64_t realStart = GetTimeMillis();
    std::atomic<bool> stopClock(false);
    SetMockTime(mockStart);
    std::thread clockThread([&]() {
        while (!stopClock.load()) {
            SetMockTime(mockStart + (GetTimeMillis() - realStart) / 1000);
            MilliSleep(50);
        }
    });
    struct StopLive {
        std::atomic<bool>* stop;
        std::thread* clock;
        ~StopLive()
        {
            lottery::StopProducer();
            stop->store(true);
            if (clock->joinable())
                clock->join();
        }
    } guard{&stopClock, &clockThread};

    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(userScript, GetTime(), "alice", 0, true));
    lottery::StartProducer(chainparams);

    const int64_t limitMs = 120 * 1000;
    int lastH = 3;
    int64_t lastHb = 0;
    int64_t caughtUpMs = -1;
    int rtBlocks = 0;
    int lastBehind = -1;
    std::vector<int> behindHist;
    while (GetTimeMillis() - realStart < limitMs) {
        if (GetTimeMillis() - lastHb > 5000) {
            lottery::GetRegistry().Heartbeat(userScript, GetTime(), "alice", 0, true);
            lastHb = GetTimeMillis();
        }
        int h = 0;
        int64_t blockTime = 0;
        {
            LOCK(cs_main);
            h = chainActive.Height();
            blockTime = chainActive.Tip()->GetBlockTime();
        }
        if (h != lastH) {
            BOOST_REQUIRE_EQUAL(h, lastH + 1);
            const int64_t curSlot = lottery::SlotFromTime(GetTime());
            const int64_t blockSlot = lottery::SlotFromHeight(h, genesis);
            const int behind = (int)(curSlot - blockSlot);
            const int64_t slotStart = lottery::SlotStartTime(h, genesis);
            BOOST_CHECK_GE(blockTime, slotStart);
            BOOST_CHECK_LT(blockTime, slotStart + lottery::SLOT_SECONDS);
            behindHist.push_back(behind);
            lastBehind = behind;
            if (behind == 0 && caughtUpMs < 0)
                caughtUpMs = GetTimeMillis() - realStart;
            if (behind == 0)
                ++rtBlocks;
            lastH = h;
            if (rtBlocks >= 2)
                break;
        }
        MilliSleep(20);
    }

    BOOST_REQUIRE_MESSAGE(caughtUpMs >= 0,
                          "slots_behind never returned to 0 (still "
                          + std::to_string(lastBehind) + " behind, height "
                          + std::to_string(lastH) + ")");
    BOOST_REQUIRE_GE(rtBlocks, 2);
    // After the first real-time block, later blocks must also be real-time.
    bool seenZero = false;
    for (int b : behindHist) {
        if (b == 0)
            seenZero = true;
        if (seenZero)
            BOOST_CHECK_EQUAL(b, 0);
    }
}

BOOST_AUTO_TEST_SUITE_END()
