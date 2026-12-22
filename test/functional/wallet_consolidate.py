#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the consolidateutxos RPC."""

from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error


class ConsolidateTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2

    def coins(self, address, minconf=1):
        return self.nodes[1].listunspent(minconf, 9999999, [address])

    def fund(self, address, amount, count):
        funder = self.nodes[0]
        while count:
            some = min(count, 300)
            for _ in range(some):
                funder.sendtoaddress(address, amount)
            count -= some
            funder.generate(1)
        self.sync_all()

    def run_test(self):
        funder, node = self.nodes
        funder.generate(440)
        self.sync_all()
        address, other = node.getnewaddress(), node.getnewaddress()

        self.log.info("Too few coins: nothing happens")
        assert_equal(node.consolidateutxos(address), {"transactions": [], "remaining": 0})
        self.fund(address, 2, 1)
        assert_equal(node.consolidateutxos(address), {"transactions": [], "remaining": 1})
        self.fund(address, 2, 19)
        assert_equal(node.consolidateutxos(address, 21), {"transactions": [], "remaining": 20})
        assert_equal(len(self.coins(address)), 20)

        self.log.info("Coins of one address become one coin")
        self.fund(other, 3, 2)
        result = node.consolidateutxos(address)
        assert_equal(result["remaining"], 0)
        assert_equal(len(result["transactions"]), 1)
        sent = result["transactions"][0]
        assert_equal(sent["inputs"], 20)
        assert_equal(sent["amount"] + sent["fee"], 40)
        tx = node.getrawtransaction(sent["txid"], True)
        assert_equal(len(tx["vin"]), 20)
        assert_equal(len(tx["vout"]), 1)
        assert_equal(tx["vout"][0]["scriptPubKey"]["addresses"], [address])
        assert_equal(tx["vout"][0]["value"], sent["amount"])
        assert_equal(len(self.coins(other)), 2)
        # the new coin is unconfirmed and left alone
        assert_equal(node.consolidateutxos(address), {"transactions": [], "remaining": 0})
        self.sync_all()
        funder.generate(1)
        self.sync_all()
        assert_equal([c["amount"] for c in self.coins(address)], [sent["amount"]])

        self.log.info("Amount limits, smallest first, and other addresses")
        self.fund(address, 5, 3)
        assert_equal(node.consolidateutxos(address, 2, 1, 4, 4.99)["remaining"], 0)
        result = node.consolidateutxos(address, 2, 1, 5, 5)
        assert_equal(result["transactions"][0]["inputs"], 3)
        self.sync_all()
        funder.generate(1)
        self.sync_all()
        result = node.consolidateutxos(address, 2, 1, 0, 10, True)  # the two coins of the other address
        assert_equal(result["transactions"][0]["inputs"], 2)
        self.sync_all()
        funder.generate(1)
        self.sync_all()
        assert_equal(self.coins(other), [])

        self.log.info("Locked coins, asset coins and coins worth less than their fee are left alone")
        target = node.getnewaddress()
        self.fund(target, Decimal("0.001"), 3)
        assert_equal(node.consolidateutxos(target), {"transactions": [], "remaining": 0})
        self.fund(target, 4, 3)
        locked = [c for c in self.coins(target) if c["amount"] == 4][0]
        node.lockunspent(False, [{"txid": locked["txid"], "vout": locked["vout"]}])
        # X Coin: users can't issue roots; a signed-in X account (regtest: a mock sign-in) is assigned its identity
        # root to the target, which gives it coins that carry an asset.
        funder.mockxsignin("consolidate")
        funder.linkxaccount("consolidate", target)
        self.sync_all()
        funder.generate(1)
        self.sync_all()
        assets = node.listmyassets("*", True)
        result = node.consolidateutxos(target)
        assert_equal(result["transactions"][0]["inputs"], 2)
        assert_equal(result["transactions"][0]["amount"] + result["transactions"][0]["fee"], 8)
        self.sync_all()
        funder.generate(1)
        self.sync_all()
        assert_equal(node.listmyassets("*", True), assets)
        assert_equal(node.listlockunspent(), [{"txid": locked["txid"], "vout": locked["vout"]}])

        self.log.info("Several transactions")
        many = node.getnewaddress()
        self.fund(many, 1, 1003)
        result = node.consolidateutxos(many, 2, 2)
        assert_equal([t["inputs"] for t in result["transactions"]], [500, 500])
        assert_equal(result["remaining"], 3)
        self.sync_all()
        funder.generate(1)
        self.sync_all()
        assert_equal(len(self.coins(many)), 5)
        assert_equal(node.consolidateutxos(many, 2, 20)["transactions"][0]["inputs"], 5)

        self.log.info("Errors")
        assert_raises_rpc_error(-5, "Invalid Raven address", node.consolidateutxos, "nonsense")
        assert_raises_rpc_error(-4, "not one this wallet can spend from", node.consolidateutxos, funder.getnewaddress())
        assert_raises_rpc_error(-8, "min_utxos must be at least 2", node.consolidateutxos, many, 1)
        assert_raises_rpc_error(-8, "max_batches must be from 1 to 20", node.consolidateutxos, many, 2, 21)
        assert_raises_rpc_error(-8, "min_amount must not be larger", node.consolidateutxos, many, 2, 1, 5, 4)
        node.node_encrypt_wallet("pass")
        self.start_node(1)
        assert_raises_rpc_error(-13, "walletpassphrase", node.consolidateutxos, many)


if __name__ == '__main__':
    ConsolidateTest().main()
