#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the getindexinfo RPC."""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, connect_nodes_bi

ALL = ["txindex", "addressindex", "assetindex", "spentindex", "timestampindex"]


class GetIndexInfoTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [["-txindex=0"], ["-" + name for name in ALL]]

    def run_test(self):
        none, every = self.nodes
        none.generate(5)
        self.sync_all()
        assert_equal(none.getindexinfo(), {})
        assert_equal(none.getindexinfo("txindex"), {})
        entry = {"synced": True, "best_block_height": 5}
        assert_equal(every.getindexinfo(), {name: entry for name in ALL})
        for name in ALL:
            assert_equal(every.getindexinfo(name), {name: entry})
        assert_equal(every.getindexinfo("foo"), {})

        self.log.info("Every index the node was not started with is left out")
        self.stop_node(0)
        self.start_node(0, ["-txindex=0", "-assetindex", "-reindex"])
        connect_nodes_bi(self.nodes, 0, 1)
        self.sync_all()
        assert_equal(none.getindexinfo(), {"assetindex": entry})

        self.log.info("Not synced while there is a better header")
        none.generate(1)
        self.sync_all()
        tip = every.getbestblockhash()
        every.invalidateblock(tip)
        assert_equal(every.getindexinfo("txindex"), {"txindex": {"synced": every.getblockchaininfo()["headers"] <= 5, "best_block_height": 5}})
        every.reconsiderblock(tip)
        assert_equal(every.getindexinfo("txindex"), {"txindex": {"synced": True, "best_block_height": 6}})


if __name__ == '__main__':
    GetIndexInfoTest().main()
