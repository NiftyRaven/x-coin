// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <lottery.h>
#include <chainparams.h>
#include <consensus/params.h>
#include <key.h>
#include <script/standard.h>
#include <validation.h>

#include <test/test_raven.h>

#include <algorithm>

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
    BOOST_CHECK_EQUAL(test->GetConsensus().nOpenLotteryActivationHeight, 1);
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

    lottery::OpenState dropped = replaced;
    dropped.seats.erase(dropped.seats.begin());
    BOOST_CHECK(!lottery::OpenStateMatches(seated, 160, dropped));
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
