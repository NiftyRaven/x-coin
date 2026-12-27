// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <lottery.h>
#include <xlookup.h>
#include <chainparams.h>
#include <consensus/consensus.h>
#include <consensus/merkle.h>
#include <consensus/params.h>
#include <consensus/validation.h>
#include <key.h>
#include <miner.h>
#include <pow.h>
#include <script/standard.h>
#include <utiltime.h>
#include <validation.h>

#include <test/test_raven.h>

#include <algorithm>
#include <cstdlib>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(lottery_open_tests, BasicTestingSetup)

static lottery::OpenAccount Account(unsigned n, const std::string& handle, bool verified)
{
    lottery::OpenAccount a;
    a.handle = handle;
    a.verified = verified;
    for (int i = 0; i < 20; i++)
        a.id.begin()[i] = 0;
    a.id.begin()[0] = (unsigned char)n;
    a.id.begin()[1] = (unsigned char)(n >> 8);
    return a;
}

static const lottery::OpenSeat* FindSeat(const lottery::OpenState& state, unsigned n)
{
    for (const auto& s : state.seats) {
        if (s.id.begin()[0] == (unsigned char)n && s.id.begin()[1] == (unsigned char)(n >> 8))
            return &s;
    }
    return nullptr;
}

BOOST_AUTO_TEST_CASE(subsidy_does_not_increase_and_halves_on_the_new_interval)
{
    const auto main = CreateChainParams(CBaseChainParams::MAIN);
    const Consensus::Params& params = main->GetConsensus();
    BOOST_CHECK(!lottery::OpenLotteryActive(149623, params.nOpenLotteryActivationHeight));
    BOOST_CHECK(lottery::OpenLotteryActive(149624, params.nOpenLotteryActivationHeight));
    CAmount prev = GetBlockSubsidy(1, params);
    BOOST_CHECK_EQUAL(prev, 5000 * COIN);
    for (int height = 2; height <= 1051200 * 4; height += 997) {
        const CAmount next = GetBlockSubsidy(height, params);
        BOOST_CHECK(next <= prev);
        prev = next;
    }
    BOOST_CHECK_EQUAL(GetBlockSubsidy(1051200, params), 2500 * COIN);
    BOOST_CHECK_EQUAL(lottery::WinnerCount(1, 1051200), 1);
    BOOST_CHECK_EQUAL(lottery::WinnerCount(1051199, 1051200), 1);
    BOOST_CHECK_EQUAL(lottery::WinnerCount(1051200, 1051200), 2);
    BOOST_CHECK_EQUAL(lottery::WinnerCount(2102400, 1051200), 3);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(40996799, params), 1);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(40996800, params), 0);

    CAmount lifetime = 0;
    const int interval = 1051200;
    for (int era = 0; era < 64; era++) {
        const int start = era == 0 ? 1 : era * interval;
        const int end = (era + 1) * interval;
        const CAmount amt = (5000 * COIN) >> era;
        if (amt == 0)
            break;
        lifetime += amt * (CAmount)(end - start);
    }
    BOOST_CHECK_EQUAL(lifetime, 1051199499986334400LL);

    const auto reg = CreateChainParams(CBaseChainParams::REGTEST);
    BOOST_CHECK_EQUAL(reg->GetConsensus().nOpenLotteryActivationHeight, 120);
    BOOST_CHECK_EQUAL(reg->GetConsensus().nOpenLotteryHalvingInterval, 150);
    const auto test = CreateChainParams(CBaseChainParams::TESTNET);
    BOOST_CHECK_EQUAL(test->GetConsensus().nOpenLotteryActivationHeight, 5000000);
    BOOST_CHECK_EQUAL(test->GetConsensus().nOpenLotteryHalvingInterval, 1051200);
}

BOOST_AUTO_TEST_CASE(unverified_share_burns_and_rolls)
{
    const CAmount share = 1000;
    std::vector<CAmount> pay;
    CAmount potOut = 0;
    CAmount burned = 0;
    lottery::OpenRewardSplit({false}, share, 0, 0, pay, potOut, burned);
    BOOST_CHECK_EQUAL(pay[0], 250);
    BOOST_CHECK_EQUAL(potOut, 100);
    BOOST_CHECK_EQUAL(burned, 650);
    BOOST_CHECK_EQUAL(pay[0] + potOut + burned, share);

    CAmount paidPot = 0;
    CAmount burned2 = 0;
    lottery::OpenRewardSplit({true}, share, 0, potOut, pay, paidPot, burned2);
    BOOST_CHECK_EQUAL(pay[0], share + potOut);
    BOOST_CHECK_EQUAL(paidPot, 0);
    BOOST_CHECK_EQUAL(burned2, 0);

    lottery::OpenRewardSplit({true, true}, 0, 0, 101, pay, potOut, burned);
    BOOST_CHECK_EQUAL(pay[0], 51);
    BOOST_CHECK_EQUAL(pay[1], 50);
    BOOST_CHECK_EQUAL(potOut, 0);

    lottery::OpenRewardSplit({false}, share, 7, 0, pay, potOut, burned);
    BOOST_CHECK_EQUAL(pay[0], 250 + 7);
    BOOST_CHECK_EQUAL(potOut, 100);
    BOOST_CHECK_EQUAL(burned, 650);

    lottery::OpenRewardSplit({false, false}, 0, 0, 40, pay, potOut, burned);
    BOOST_CHECK_EQUAL(pay[0], 0);
    BOOST_CHECK_EQUAL(pay[1], 0);
    BOOST_CHECK_EQUAL(potOut, 40);
}

