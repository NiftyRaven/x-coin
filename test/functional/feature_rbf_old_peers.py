#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Replace-by-fee next to nodes without it. docs/proposals/rbf.md

Replacement is a rule of the mempool only: a node that keeps the first transaction it saw (4.8.0, whose default is
-mempoolreplacement=0) relays the original and refuses the replacement, but takes the block that holds the
replacement like any other. No fork, nobody disconnected.

Nodes, in a line: node0 (wallet) - node2 - node1
  node2  -mempoolreplacement=0 (RVN_OLD_RAVEND: a real v4.8.0 ravend instead, with its defaults)
"""

import os

from test_framework.test_framework import RavenTestFramework
from test_framework.util import (assert_equal, assert_greater_than, connect_nodes, disconnect_nodes, sync_blocks,
                                 sync_mempools, wait_until)

RBF = 0xfffffffd


class RbfOldPeersTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.old_binary = os.getenv("RVN_OLD_RAVEND")
        common = ["-txindex", "-fallbackfee=0.0001"]
        self.extra_args = [common + ["-mempoolreplacement=1", "-walletrbf=1"], common + ["-mempoolreplacement=1"], ["-txindex", "-fallbackfee=0.0001"] if self.old_binary else common + ["-mempoolreplacement=0"]]

    def setup_network(self):
        self.add_nodes(self.num_nodes, self.extra_args, False, binary=[None, None, self.old_binary])
        self.start_nodes()
        # each node dials the one it gets the chain from: a node still in its first download asks only peers it dialled
        connect_nodes(self.nodes[2], 0)
        connect_nodes(self.nodes[1], 2)
        self.sync_all()

    def check_same_tip(self):
        sync_blocks(self.nodes)
        best = self.nodes[0].getbestblockhash()
        for node in self.nodes:
            assert_equal(node.getbestblockhash(), best)
        assert_greater_than(self.nodes[2].getconnectioncount(), 1)

    def signals(self, txid):
        return any(i["sequence"] <= RBF for i in self.nodes[0].getrawtransaction(txid, True)["vin"])

    def replace_through_old(self, send):
        """The original reaches all; the replacement stays with node0; the block with it reaches all"""
        n0, n1, n2 = self.nodes
        txid = send()
        assert self.signals(txid)
        sync_mempools(self.nodes)
        new = n0.bumpfee(txid)["txid"]
        assert new in n0.getrawmempool() and txid not in n0.getrawmempool()
        # node2 keeps the first one it saw, so node1 (only behind node2) doesn't hear of the replacement
        wait_until(lambda: n2.getmempoolinfo()["size"] == 1, err_msg="the original at node2")
        assert txid in n2.getrawmempool() and new not in n2.getrawmempool()
        assert txid in n1.getrawmempool() and new not in n1.getrawmempool()
        block = n0.generate(1)[0]
        self.check_same_tip()
        assert new in n2.getblock(block)["tx"]
        for node in self.nodes:
            assert_equal(node.getrawmempool(), [])
        return new

    def run_test(self):
        n0, n1, n2 = self.nodes
        n0.generate(432)
        self.check_same_tip()

        self.log.info("A coin transaction and its replacement next to a node that keeps the first")
        self.replace_through_old(lambda: n0.sendtoaddress(n1.getnewaddress(), 10))

        self.log.info("An asset transfer and its replacement")
        n0.issue("OLDPEER", 1000)
        n0.generate(1)
        self.check_same_tip()
        holder = n1.getnewaddress()
        self.replace_through_old(lambda: n0.transfer("OLDPEER", 10, holder)[0])
        assert_equal(n1.listmyassets("OLDPEER")["OLDPEER"], 10)
        assert_equal(n2.getassetdata("OLDPEER")["amount"], 1000)

        self.log.info("With a direct link the new node takes the replacement; the block holding it reaches the old one")
        connect_nodes(n0, 1)
        txid = n0.sendtoaddress(n1.getnewaddress(), 5)
        sync_mempools(self.nodes)
        new = n0.bumpfee(txid)["txid"]
        wait_until(lambda: new in n1.getrawmempool(), err_msg="the replacement at node1")
        assert txid in n2.getrawmempool()
        block = n1.generate(1)[0]
        self.check_same_tip()
        assert new in n2.getblock(block)["tx"]
        assert_equal(n2.getrawmempool(), [])
        disconnect_nodes(n0, 1)


if __name__ == '__main__':
    RbfOldPeersTest().main()
