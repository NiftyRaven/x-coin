#!/usr/bin/env python3
# Copyright (c) 2018 The Bitcoin Core developers
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the -blocksdir option."""

import os
import shutil

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, initialize_data_dir, wait_until


class BlocksdirTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2

    def run_test(self):
        node = self.nodes[0]
        datadir = os.path.join(node.datadir, "regtest")
        blocksdir = os.path.join(self.options.tmpdir, "blocksdir")
        target = os.path.join(blocksdir, "regtest", "blocks")

        self.log.info("A directory that does not exist is refused")
        self.stop_nodes()
        self.assert_start_raises_init_error(0, ["-blocksdir=" + blocksdir], 'Specified blocks directory "%s" does not exist.' % blocksdir)

        self.log.info("Block files are written there, the index is not")
        shutil.rmtree(node.datadir)
        initialize_data_dir(self.options.tmpdir, 0)
        os.mkdir(blocksdir)
        self.start_node(0, ["-blocksdir=" + blocksdir])
        node.generate(10)
        tip = node.getbestblockhash()
        for name in ["blk00000.dat", "rev00000.dat"]:
            assert os.path.isfile(os.path.join(target, name))
            assert not os.path.exists(os.path.join(datadir, "blocks", name))
        assert os.path.isdir(os.path.join(datadir, "blocks", "index"))
        assert not os.path.exists(os.path.join(target, "index"))

        self.log.info("Two nodes can't share it")
        self.assert_start_raises_init_error(1, ["-blocksdir=" + blocksdir], "Cannot obtain a lock on data directory")

        self.log.info("It is used after a restart and for a reindex")
        self.restart_node(0, ["-blocksdir=" + blocksdir])
        assert_equal(node.getblock(tip)["height"], 10)
        self.restart_node(0, ["-blocksdir=" + blocksdir, "-reindex"])
        wait_until(lambda: node.getblockcount() == 10, err_msg="reindex", timeout=30)
        node.invalidateblock(tip)  # needs the undo data
        assert_equal(node.getblockcount(), 9)
        node.reconsiderblock(tip)
        assert_equal(node.getbestblockhash(), tip)

        self.log.info("Files that were moved back are found without it")
        self.stop_node(0)
        for name in ["blk00000.dat", "rev00000.dat"]:
            shutil.move(os.path.join(target, name), os.path.join(datadir, "blocks", name))
        self.start_node(0)
        assert_equal(node.getblock(tip)["height"], 10)


if __name__ == '__main__':
    BlocksdirTest().main()