BOOST_AUTO_TEST_CASE(verified_seats_are_uncapped_and_unverified_fill_a_quarter)
{
    lottery::OpenState parent;
    std::vector<lottery::OpenAccount> admitted;
    admitted.push_back(Account(1, "vera", true));
    admitted.push_back(Account(2, "una", false));
    admitted.push_back(Account(3, "unb", false));
    lottery::OpenState next;
    BOOST_CHECK(lottery::BuildOpenState(parent, 10, admitted, next));
    BOOST_CHECK_EQUAL(next.seats.size(), 1U);
    BOOST_CHECK(FindSeat(next, 1));
    BOOST_CHECK_EQUAL(next.line.size(), 2U);

    admitted.clear();
    admitted.push_back(Account(4, "verb", true));
    admitted.push_back(Account(5, "verc", true));
    lottery::OpenState grown;
    BOOST_CHECK(lottery::BuildOpenState(next, 11, admitted, grown));
    BOOST_CHECK_EQUAL(grown.seats.size(), 4U);
    BOOST_CHECK(FindSeat(grown, 2));
    BOOST_CHECK(!FindSeat(grown, 3));
    BOOST_CHECK_EQUAL(grown.line.size(), 1U);
    BOOST_CHECK(lottery::OpenStateMatches(next, 11, grown));
}

BOOST_AUTO_TEST_CASE(full_quarter_replaces_the_longest_held_unverified_seat)
{
    lottery::OpenState parent;
    std::vector<lottery::OpenAccount> admitted;
    admitted.push_back(Account(1, "vera", true));
    admitted.push_back(Account(2, "verb", true));
    admitted.push_back(Account(3, "verc", true));
    admitted.push_back(Account(10, "old", false));
    lottery::OpenState seated;
    BOOST_CHECK(lottery::BuildOpenState(parent, 100, admitted, seated));
    BOOST_REQUIRE(FindSeat(seated, 10));
    BOOST_CHECK_EQUAL(FindSeat(seated, 10)->seatedAt, 100);

    admitted.clear();
    admitted.push_back(Account(11, "wait", false));
    lottery::OpenState held;
    BOOST_CHECK(lottery::BuildOpenState(seated, 159, admitted, held));
    BOOST_CHECK(FindSeat(held, 10));
    BOOST_CHECK(!FindSeat(held, 11));
    BOOST_CHECK_EQUAL(held.line.size(), 1U);

    lottery::OpenState replaced;
    BOOST_CHECK(lottery::BuildOpenState(seated, 160, admitted, replaced));
    BOOST_CHECK(!FindSeat(replaced, 10));
    BOOST_REQUIRE(FindSeat(replaced, 11));
    BOOST_CHECK_EQUAL(FindSeat(replaced, 11)->seatedAt, 160);
    BOOST_CHECK_EQUAL(replaced.line.size(), 1U);
    BOOST_CHECK_EQUAL(replaced.line[0].handle, "old");
    BOOST_CHECK(lottery::OpenStateMatches(seated, 160, replaced));

    for (auto& s : seated.seats)
        s.lastHeard = 159;
    for (auto& s : seated.line)
        s.lastHeard = 159;
    BOOST_CHECK(lottery::BuildOpenState(seated, 160, admitted, replaced));
    lottery::OpenState dropped = replaced;
    dropped.seats.erase(dropped.seats.begin());
    BOOST_CHECK(!lottery::OpenStateMatches(seated, 160, dropped));
}

BOOST_AUTO_TEST_CASE(silence_drop_needs_an_old_last_heard)
{
    lottery::OpenState parent;
    lottery::OpenSeat vera;
    vera.id = Account(1, "vera", true).id;
    vera.handle = "vera";
    vera.verified = true;
    vera.seatedAt = 1;
    vera.lastHeard = 159;
    parent.seats.push_back(vera);
    lottery::OpenState gone;
    BOOST_CHECK(!lottery::OpenStateMatches(parent, 160, gone));
    parent.seats[0].lastHeard = 160 - lottery::SeatSilenceBlocks();
    BOOST_CHECK(lottery::OpenStateMatches(parent, 160, gone));
    BOOST_CHECK_EQUAL(lottery::SeatSilenceBlocks(), (int)(lottery::SEAT_SILENCE_SECONDS / lottery::SLOT_SECONDS));
}

BOOST_AUTO_TEST_CASE(replacement_tie_goes_to_the_smaller_id)
{
    lottery::OpenState parent;
    lottery::OpenSeat a;
    a.id = Account(2, "ua", false).id;
    a.handle = "ua";
    a.verified = false;
    a.seatedAt = 50;
    lottery::OpenSeat b = a;
    b.id = Account(1, "ub", false).id;
    b.handle = "ub";
    lottery::OpenSeat v = a;
    v.id = Account(9, "vera", true).id;
    v.handle = "vera";
    v.verified = true;
    v.seatedAt = 1;
    parent.seats = {b, a, v};
    std::sort(parent.seats.begin(), parent.seats.end(), [](const lottery::OpenSeat& x, const lottery::OpenSeat& y) {
        return x.id < y.id;
    });
    // Three verified would be required for two unverified. Add two more verified so the quarter can hold both.
    for (unsigned n = 4; n <= 8; n++) {
        lottery::OpenSeat extra = v;
        extra.id = Account(n, std::string("v") + char('a' + (n - 4)), true).id;
        extra.handle = std::string("v") + char('a' + (n - 4));
        parent.seats.push_back(extra);
    }
    std::sort(parent.seats.begin(), parent.seats.end(), [](const lottery::OpenSeat& x, const lottery::OpenSeat& y) {
        return x.id < y.id;
    });

    std::vector<lottery::OpenAccount> admitted;
    admitted.push_back(Account(12, "next", false));
    lottery::OpenState next;
    BOOST_CHECK(lottery::BuildOpenState(parent, 110, admitted, next));
    BOOST_CHECK(FindSeat(next, 2));
    BOOST_CHECK(!FindSeat(next, 1));
    BOOST_CHECK_EQUAL(next.line.back().handle, "ub");
}

