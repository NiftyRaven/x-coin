// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assets/assets.h"
#include "chainparams.h"
#include "clientversion.h"
#include "consensus/validation.h"
#include "scheduler.h"
#include "streams.h"
#include "test/test_raven.h"
#include "txdb.h"
#include "util.h"
#include "validation.h"
#include "validationinterface.h"

#include <boost/test/unit_test.hpp>

namespace {
/** Main-net databases as -reindex finds them: empty, no genesis block yet. */
struct EmptyChainSetup : public BasicTestingSetup {
    CCoinsViewDB* pcoinsdbview;
    fs::path pathTemp;
    CScheduler scheduler;

    EmptyChainSetup() : BasicTestingSetup(CBaseChainParams::MAIN)
    {
        ClearDatadirCache();
        pathTemp = fs::temp_directory_path() / strprintf("test_raven_reindex_%lu_%i", (unsigned long)GetTime(), (int)(InsecureRandRange(100000)));
        fs::create_directories(pathTemp);
        gArgs.ForceSetArg("-datadir", pathTemp.string());
        GetMainSignals().RegisterBackgroundSignalScheduler(scheduler);
        pblocktree = new CBlockTreeDB(1 << 20, true);
        pcoinsdbview = new CCoinsViewDB(1 << 23, true);
        pcoinsTip = new CCoinsViewCache(pcoinsdbview);
        passets = new CAssetsCache();
    }

    ~EmptyChainSetup()
    {
        GetMainSignals().FlushBackgroundCallbacks();
        GetMainSignals().UnregisterBackgroundSignalScheduler();
        UnloadBlockIndex();
        delete pcoinsTip;
        delete pcoinsdbview;
        delete pblocktree;
        delete passets;
        fs::remove_all(pathTemp);
    }

    /** Write blk00000.dat holding only the genesis block, the way a node stores it. */
    void WriteGenesisBlockFile()
    {
        const CChainParams& chainparams = GetParams();
        const CBlock& genesis = chainparams.GenesisBlock();
        CAutoFile file(OpenBlockFile(CDiskBlockPos(0, 0)), SER_DISK, CLIENT_VERSION);
        BOOST_REQUIRE(!file.IsNull());
        file << FLATDATA(chainparams.MessageStart()) << (unsigned int)::GetSerializeSize(file, genesis) << genesis;
    }
};
} // namespace

BOOST_FIXTURE_TEST_SUITE(reindex_genesis_tests, EmptyChainSetup)

// The genesis block read back from the block files is accepted and connected, as on a first start.
BOOST_AUTO_TEST_CASE(reindex_accepts_the_genesis_block)
{
    const CChainParams& chainparams = GetParams();
    const uint256 hashGenesis = chainparams.GetConsensus().hashGenesisBlock;
    WriteGenesisBlockFile();

    CDiskBlockPos pos(0, 0);
    FILE* file = OpenBlockFile(pos, true);
    BOOST_REQUIRE(file != nullptr);
    BOOST_CHECK(LoadExternalBlockFile(chainparams, file, &pos));

    LOCK(cs_main);
    BOOST_REQUIRE(mapBlockIndex.count(hashGenesis) == 1);
    const CBlockIndex* pindex = mapBlockIndex[hashGenesis];
    BOOST_CHECK(pindex->nStatus & BLOCK_HAVE_DATA);
    BOOST_CHECK(!(pindex->nStatus & BLOCK_FAILED_MASK));
    BOOST_REQUIRE(chainActive.Tip() != nullptr);
    BOOST_CHECK(chainActive.Tip()->GetBlockHash() == hashGenesis);
}

// A genesis index entry without block data (left by an import that could not accept the block,
// marked failed or not) must not make LoadGenesisBlock() believe the chain is initialised.
BOOST_AUTO_TEST_CASE(load_genesis_block_repairs_an_entry_without_data)
{
    const CChainParams& chainparams = GetParams();
    const uint256 hashGenesis = chainparams.GetConsensus().hashGenesisBlock;
    {
        CValidationState state;
        BOOST_REQUIRE(ProcessNewBlockHeaders({chainparams.GenesisBlock().GetBlockHeader()}, state, chainparams));
        LOCK(cs_main);
        BOOST_REQUIRE(mapBlockIndex.count(hashGenesis) == 1);
        BOOST_REQUIRE(!(mapBlockIndex[hashGenesis]->nStatus & BLOCK_HAVE_DATA));
        mapBlockIndex[hashGenesis]->nStatus |= BLOCK_FAILED_VALID;
    }
    BOOST_CHECK(LoadGenesisBlock(chainparams));
    CValidationState state;
    BOOST_CHECK(ActivateBestChain(state, chainparams));
    LOCK(cs_main);
    BOOST_CHECK(mapBlockIndex[hashGenesis]->nStatus & BLOCK_HAVE_DATA);
    BOOST_CHECK(!(mapBlockIndex[hashGenesis]->nStatus & BLOCK_FAILED_MASK));
    BOOST_REQUIRE(chainActive.Tip() != nullptr);
    BOOST_CHECK(chainActive.Tip()->GetBlockHash() == hashGenesis);
}

BOOST_AUTO_TEST_SUITE_END()
