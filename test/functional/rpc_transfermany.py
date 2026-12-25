#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the transfermany RPC."""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error

IPFS = "QmZPGfJojdTzaqCWJu2m3krark38X1rqEHBo4SjeqHKB26"


class TransferManyTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [["-assetindex"], ["-assetindex"]]

    def confirm(self):
        self.nodes[0].generate(1)
        self.sync_all()

    def run_test(self):
        n0, n1 = self.nodes
        n0.generate(440)
        self.sync_all()
        # X Coin: users can't issue roots; a signed-in X account (regtest: a mock sign-in) is assigned its identity
        # root, and the assets here are sub-assets of it.
        n0.mockxsignin("many")
        n0.linkxaccount("many")
        self.confirm()
        n0.issue("MANY/COIN", 1000, "", "", 2)
        n0.issue("MANY/OTHER", 10)
        self.confirm()

        self.log.info("Several addresses in one transaction")
        amounts = {n1.getnewaddress(): i + 1 for i in range(20)}
        txid = n0.transfermany("MANY/COIN", amounts)
        tx = n0.getrawtransaction(txid, True)
        outputs = {}
        for out in tx["vout"]:
            script = out["scriptPubKey"]
            if script["type"] == "transfer_asset":
                outputs[script["addresses"][0]] = script["asset"]["amount"]
        for address, qty in amounts.items():
            assert_equal(outputs[address], qty)
        assert_equal(len(outputs), len(amounts) + 1)  # and the change
        self.confirm()
        for address, qty in amounts.items():
            assert_equal(n1.listassetbalancesbyaddress(address), {"MANY/COIN": qty})
        assert_equal(n0.listmyassets("MANY/COIN")["MANY/COIN"], 1000 - sum(amounts.values()))
        assert_equal(n1.listmyassets("MANY/COIN")["MANY/COIN"], sum(amounts.values()))

        self.log.info("A message, change addresses and a string as quantity")
        first, second = n1.getnewaddress(), n1.getnewaddress()
        change, asset_change = n0.getnewaddress(), n0.getnewaddress()
        txid = n0.transfermany("MANY/COIN", {first: "1.25", second: 2}, IPFS, 0, change, asset_change)
        paid = {}
        for out in n0.getrawtransaction(txid, True)["vout"]:
            paid[out["scriptPubKey"]["addresses"][0]] = out["scriptPubKey"]
        assert_equal(paid[first]["asset"]["message"], IPFS)
        assert_equal(paid[second]["asset"]["message"], IPFS)
        assert change in paid
        assert_equal(paid[asset_change]["asset"]["name"], "MANY/COIN")
        self.confirm()
        assert_equal(str(n1.listassetbalancesbyaddress(first)["MANY/COIN"]), "1.25")

        self.log.info("The owner token")
        n0.transfermany("MANY/OTHER!", {first: 1})
        self.confirm()
        assert_equal(n1.listmyassets("MANY/OTHER!"), {"MANY/OTHER!": 1})

        self.log.info("Errors send nothing")
        before = n0.listmyassets()
        third = n1.getnewaddress()
        assert_raises_rpc_error(-8, "must not be empty", n0.transfermany, "MANY/COIN", {})
        assert_raises_rpc_error(-5, "Invalid Raven address", n0.transfermany, "MANY/COIN", {first: 1, "nonsense": 1})
        assert_raises_rpc_error(-3, "Invalid amount for send", n0.transfermany, "MANY/COIN", {first: 1, third: 0})
        assert_raises_rpc_error(-3, "Amount out of range", n0.transfermany, "MANY/COIN", {first: 1, third: -1})
        assert_raises_rpc_error(-3, "Amount out of range", n0.transfermany, "MANY/COIN", {first: 21000000000, third: 1})
        assert_raises_rpc_error(None, "Insufficient asset funds", n0.transfermany, "MANY/COIN", {first: 900, third: 900})
        assert_raises_rpc_error(None, "must always be 1", n0.transfermany, "MANY/COIN!", {first: 2})
        assert_raises_rpc_error(None, "Wallet doesn't have asset: NOT_MINE", n0.transfermany, "NOT_MINE", {first: 1})
        assert_raises_rpc_error(-8, "transferqualifier", n0.transfermany, "#MANY", {first: 1})
        assert_raises_rpc_error(-32602, "Invalid IPFS", n0.transfermany, "MANY/COIN", {first: 1}, "x" * 46)
        assert_raises_rpc_error(-8, "RVN change address must be a valid address", n0.transfermany, "MANY/COIN", {first: 1}, "", 0, "nonsense")
        assert_raises_rpc_error(-8, "Asset change address must be a valid address", n0.transfermany, "MANY/COIN", {first: 1}, "", 0, "", "nonsense")
        assert_raises_rpc_error(None, "units", n0.transfermany, "MANY/COIN", {first: 1, third: "1.001"})
        assert_equal(n0.listmyassets(), before)
        assert_equal(n0.getrawmempool(), [])

        # X Coin: restricted and qualifier assets were removed, so the verifier case of RVN doesn't apply.


if __name__ == '__main__':
    TransferManyTest().main()