BOOST_AUTO_TEST_CASE(unverified_account_can_be_promoted_to_verified)
{
    lottery::OpenState parent;
    lottery::OpenSeat vera;
    vera.id = Account(1, "vera", true).id;
    vera.handle = "vera";
    vera.verified = true;
    vera.seatedAt = 5;
    lottery::OpenSeat waiting = vera;
    waiting.id = Account(2, "una", false).id;
    waiting.handle = "una";
    waiting.verified = false;
    waiting.seatedAt = 0;
    parent.seats.push_back(vera);
    parent.line.push_back(waiting);

    lottery::OpenState promoted;
    BOOST_CHECK(lottery::BuildOpenState(parent, 40, {Account(2, "una", true)}, promoted));
    BOOST_REQUIRE(FindSeat(promoted, 2));
    BOOST_CHECK(FindSeat(promoted, 2)->verified);
    BOOST_CHECK_EQUAL(FindSeat(promoted, 2)->seatedAt, 40);
    BOOST_CHECK(promoted.line.empty());
    BOOST_CHECK(lottery::OpenStateMatches(parent, 40, promoted));

    lottery::OpenSeat seatedU = waiting;
    seatedU.seatedAt = 8;
    lottery::OpenSeat verb = vera;
    verb.id = Account(3, "verb", true).id;
    verb.handle = "verb";
    lottery::OpenSeat verc = vera;
    verc.id = Account(4, "verc", true).id;
    verc.handle = "verc";
    parent.line.clear();
    parent.seats = {vera, verb, verc, seatedU};
    lottery::OpenState fromSeat;
    BOOST_CHECK(lottery::BuildOpenState(parent, 40, {Account(2, "una", true)}, fromSeat));
    BOOST_REQUIRE(FindSeat(fromSeat, 2));
    BOOST_CHECK(FindSeat(fromSeat, 2)->verified);
    BOOST_CHECK_EQUAL(FindSeat(fromSeat, 2)->seatedAt, 40);
    BOOST_CHECK(lottery::OpenStateMatches(parent, 40, fromSeat));
}

BOOST_AUTO_TEST_CASE(eligibility_requires_thirty_days_and_ten_followers)
{
    const int64_t now = 1'700'000'000;
    BOOST_CHECK(lottery::PassesOpenEligibility(now - lottery::OPEN_LOTTERY_MIN_ACCOUNT_AGE, 10, now));
    BOOST_CHECK(!lottery::PassesOpenEligibility(now - lottery::OPEN_LOTTERY_MIN_ACCOUNT_AGE + 1, 10, now));
    BOOST_CHECK(!lottery::PassesOpenEligibility(now - lottery::OPEN_LOTTERY_MIN_ACCOUNT_AGE, 9, now));
    BOOST_CHECK(!lottery::PassesOpenEligibility(0, 10, now));
}

BOOST_AUTO_TEST_CASE(legacy_active_set_cap_stays)
{
    std::vector<uint160> ids(1025);
    for (size_t i = 0; i < ids.size(); i++) {
        ids[i].begin()[0] = (unsigned char)(i + 1);
        ids[i].begin()[1] = (unsigned char)((i + 1) >> 8);
    }
    std::sort(ids.begin(), ids.end());
    const CScript script = lottery::MakeActiveSetCommitment(ids);
    std::vector<uint160> parsed;
    BOOST_CHECK(!lottery::ParseActiveSetCommitment(script, parsed));
    ids.resize(2);
    std::sort(ids.begin(), ids.end());
    BOOST_CHECK(lottery::ParseActiveSetCommitment(lottery::MakeActiveSetCommitment(ids), parsed));
    BOOST_CHECK_EQUAL(parsed.size(), 2U);
}

BOOST_AUTO_TEST_SUITE_END()

struct OpenLotteryChainSetup : public TestingSetup {
    OpenLotteryChainSetup() : TestingSetup(CBaseChainParams::REGTEST)
    {
        passetsdb = new CAssetsDB(1 << 20, true);
    }
    ~OpenLotteryChainSetup()
    {
        unsetenv("XCOIN_X_BEARER");
        xlookup::ClearLookupMocks();
        lottery::GetRegistry().Reset();
        lottery::ResetAttestations();
        lottery::SetAttestorPubForTest(CPubKey());
        lottery::SetAttestorKeyForTest(CKey());
        lottery::ResetHatBind();
        SetMockTime(0);
        delete passetsdb;
        passetsdb = nullptr;
    }
};

static CScript PayoutScript(const CKey& key)
{
    return GetScriptForDestination(CKeyID(key.GetPubKey().GetID()));
}

static void Retarget(CBlock& block, const CChainParams& params)
{
    block.hashMerkleRoot = BlockMerkleRoot(block);
    block.nNonce = 0;
    while (!CheckProofOfWork(block.GetHash(), block.nBits, params.GetConsensus()))
        ++block.nNonce;
}

static CBlock NextBlock(const CChainParams& params, const CScript& coinbase)
{
    std::unique_ptr<CBlockTemplate> tmpl;
    {
        LOCK(cs_main);
        tmpl = BlockAssembler(params).CreateNewBlock(coinbase);
    }
    BOOST_REQUIRE(tmpl);
    return tmpl->block;
}

/** Put the mock clock inside the next height's slot so the producer is not catching up. */
static void AlignSlot(const CChainParams& params, int extra)
{
    int height;
    {
        LOCK(cs_main);
        height = chainActive.Height() + 1;
    }
    SetMockTime(lottery::SlotStartTime(height, params.GenesisBlock().nTime) + extra);
}

static uint256 Submit(const CChainParams& params, CBlock block, bool& onTip)
{
    Retarget(block, params);
    bool fNew = false;
    ProcessNewBlock(params, std::make_shared<const CBlock>(block), true, &fNew);
    const uint256 hash = block.GetHash();
    LOCK(cs_main);
    BlockMap::iterator it = mapBlockIndex.find(hash);
    onTip = it != mapBlockIndex.end() && chainActive.Contains(it->second);
    return hash;
}

