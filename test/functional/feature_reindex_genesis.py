#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
Test that -reindex comes up when the first block in the block files cannot be accepted.

- Start a single node, generate 3 blocks and stop it.
- Damage the copy of the genesis block in blk00000.dat (one byte of its last transaction, so the
  header and the block hash stay the same and the merkle root no longer matches).
- Restart with -reindex. The node used to wait for the genesis block for ever, refusing RPC "stop"
  while it did. It must take the genesis block from its chain parameters instead, connect the
  three blocks and answer RPC.
- Restart once more with -reindex to check that the repaired block files reindex as well.
"""

import os
import struct
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, wait_until

class ReindexGenesisTest(RavenTestFramework):

    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def reindex_to(self, blockcount, besthash):
        # No -checkblockindex here (on by default on regtest): the consistency check assumes that only
        # the genesis block is in the index while no chain is active, which a block file with a damaged
        # genesis copy contradicts until the genesis block is restored.
        self.start_nodes([["-reindex", "-checkblockindex=0"]])
        wait_until(lambda: self.nodes[0].getblockcount() == blockcount, err_msg="reindex did not reach the tip", timeout=120)
        assert_equal(self.nodes[0].getbestblockhash(), besthash)

    def run_test(self):
        node = self.nodes[0]
        node.generate(3)
        blockcount = node.getblockcount()
        besthash = node.getbestblockhash()
        genesishash = node.getblockhash(0)
        self.stop_nodes()

        blk = os.path.join(self.options.tmpdir, "node0", "regtest", "blocks", "blk00000.dat")
        with open(blk, "r+b") as f:
            f.seek(4)
            size = struct.unpack("<I", f.read(4))[0]
            # the last byte of the genesis block is the top byte of its last transaction's lock time
            f.seek(8 + size - 1)
            byte = f.read(1)
            f.seek(8 + size - 1)
            f.write(bytes([byte[0] ^ 0x01]))

        self.log.info("Reindex with a damaged genesis block in blk00000.dat")
        self.reindex_to(blockcount, besthash)
        assert_equal(self.nodes[0].getblockhash(0), genesishash)
        assert_equal(self.nodes[0].getblock(genesishash)["hash"], genesishash)
        self.stop_nodes()

        self.log.info("Reindex again")
        self.reindex_to(blockcount, besthash)

if __name__ == '__main__':
    ReindexGenesisTest().main()
