#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test that reward distributions go on after a restart, pay nobody twice and can be cancelled."""

import os
import shutil
from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes_bi

PROCESSING, COMPLETE, LOW_FUNDS = 1, 2, 3
HOLDERS = 1000  # exactly one full transaction


class RewardsResumeTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [["-assetindex"], ["-assetindex", "-minrewardheight=5"]]

    def mine(self, blocks=1):
        self.nodes[0].generate(blocks)
        self.sync_all()

    def snapshot(self, asset):
        """Takes a snapshot of the owners and returns its height"""
        height = self.nodes[1].getblockcount() + 1
        self.nodes[1].requestsnapshot(asset, height)
        self.mine(10)
        return height

    def restart(self, remove=None):
        self.stop_node(1)
        if remove:
            shutil.rmtree(os.path.join(self.nodes[1].datadir, "regtest", *remove))
        self.start_node(1, self.extra_args[1])
        connect_nodes_bi(self.nodes, 0, 1)
        self.sync_all()

    def status(self, args):
        status = self.nodes[1].getdistributestatus(*args)
        return status if isinstance(status, str) else status["Status"]

    def received(self, address):
        return self.nodes[0].getreceivedbyaddress(address, 0)

    def run_test(self):
        n0, n1 = self.nodes
        n0.generate(440)
        self.sync_all()
        n0.sendtoaddress(n1.getnewaddress(), 2000)
        self.mine()

        owner, holder = n1.getnewaddress(), n0.getnewaddress()
        n1.issue("RESUME", 100, owner)
        self.sync_all()
        self.mine()
        n1.transfer("RESUME", 10, holder, "", 0, "", owner)
        self.sync_all()
        self.mine()

        self.log.info("A distribution that lacks funds goes on after a restart")
        height = self.snapshot("RESUME")
        args = ["RESUME", height, "RVN", 3000, owner]
        n1.distributereward(*args)
        assert_equal(self.status(args), LOW_FUNDS)
        assert_raises_rpc_error(-32600, "already be created", n1.distributereward, *args)
        self.restart()
        assert_equal(self.status(args), LOW_FUNDS)
        self.mine(2)
        assert_equal(self.received(holder), 0)
        n0.sendtoaddress(n1.getnewaddress(), 4000)
        self.mine(3)
        self.sync_all()
        assert_equal(self.received(holder), 3000)
        self.mine(3)
        assert_equal(self.status(args), COMPLETE)
        txids = n1.getdistributestatus(*args)["Transactions"]
        assert_equal(len(txids), 1)
        assert_equal(n1.gettransaction(txids[0])["reward_batch"].split(":")[1], "0")

        self.log.info("A complete distribution stays complete")
        self.restart()
        self.mine(3)
        assert_equal(self.received(holder), 3000)
        assert_equal(self.status(args), COMPLETE)
        assert_raises_rpc_error(-32600, "already be created", n1.distributereward, *args)
        assert_raises_rpc_error(-32600, "The distribution is complete", n1.canceldistribution, *args)

        self.log.info("Payments that were sent but not recorded are found in the wallet")
        height = self.snapshot("RESUME")
        args = ["RESUME", height, "RVN", 100, owner]
        n1.distributereward(*args)
        sent = n1.getdistributestatus(*args)["Transactions"]
        assert_equal(len(sent), 1)
        self.sync_all()
        self.mine(2)
        assert_equal(self.received(holder), 3100)
        self.restart(remove=["rewards", "distributerequests"])
        assert_equal(self.status(args), "Distribution not found")
        n1.distributereward(*args)
        assert_equal(n1.getdistributestatus(*args)["Transactions"], sent)
        self.sync_all()
        self.mine(3)
        assert_equal(self.received(holder), 3100)
        assert_equal(self.status(args), COMPLETE)

        self.log.info("A cancelled distribution is not tried again until it is asked for")
        height = self.snapshot("RESUME")
        args = ["RESUME", height, "RVN", 50000, owner]
        assert_raises_rpc_error(-32600, "Distribution not found", n1.canceldistribution, *args)
        n1.distributereward(*args)
        assert_equal(self.status(args), LOW_FUNDS)
        assert_equal(n1.canceldistribution(*args), {"cancelled": True, "transactions": []})
        assert_equal(self.status(args), "Distribution not found")
        n0.sendtoaddress(n1.getnewaddress(), 51000)
        self.mine(3)
        self.restart()
        self.mine(3)
        assert_equal(self.received(holder), 3100)
        n1.distributereward(*args)
        self.sync_all()
        self.mine(3)
        assert_equal(self.received(holder), 53100)
        assert_equal(self.status(args), COMPLETE)

        self.log.info("The change goes to the address that was asked for")
        height = self.snapshot("RESUME")
        change = n1.getnewaddress()
        args = ["RESUME", height, "RVN", 10, owner]
        n1.distributereward(*(args + [change]))
        txid = n1.getdistributestatus(*args)["Transactions"][0]
        paid = [a for out in n1.getrawtransaction(txid, True)["vout"] for a in out["scriptPubKey"]["addresses"]]
        assert_equal(sorted(paid), sorted([holder, change]))
        self.sync_all()
        self.mine(3)

        self.log.info("Exactly as many owners as fit in one transaction")
        n1.issue("FULL", HOLDERS, owner)
        self.sync_all()
        self.mine()
        addresses = [n0.getnewaddress() for _ in range(HOLDERS)]
        for start in range(0, HOLDERS, 250):
            n1.transfermany("FULL", {address: 1 for address in addresses[start:start + 250]}, "", 0, "", owner)
            self.sync_all()
            self.mine()
        height = self.snapshot("FULL")
        args = ["FULL", height, "RVN", HOLDERS, owner]
        n1.distributereward(*args)
        self.sync_all()
        self.mine(3)
        assert_equal(self.status(args), COMPLETE)
        assert_equal(len(n1.getdistributestatus(*args)["Transactions"]), 1)
        for address in [addresses[0], addresses[-1]]:
            assert 1 - self.received(address) <= Decimal("0.00000001")  # shares are rounded down


if __name__ == '__main__':
    RewardsResumeTest().main()