static CScript FakePot(CAmount pot)
{
    std::vector<unsigned char> data;
    data.push_back('X');
    data.push_back('H');
    data.push_back('B');
    data.push_back('2');
    data.insert(data.end(), 32, 0);
    for (int i = 0; i < 8; i++)
        data.push_back((pot >> (8 * i)) & 0xff);
    return CScript() << OP_RETURN << data;
}

BOOST_FIXTURE_TEST_SUITE(lottery_open_chain_tests, OpenLotteryChainSetup)

BOOST_AUTO_TEST_CASE(burn_and_pot_cannot_be_minted_and_preactivation_pot_is_ignored)
{
    const CChainParams& params = GetParams();
    BOOST_REQUIRE_EQUAL(params.GetConsensus().nOpenLotteryActivationHeight, 120);
    CKey key;
    key.MakeNewKey(true);
    const CScript script = PayoutScript(key);
    const CAmount fakePot = 50 * COIN;

    for (int h = 1; h <= 118; h++) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, script), onTip);
        BOOST_REQUIRE(onTip);
    }
    {
        LOCK(cs_main);
        BOOST_REQUIRE_EQUAL(chainActive.Height(), 118);
    }

    CBlock parent = NextBlock(params, script);
    CMutableTransaction parentTx(*parent.vtx[0]);
    parentTx.vout.push_back(CTxOut(0, FakePot(fakePot)));
    parent.vtx[0] = MakeTransactionRef(std::move(parentTx));
    bool onTip = false;
    Submit(params, parent, onTip);
    BOOST_REQUIRE(onTip);
    {
        LOCK(cs_main);
        BOOST_REQUIRE_EQUAL(chainActive.Height(), 119);
    }

    CBlock activation = NextBlock(params, script);
    CBlock overInherited = activation;
    CMutableTransaction overTx(*overInherited.vtx[0]);
    overTx.vout[0].nValue += fakePot;
    overInherited.vtx[0] = MakeTransactionRef(std::move(overTx));
    uint256 rejected = Submit(params, overInherited, onTip);
    BOOST_CHECK(!onTip);
    {
        LOCK(cs_main);
        BOOST_CHECK_EQUAL(chainActive.Height(), 119);
        BlockMap::iterator it = mapBlockIndex.find(rejected);
        BOOST_REQUIRE(it != mapBlockIndex.end());
        BOOST_CHECK(it->second->nStatus & BLOCK_FAILED_VALID);
    }
    Submit(params, activation, onTip);
    BOOST_REQUIRE(onTip);

    CBlock honest = NextBlock(params, script);
    CBlock overpay = honest;
    CMutableTransaction payTx(*overpay.vtx[0]);
    payTx.vout[0].nValue += COIN;
    overpay.vtx[0] = MakeTransactionRef(std::move(payTx));
    rejected = Submit(params, overpay, onTip);
    BOOST_CHECK(!onTip);
    {
        LOCK(cs_main);
        BlockMap::iterator it = mapBlockIndex.find(rejected);
        BOOST_REQUIRE(it != mapBlockIndex.end());
        BOOST_CHECK(it->second->nStatus & BLOCK_FAILED_VALID);
    }
    Submit(params, honest, onTip);
    BOOST_REQUIRE(onTip);

    CKey bob, carol, dave;
    bob.MakeNewKey(true);
    carol.MakeNewKey(true);
    dave.MakeNewKey(true);
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(bob), GetTime(), "bob", 0, true));
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(carol), GetTime(), "carol", 0, true));
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(dave), GetTime(), "dave", 0, false));

    bool sawRolledPot = false;
    for (int i = 0; i < 40 && !sawRolledPot; i++) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
        CBlock block = NextBlock(params, script);
        lottery::OpenState state;
        BOOST_REQUIRE(lottery::ParseOpenState(block, state));
        if (state.pot > 0) {
            CBlock both = block;
            CMutableTransaction tx(*both.vtx[0]);
            tx.vout[0].nValue += state.pot;
            both.vtx[0] = MakeTransactionRef(std::move(tx));
            bool paidAndCarried = true;
            uint256 hash = Submit(params, both, paidAndCarried);
            BOOST_CHECK(!paidAndCarried);
            {
                LOCK(cs_main);
                BlockMap::iterator it = mapBlockIndex.find(hash);
                BOOST_REQUIRE(it != mapBlockIndex.end());
                BOOST_CHECK(it->second->nStatus & BLOCK_FAILED_VALID);
            }
            sawRolledPot = true;
            break;
        }
        bool extended = false;
        Submit(params, block, extended);
        BOOST_REQUIRE(extended);
    }
    BOOST_CHECK(sawRolledPot);
}

