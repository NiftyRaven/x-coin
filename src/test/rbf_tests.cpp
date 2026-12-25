// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// BIP 125 signalling (docs/proposals/rbf.md section 1): SignalsOptInRBF and IsRBFOptIn

#include "policy/rbf.h"
#include "test/test_raven.h"
#include "txmempool.h"

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(rbf_tests, TestingSetup)

static CMutableTransaction MakeTx(const COutPoint& prevout, uint32_t nSequence)
{
    CMutableTransaction mtx;
    mtx.vin.emplace_back(prevout, CScript(), nSequence);
    mtx.vout.emplace_back(1 * COIN, CScript() << OP_TRUE);
    return mtx;
}

BOOST_AUTO_TEST_CASE(rbf_signals)
{
    const COutPoint prevout(uint256S("01"), 0);
    BOOST_CHECK(!SignalsOptInRBF(MakeTx(prevout, CTxIn::SEQUENCE_FINAL)));
    BOOST_CHECK(!SignalsOptInRBF(MakeTx(prevout, CTxIn::SEQUENCE_FINAL - 1))); // the wallet's default: locktime, no RBF
    BOOST_CHECK(SignalsOptInRBF(MakeTx(prevout, MAX_BIP125_RBF_SEQUENCE)));
    BOOST_CHECK(SignalsOptInRBF(MakeTx(prevout, 0)));

    // one input that signals is enough
    CMutableTransaction mtx = MakeTx(prevout, CTxIn::SEQUENCE_FINAL);
    mtx.vin.emplace_back(COutPoint(uint256S("02"), 1), CScript(), MAX_BIP125_RBF_SEQUENCE);
    BOOST_CHECK(SignalsOptInRBF(mtx));
}

BOOST_AUTO_TEST_CASE(rbf_mempool_state)
{
    CTxMemPool pool;
    TestMemPoolEntryHelper entry;
    LOCK(pool.cs);

    const CTransaction parent(MakeTx(COutPoint(uint256S("01"), 0), MAX_BIP125_RBF_SEQUENCE));
    const CTransaction child(MakeTx(COutPoint(parent.GetHash(), 0), CTxIn::SEQUENCE_FINAL));
    const CTransaction plain(MakeTx(COutPoint(uint256S("03"), 0), CTxIn::SEQUENCE_FINAL));

    // not in the pool and not signalling: unknown
    BOOST_CHECK(IsRBFOptIn(plain, pool) == RBF_TRANSACTIONSTATE_UNKNOWN);
    BOOST_CHECK(IsRBFOptIn(parent, pool) == RBF_TRANSACTIONSTATE_REPLACEABLE_BIP125);

    pool.addUnchecked(parent.GetHash(), entry.Fee(10000).FromTx(parent));
    pool.addUnchecked(child.GetHash(), entry.Fee(10000).FromTx(child));
    pool.addUnchecked(plain.GetHash(), entry.Fee(10000).FromTx(plain));

    BOOST_CHECK(IsRBFOptIn(parent, pool) == RBF_TRANSACTIONSTATE_REPLACEABLE_BIP125);
    // inherits from its unconfirmed ancestor
    BOOST_CHECK(IsRBFOptIn(child, pool) == RBF_TRANSACTIONSTATE_REPLACEABLE_BIP125);
    BOOST_CHECK(IsRBFOptIn(plain, pool) == RBF_TRANSACTIONSTATE_FINAL);
}

BOOST_AUTO_TEST_SUITE_END()
