#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the size and fee fields of mempool entries and transactions."""

from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal


class MempoolEntryFieldsTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-minrelaytxfee=0.02", "-mintxfee=0.02"]]

    def run_test(self):
        node = self.nodes[0]
        node.generate(101)

        self.log.info("A parent and a child")
        parent = node.sendtoaddress(node.getnewaddress(), 1)
        child = node.sendtoaddress(node.getnewaddress(), int(node.getbalance() * Decimal("0.8")), "", "", True)
        entries = node.getrawmempool(True)
        assert_equal(entries[child]["depends"], [parent])
        fees = {txid: -node.gettransaction(txid)["fee"] for txid in (parent, child)}

        node.prioritisetransaction(txid=parent, fee_delta=1000)
        delta = Decimal("0.00001")
        for txid in (parent, child):
            entry = node.getmempoolentry(txid)
            tx = node.getrawtransaction(txid, True)
            assert_equal(entry["vsize"], entry["size"])
            assert_equal(entry["vsize"], tx["vsize"])
            assert_equal(entry["weight"], 4 * len(tx["hex"]) // 2)
            assert_equal(tx["weight"], entry["weight"])
            assert_equal(node.decoderawtransaction(tx["hex"])["weight"], entry["weight"])
            assert_equal(entry["fees"]["base"], fees[txid])
            assert_equal(entry["fees"]["base"], entry["fee"])
            assert_equal(entry["fees"]["modified"], entry["modifiedfee"])
            assert_equal(entry["fees"]["ancestor"] * 100000000, entry["ancestorfees"])
            assert_equal(entry["fees"]["descendant"] * 100000000, entry["descendantfees"])
        total = fees[parent] + fees[child] + delta
        assert_equal(node.getmempoolentry(parent)["fees"]["descendant"], total)
        assert_equal(node.getmempoolentry(child)["fees"]["ancestor"], total)
        assert_equal(node.getmempoolentry(parent)["fees"]["modified"], fees[parent] + delta)

        self.log.info("The minimum fees")
        info = node.getmempoolinfo()
        assert_equal(info["minrelaytxfee"], Decimal("0.02"))
        assert_equal(info["mempoolminfee"], Decimal("0.02"))  # the mempool is nearly empty, the relay fee decides


if __name__ == '__main__':
    MempoolEntryFieldsTest().main()