BOOST_AUTO_TEST_CASE(mutated_seat_witness_does_not_burn_the_block)
{
    const CChainParams& params = GetParams();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = PayoutScript(key);
    const int activation = params.GetConsensus().nOpenLotteryActivationHeight;
    while (chainActive.Height() < activation) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, script), onTip);
        BOOST_REQUIRE(onTip);
    }

    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
    CBlock good = NextBlock(params, script);
    Retarget(good, params);
    CBlock bad = good;
    CMutableTransaction tx(*bad.vtx[0]);
    BOOST_REQUIRE(tx.vin[0].scriptWitness.stack.size() > 1);
    BOOST_REQUIRE(!tx.vin[0].scriptWitness.stack[1].empty());
    tx.vin[0].scriptWitness.stack[1][0] ^= 0x01;
    bad.vtx[0] = MakeTransactionRef(std::move(tx));
    BOOST_CHECK(bad.GetHash() == good.GetHash());
    bool fNew = false;
    BOOST_CHECK(!ProcessNewBlock(params, std::make_shared<const CBlock>(bad), true, &fNew));
    {
        LOCK(cs_main);
        BlockMap::iterator it = mapBlockIndex.find(good.GetHash());
        BOOST_REQUIRE(it != mapBlockIndex.end());
        BOOST_CHECK((it->second->nStatus & BLOCK_FAILED_VALID) == 0);
    }
    fNew = false;
    BOOST_CHECK(ProcessNewBlock(params, std::make_shared<const CBlock>(good), true, &fNew));
    {
        LOCK(cs_main);
        BOOST_CHECK(chainActive.Tip()->GetBlockHash() == good.GetHash());
    }

    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
    CBlock honest = NextBlock(params, script);
    Retarget(honest, params);
    CBlock padded = honest;
    CMutableTransaction padTx(*padded.vtx[0]);
    const std::vector<unsigned char> chunk(520, 0xab);
    const int extra = (int)(MAX_BLOCK_WEIGHT_OPEN_LOTTERY / 520) + 8;
    for (int i = 0; i < extra; i++)
        padTx.vin[0].scriptWitness.stack.push_back(chunk);
    padded.vtx[0] = MakeTransactionRef(std::move(padTx));
    BOOST_REQUIRE(GetBlockWeight(padded) > MAX_BLOCK_WEIGHT_OPEN_LOTTERY);
    BOOST_CHECK(padded.GetHash() == honest.GetHash());
    fNew = false;
    BOOST_CHECK(!ProcessNewBlock(params, std::make_shared<const CBlock>(padded), true, &fNew));
    {
        LOCK(cs_main);
        BlockMap::iterator it = mapBlockIndex.find(honest.GetHash());
        BOOST_REQUIRE(it != mapBlockIndex.end());
        BOOST_CHECK((it->second->nStatus & BLOCK_FAILED_VALID) == 0);
    }
    fNew = false;
    BOOST_CHECK(ProcessNewBlock(params, std::make_shared<const CBlock>(honest), true, &fNew));
    {
        LOCK(cs_main);
        BOOST_CHECK(chainActive.Tip()->GetBlockHash() == honest.GetHash());
    }
}

static bool SeatHandle(const CBlock& block, const std::string& handle)
{
    lottery::OpenState state;
    if (!lottery::ParseOpenState(block, state))
        return false;
    for (const auto& s : state.seats) {
        if (s.handle == handle)
            return true;
    }
    for (const auto& s : state.line) {
        if (s.handle == handle)
            return true;
    }
    return false;
}

BOOST_AUTO_TEST_CASE(silent_seat_drops_after_grace_and_can_return)
{
    const CChainParams& params = GetParams();
    CKey aliceKey;
    aliceKey.MakeNewKey(true);
    CKey bobKey;
    bobKey.MakeNewKey(true);
    const CScript alice = PayoutScript(aliceKey);
    const CScript bob = PayoutScript(bobKey);
    const int activation = params.GetConsensus().nOpenLotteryActivationHeight;
    AlignSlot(params, 1);
    lottery::SetProducerStartForTest(GetTime() - 1000);
    CBlock seated;
    while (chainActive.Height() < activation) {
        AlignSlot(params, 1);
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(alice, GetTime(), "alice", 0, true));
        bool onTip = false;
        seated = NextBlock(params, alice);
        Submit(params, seated, onTip);
        BOOST_REQUIRE(onTip);
    }
    BOOST_CHECK(SeatHandle(seated, "alice"));

    AlignSlot(params, 1);
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(bob, GetTime(), "bob", 0, true));
    CBlock held = NextBlock(params, alice);
    bool onTip = false;
    Submit(params, held, onTip);
    BOOST_REQUIRE(onTip);
    BOOST_CHECK(SeatHandle(held, "alice"));
    BOOST_CHECK(SeatHandle(held, "bob"));

    // The receipt window is 180s, so three slot-aligned blocks still count as heard
    // and move lastHeard. Silence is then 600s of block time after that bump.
    CBlock dropped;
    for (int i = 0; i < 2 + lottery::SeatSilenceBlocks(); i++) {
        AlignSlot(params, 1);
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(bob, GetTime(), "bob", 0, true));
        dropped = NextBlock(params, alice);
        Submit(params, dropped, onTip);
        BOOST_REQUIRE(onTip);
    }
    BOOST_CHECK(!SeatHandle(dropped, "alice"));
    BOOST_CHECK(SeatHandle(dropped, "bob"));

    AlignSlot(params, 1);
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(alice, GetTime(), "alice", 0, true));
    CBlock back = NextBlock(params, alice);
    Submit(params, back, onTip);
    BOOST_REQUIRE(onTip);
    BOOST_CHECK(SeatHandle(back, "alice"));
    SetMockTime(0);
}

BOOST_AUTO_TEST_CASE(restart_right_after_activation_keeps_three_verified_seats)
{
    const CChainParams& params = GetParams();
    CKey producer;
    producer.MakeNewKey(true);
    const CScript producerScript = PayoutScript(producer);
    const int activation = params.GetConsensus().nOpenLotteryActivationHeight;
    while (chainActive.Height() < activation - 1) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(producerScript, GetTime(), "miner", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, producerScript), onTip);
        BOOST_REQUIRE(onTip);
    }
    CKey va, vb, vc;
    va.MakeNewKey(true);
    vb.MakeNewKey(true);
    vc.MakeNewKey(true);
    const int64_t now = GetTime();
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(va), now, "va", 0, true));
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(vb), now, "vb", 0, true));
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(vc), now, "vc", 0, true));
    bool onTip = false;
    CBlock seated = NextBlock(params, producerScript);
    Submit(params, seated, onTip);
    BOOST_REQUIRE(onTip);
    BOOST_CHECK(SeatHandle(seated, "va"));
    BOOST_CHECK(SeatHandle(seated, "vb"));
    BOOST_CHECK(SeatHandle(seated, "vc"));
    lottery::GetRegistry().Reset();
    CBlock next = NextBlock(params, producerScript);
    Submit(params, next, onTip);
    BOOST_REQUIRE(onTip);
    BOOST_CHECK(SeatHandle(next, "va"));
    BOOST_CHECK(SeatHandle(next, "vb"));
    BOOST_CHECK(SeatHandle(next, "vc"));
}

