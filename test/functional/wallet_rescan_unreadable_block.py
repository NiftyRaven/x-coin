#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
A wallet rescan that cannot read a block (upstream #1082).

Before, the start-up rescan wrote the tip as the wallet's best block even when it had skipped a block it could not
read, so later starts took the wallet as up to date and the transactions of that block stayed missing. Now the best
block stays before the unreadable one (the next start scans from there again) and the start-up warns.
"""

import os

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, hex_str_to_bytes


class RescanUnreadableBlockTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def run_test(self):
        node = self.nodes[0]
        node.generate(120)
        node.sendtoaddress(node.getnewaddress(), 5)
        node.generate(80)
        bad_height = 150
        bad_hash = node.getblockhash(bad_height)
        header = hex_str_to_bytes(node.getblockheader(bad_hash, False))
        self.stop_node(0)

        # the node warns on stderr on purpose; the test runner would count that as a failure
        self.warnings = open(os.path.join(self.options.tmpdir, "node0-stderr.txt"), "w", encoding="utf8")
        self.log.info("Make block %d unreadable: its transaction count becomes a size that is too large" % bad_height)
        blk = os.path.join(node.datadir, "regtest", "blocks", "blk00000.dat")
        with open(blk, "r+b") as f:
            data = f.read()
            pos = data.find(header)
            assert pos > 0 and data.find(header, pos + 1) == -1
            f.seek(pos + len(header))
            f.write(b"\xff")

        self.log.info("The start-up rescan warns and keeps the best block before it")
        with node.assert_debug_log(["The wallet rescan could not read block %d" % bad_height]):
            self.start_node(0, ["-rescan"], stderr=self.warnings)
        self.stop_node(0)

        self.log.info("The next start scans from there again")
        with node.assert_debug_log(["(from block %d)" % (bad_height - 1), "The wallet rescan could not read block %d" % bad_height]):
            self.start_node(0, stderr=self.warnings)
        assert_equal(node.getblockcount(), 200)

        self.log.info("rescanblockchain names the block")
        assert_raises_rpc_error(-1, "Rescan failed at block %d" % bad_height, node.rescanblockchain)
        assert_equal(node.rescanblockchain(bad_height + 1), {"start_height": bad_height + 1, "stop_height": 200})
        self.warnings.close()
        with open(self.warnings.name, encoding="utf8") as f:
            assert "The wallet rescan could not read block %d" % bad_height in f.read()


if __name__ == '__main__':
    RescanUnreadableBlockTest().main()