BOOST_AUTO_TEST_CASE(restart_keeps_seats_until_last_heard_ages_out)
{
    const CChainParams& params = GetParams();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = PayoutScript(key);
    const int activation = params.GetConsensus().nOpenLotteryActivationHeight;
    AlignSlot(params, 1);
    lottery::SetProducerStartForTest(GetTime() - 1000);
    CBlock seated;
    while (chainActive.Height() < activation) {
        AlignSlot(params, 1);
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
        bool onTip = false;
        seated = NextBlock(params, script);
        Submit(params, seated, onTip);
        BOOST_REQUIRE(onTip);
    }
    BOOST_CHECK(SeatHandle(seated, "alice"));
    CKey bobKey;
    bobKey.MakeNewKey(true);
    const CScript bob = PayoutScript(bobKey);
    lottery::GetRegistry().Reset();
    AlignSlot(params, 1);
    bool onTip = false;
    CBlock next = NextBlock(params, script);
    Submit(params, next, onTip);
    BOOST_REQUIRE(onTip);
    BOOST_CHECK(SeatHandle(next, "alice"));
    CBlock dropped;
    for (int i = 0; i < lottery::SeatSilenceBlocks() - 1; i++) {
        AlignSlot(params, 1);
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(bob, GetTime(), "bob", 0, true));
        dropped = NextBlock(params, script);
        Submit(params, dropped, onTip);
        BOOST_REQUIRE(onTip);
    }
    BOOST_CHECK(!SeatHandle(dropped, "alice"));
    BOOST_CHECK(SeatHandle(dropped, "bob"));
    SetMockTime(0);
}

BOOST_AUTO_TEST_CASE(twelve_catchup_blocks_after_reset_keep_seats)
{
    const CChainParams& params = GetParams();
    CKey producer;
    producer.MakeNewKey(true);
    const CScript producerScript = PayoutScript(producer);
    const int activation = params.GetConsensus().nOpenLotteryActivationHeight;
    AlignSlot(params, 1);
    lottery::SetProducerStartForTest(GetTime() - 1000);
    while (chainActive.Height() < activation - 1) {
        AlignSlot(params, 1);
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(producerScript, GetTime(), "miner", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, producerScript), onTip);
        BOOST_REQUIRE(onTip);
    }
    CKey va, vb, vc;
    va.MakeNewKey(true);
    vb.MakeNewKey(true);
    vc.MakeNewKey(true);
    AlignSlot(params, 1);
    const int64_t seatedAt = GetTime();
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(va), seatedAt, "va", 0, true));
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(vb), seatedAt, "vb", 0, true));
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(PayoutScript(vc), seatedAt, "vc", 0, true));
    bool onTip = false;
    CBlock seated = NextBlock(params, producerScript);
    Submit(params, seated, onTip);
    BOOST_REQUIRE(onTip);
    lottery::GetRegistry().Reset();
    AlignSlot(params, 3600);
    lottery::SetProducerStartForTest(GetTime() - 1000);
    CBlock block;
    for (int i = 0; i < 12; i++) {
        SetMockTime(GetTime() + 2);
        block = NextBlock(params, producerScript);
        Submit(params, block, onTip);
        BOOST_REQUIRE(onTip);
        BOOST_CHECK(SeatHandle(block, "va"));
        BOOST_CHECK(SeatHandle(block, "vb"));
        BOOST_CHECK(SeatHandle(block, "vc"));
    }
    SetMockTime(0);
}

BOOST_AUTO_TEST_CASE(slow_clock_heartbeat_keeps_the_seat)
{
    const CChainParams& params = GetParams();
    CKey aliceKey;
    aliceKey.MakeNewKey(true);
    const CScript alice = PayoutScript(aliceKey);
    const int activation = params.GetConsensus().nOpenLotteryActivationHeight;
    AlignSlot(params, 1);
    lottery::SetProducerStartForTest(GetTime() - 1000);
    while (chainActive.Height() < activation) {
        AlignSlot(params, 1);
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(alice, GetTime(), "alice", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, alice), onTip);
        BOOST_REQUIRE(onTip);
    }
    bool onTip = false;
    for (int i = 0; i < lottery::SeatSilenceBlocks(); i++) {
        AlignSlot(params, 1);
        const int64_t now = GetTime();
        const int64_t signedTime = now - 120;
        std::vector<unsigned char> sig;
        BOOST_REQUIRE(lottery::SignHeartbeat(aliceKey, signedTime, alice, "alice", 0, sig, true));
        BOOST_CHECK(lottery::SubmitHeartbeat(alice, signedTime, "alice", 0, true, sig, {},
                                             lottery::EntrySource::Desktop, false) == lottery::HbStatus::Ok);
        BOOST_CHECK(lottery::GetRegistry().Heard(lottery::IdFromScript(alice), "alice", now, 0));
        CBlock block = NextBlock(params, alice);
        Submit(params, block, onTip);
        BOOST_REQUIRE(onTip);
        BOOST_CHECK(SeatHandle(block, "alice"));
    }
    SetMockTime(0);
}

BOOST_AUTO_TEST_CASE(renamed_handle_does_not_stop_block_production)
{
    const CChainParams& params = GetParams();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = PayoutScript(key);
    const int activation = params.GetConsensus().nOpenLotteryActivationHeight;
    while (chainActive.Height() < activation) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, script), onTip);
        BOOST_REQUIRE(onTip);
    }
    const int64_t later = GetTime() + lottery::HEARTBEAT_TTL_SECONDS + 5;
    SetMockTime(later);
    const bool renamed = lottery::GetRegistry().Heartbeat(script, later, "renamed", 0, true);
    SetMockTime(0);
    BOOST_REQUIRE(renamed);
    bool built = false;
    Submit(params, NextBlock(params, script), built);
    BOOST_CHECK(built);
}

BOOST_AUTO_TEST_CASE(rejected_open_lottery_block_is_reconsidered)
{
    const CChainParams& params = GetParams();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = PayoutScript(key);
    while (chainActive.Height() < params.GetConsensus().nOpenLotteryActivationHeight) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, script), onTip);
        BOOST_REQUIRE(onTip);
    }
    uint256 parent;
    uint256 tip;
    {
        LOCK(cs_main);
        parent = chainActive.Tip()->GetBlockHash();
    }
    bool onTip = false;
    BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
    tip = Submit(params, NextBlock(params, script), onTip);
    BOOST_REQUIRE(onTip);
    {
        LOCK(cs_main);
        CValidationState state;
        BOOST_CHECK(InvalidateBlock(state, params, mapBlockIndex[parent]));
        BOOST_CHECK(chainActive.Tip()->GetBlockHash() != parent);
        // Simulate a first-connect rejection: never reached full validation.
        mapBlockIndex[parent]->nStatus = (mapBlockIndex[parent]->nStatus & ~BLOCK_VALID_MASK) | BLOCK_VALID_CHAIN;
        BOOST_CHECK(mapBlockIndex[tip]->nStatus & BLOCK_FAILED_CHILD);
    }
    BOOST_CHECK(RecoverRejectedOpenLotteryBlocks());
    CValidationState state;
    ActivateBestChain(state, params);
    LOCK(cs_main);
    BOOST_CHECK(chainActive.Tip()->GetBlockHash() == tip);
    BOOST_CHECK((mapBlockIndex[parent]->nStatus & BLOCK_FAILED_VALID) == 0);
    BOOST_CHECK((mapBlockIndex[tip]->nStatus & BLOCK_FAILED_CHILD) == 0);
    BOOST_CHECK(lottery::ConsumeOpenLotteryBanClear());
}

BOOST_AUTO_TEST_CASE(invalidateblock_is_kept_across_lottery_recovery)
{
    const CChainParams& params = GetParams();
    CKey key;
    key.MakeNewKey(true);
    const CScript script = PayoutScript(key);
    while (chainActive.Height() < params.GetConsensus().nOpenLotteryActivationHeight) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(script, GetTime(), "alice", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, script), onTip);
        BOOST_REQUIRE(onTip);
    }
    uint256 tip;
    uint256 parent;
    {
        LOCK(cs_main);
        tip = chainActive.Tip()->GetBlockHash();
        parent = chainActive.Tip()->pprev->GetBlockHash();
        CValidationState state;
        BOOST_CHECK(InvalidateBlock(state, params, chainActive.Tip()));
        BOOST_CHECK(chainActive.Tip()->GetBlockHash() == parent);
        BOOST_CHECK(mapBlockIndex[tip]->nStatus & BLOCK_FAILED_VALID);
        BOOST_CHECK((mapBlockIndex[tip]->nStatus & BLOCK_VALID_MASK) >= BLOCK_VALID_SCRIPTS);
    }
    BOOST_CHECK(!RecoverRejectedOpenLotteryBlocks());
    CValidationState state;
    ActivateBestChain(state, params);
    LOCK(cs_main);
    BOOST_CHECK(chainActive.Tip()->GetBlockHash() == parent);
    BOOST_CHECK(mapBlockIndex[tip]->nStatus & BLOCK_FAILED_VALID);
}

BOOST_AUTO_TEST_CASE(replayed_stamp_does_not_promote_an_unverified_account)
{
    const CChainParams& params = GetParams();
    CKey miner;
    miner.MakeNewKey(true);
    const CScript minerScript = PayoutScript(miner);
    while (chainActive.Height() < params.GetConsensus().nOpenLotteryActivationHeight - 1) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(minerScript, GetTime(), "miner", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, minerScript), onTip);
        BOOST_REQUIRE(onTip);
    }
    BOOST_REQUIRE(lottery::OpenLotteryRulesActive());

    setenv("XCOIN_X_BEARER", "test", 1);
    CKey attestor;
    attestor.MakeNewKey(true);
    lottery::SetAttestorKeyForTest(attestor);
    lottery::SetAttestorPubForTest(attestor.GetPubKey());
    BOOST_REQUIRE(lottery::IsXLookupNode());

    const int64_t old = GetTime() - lottery::OPEN_LOTTERY_MIN_ACCOUNT_AGE;
    xlookup::SetLookupMockProfile("una", xlookup::NOT_VERIFIED, old, 10);
    xlookup::SetLookupMockProfile("vera", xlookup::VERIFIED, old, 10);

    CKey unaKey, veraKey;
    unaKey.MakeNewKey(true);
    veraKey.MakeNewKey(true);
    const CScript unaScript = PayoutScript(unaKey);
    const CScript veraScript = PayoutScript(veraKey);
    const uint160 unaId = lottery::IdFromScript(unaScript);
    const uint160 veraId = lottery::IdFromScript(veraScript);
    std::vector<unsigned char> unaSig, veraSig;
    BOOST_REQUIRE(lottery::LookupAndAttest(unaScript, "una", unaSig));
    BOOST_REQUIRE(lottery::LookupAndAttest(veraScript, "vera", veraSig));
    bool bit = true;
    BOOST_REQUIRE(lottery::AttestationVerified(unaId, bit));
    BOOST_CHECK(!bit);
    BOOST_REQUIRE(lottery::AttestationVerified(veraId, bit));
    BOOST_CHECK(bit);

    const std::vector<unsigned char> unaReplay = unaSig;
    const std::vector<unsigned char> veraReplay = veraSig;
    lottery::ResetAttestations();
    BOOST_CHECK(!lottery::HasAttestation(unaId));
    std::vector<unsigned char> unaIn = unaReplay;
    std::vector<unsigned char> veraIn = veraReplay;
    BOOST_REQUIRE(lottery::AcceptGossipStamp(unaScript, "una", unaIn));
    BOOST_REQUIRE(lottery::AcceptGossipStamp(veraScript, "vera", veraIn));
    BOOST_CHECK(lottery::VerifyAttestation(unaId, "una", unaReplay));
    BOOST_CHECK(lottery::VerifyAttestation(veraId, "vera", veraReplay));
    BOOST_REQUIRE(lottery::AttestationVerified(unaId, bit));
    BOOST_CHECK(!bit);
    BOOST_REQUIRE(lottery::AttestationVerified(veraId, bit));
    BOOST_CHECK(bit);

    lottery::OpenAccount una;
    una.id = unaId;
    una.handle = "una";
    una.verified = false;
    una.script = unaScript;
    lottery::AttestationVerified(unaId, una.verified);
    std::vector<lottery::OpenAccount> admitted;
    for (unsigned n = 1; n <= 3; n++) {
        lottery::OpenAccount v;
        v.handle = std::string("ver") + char('a' + n - 1);
        v.verified = true;
        v.id.begin()[0] = (unsigned char)n;
        admitted.push_back(v);
    }
    admitted.push_back(una);
    lottery::OpenState next;
    BOOST_REQUIRE(lottery::BuildOpenState(lottery::OpenState(), 120, admitted, next));
    const lottery::OpenSeat* unaSeat = nullptr;
    for (const auto& s : next.seats) {
        if (s.id == unaId)
            unaSeat = &s;
    }
    BOOST_REQUIRE(unaSeat);
    BOOST_CHECK(!unaSeat->verified);

    lottery::OpenState held;
    lottery::OpenSeat prior;
    prior.id = unaId;
    prior.handle = "una";
    prior.verified = false;
    prior.seatedAt = 120;
    prior.script = unaScript;
    held.seats.push_back(prior);
    lottery::OpenState promoted;
    BOOST_CHECK(!lottery::BuildOpenState(held, 180, {una}, promoted));
}

BOOST_AUTO_TEST_CASE(cached_preactivation_stamp_stays_verified_and_postactivation_lookup_does_not)
{
    const CChainParams& params = GetParams();
    CKey miner;
    miner.MakeNewKey(true);
    const CScript minerScript = PayoutScript(miner);
    while (chainActive.Height() < params.GetConsensus().nOpenLotteryActivationHeight - 1) {
        BOOST_REQUIRE(lottery::GetRegistry().Heartbeat(minerScript, GetTime(), "miner", 0, true));
        bool onTip = false;
        Submit(params, NextBlock(params, minerScript), onTip);
        BOOST_REQUIRE(onTip);
    }
    BOOST_REQUIRE(lottery::OpenLotteryRulesActive());

    CKey attestor;
    attestor.MakeNewKey(true);
    lottery::SetAttestorKeyForTest(attestor);
    lottery::SetAttestorPubForTest(attestor.GetPubKey());
    BOOST_CHECK(!lottery::IsXLookupNode());

    CKey gossipKey;
    gossipKey.MakeNewKey(true);
    const CScript gossipScript = PayoutScript(gossipKey);
    const uint160 gossipId = lottery::IdFromScript(gossipScript);
    std::vector<unsigned char> gossipSig;
    BOOST_REQUIRE(lottery::SignAttestation(gossipId, "ghost", gossipSig));
    lottery::StoreAttestation(gossipId, "ghost", gossipSig);
    bool bit = true;
    BOOST_REQUIRE(lottery::AttestationVerified(gossipId, bit));
    BOOST_CHECK(!bit);
    lottery::ResetAttestations();

    setenv("XCOIN_X_BEARER", "test", 1);
    BOOST_REQUIRE(lottery::IsXLookupNode());
    const int64_t old = GetTime() - lottery::OPEN_LOTTERY_MIN_ACCOUNT_AGE;
    xlookup::SetLookupMockProfile("blue", xlookup::NOT_VERIFIED, old, 10);

    CKey blueKey;
    blueKey.MakeNewKey(true);
    const CScript blueScript = PayoutScript(blueKey);
    const uint160 blueId = lottery::IdFromScript(blueScript);
    std::vector<unsigned char> blueSig;
    BOOST_REQUIRE(lottery::SignAttestation(blueId, "blue", blueSig));
    lottery::CacheStampFromBlock(blueId, "blue", blueSig, 1);
    BOOST_REQUIRE(lottery::AttestationVerified(blueId, bit));
    BOOST_CHECK(bit);
    std::vector<unsigned char> replay = blueSig;
    BOOST_REQUIRE(lottery::AcceptGossipStamp(blueScript, "blue", replay));
    std::vector<unsigned char> looked;
    BOOST_REQUIRE(lottery::LookupAndAttest(blueScript, "blue", looked));
    BOOST_REQUIRE(lottery::AttestationVerified(blueId, bit));
    BOOST_CHECK(bit);

    lottery::ResetAttestations();
    xlookup::SetLookupMockProfile("una", xlookup::NOT_VERIFIED, old, 10);
    CKey unaKey;
    unaKey.MakeNewKey(true);
    const CScript unaScript = PayoutScript(unaKey);
    const uint160 unaId = lottery::IdFromScript(unaScript);
    std::vector<unsigned char> unaSig;
    BOOST_REQUIRE(lottery::SignAttestation(unaId, "una", unaSig));
    lottery::CacheStampFromBlock(unaId, "una", unaSig, params.GetConsensus().nOpenLotteryActivationHeight);
    BOOST_REQUIRE(lottery::AttestationVerified(unaId, bit));
    BOOST_CHECK(!bit);
    std::vector<unsigned char> unaReplay = unaSig;
    BOOST_REQUIRE(lottery::AcceptGossipStamp(unaScript, "una", unaReplay));
    BOOST_REQUIRE(lottery::AttestationVerified(unaId, bit));
    BOOST_CHECK(!bit);
    xlookup::SetLookupMockProfile("una", xlookup::VERIFIED, old, 10);
    std::vector<unsigned char> unaLooked;
    BOOST_REQUIRE(lottery::LookupAndAttest(unaScript, "una", unaLooked));
    BOOST_REQUIRE(lottery::AttestationVerified(unaId, bit));
    BOOST_CHECK(!bit);
}

BOOST_AUTO_TEST_SUITE_END()
