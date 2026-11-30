#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the sweepprivkey RPC."""

from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error


class SweepTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.extra_args = [["-assetindex", "-addressindex"], ["-assetindex"], ["-assetindex"]]

    def confirm(self):
        self.sync_all()
        self.nodes[0].generate(1)
        self.sync_all()

    def new_key(self):
        """A key of a wallet that takes no part in the test"""
        address = self.nodes[2].getnewaddress()
        return address, self.nodes[2].dumpprivkey(address)

    def balance(self, address):
        return self.nodes[0].getaddressbalance({"addresses": [address]}, True)

    def run_test(self):
        owner, wallet, paper = self.nodes
        owner.generate(440)
        self.sync_all()

        self.log.info("Coins only")
        address, key = self.new_key()
        assert_raises_rpc_error(-6, "has no confirmed coins or assets", wallet.sweepprivkey, key)
        for amount in [1, 2, 3]:
            owner.sendtoaddress(address, amount)
        self.sync_all()
        assert_raises_rpc_error(-6, "has no confirmed coins or assets", wallet.sweepprivkey, key)
        self.confirm()
        pubkey = paper.validateaddress(address)["pubkey"]
        raw = owner.createrawtransaction([], {owner.getnewaddress(): 4})
        # and one output that pays to the public key itself
        raw = raw.replace("1976a914" + raw[raw.index("1976a914") + 8:raw.index("1976a914") + 48] + "88ac", "2321" + pubkey + "ac")
        owner.sendrawtransaction(owner.signrawtransaction(owner.fundrawtransaction(raw)["hex"])["hex"])
        self.confirm()

        result = wallet.sweepprivkey(key)
        assert_equal(result["inputs"], 4)
        assert_equal(result["amount"] + result["fee"], 10)
        assert_equal(result["assets"], {})
        assert_equal(result["skipped"], {})
        assert_equal(result["remaining"], 0)
        assert wallet.validateaddress(result["address"])["ismine"]
        assert not wallet.validateaddress(address)["ismine"]  # the key itself is not taken over
        self.confirm()
        assert_equal(wallet.getbalance(), result["amount"])
        assert_equal([b["balance"] for b in self.balance(address)], [0])
        # the fee is what the wallet pays for a transaction of this size
        tx = wallet.gettransaction(result["txid"])
        size = len(tx["hex"]) // 2
        assert result["fee"] >= size * Decimal("0.01") / 1000
        assert result["fee"] <= (size + 10) * Decimal("0.011") / 1000
        assert_raises_rpc_error(-6, "has no confirmed coins or assets", wallet.sweepprivkey, key)

        self.log.info("Coins and assets")
        address, key = self.new_key()
        owner.sendtoaddress(address, 50)
        owner.issue("SWEEP", 1000, address, "", 2)
        owner.issue("OTHER", 5, address)
        self.confirm()
        target = wallet.getnewaddress()
        result = wallet.sweepprivkey(key, target)
        assert_equal(result["address"], target)
        assert_equal(result["assets"], {"SWEEP": Decimal("1000"), "SWEEP!": 1, "OTHER": 5, "OTHER!": 1})
        assert_equal(result["amount"] + result["fee"], 50)
        self.confirm()
        assert_equal(wallet.listmyassets(), {"SWEEP": 1000, "SWEEP!": 1, "OTHER": 5, "OTHER!": 1})
        assert_equal([b["balance"] for b in self.balance(address)], [0] * len(self.balance(address)))

        self.log.info("The fee has to come from the key")
        address, key = self.new_key()
        wallet.transfer("OTHER", 2, address)
        self.confirm()
        assert_raises_rpc_error(-6, "Send some to " + address, wallet.sweepprivkey, key)
        owner.sendtoaddress(address, Decimal("0.0001"))
        self.confirm()
        assert_raises_rpc_error(-6, "Send some to " + address, wallet.sweepprivkey, key)
        owner.sendtoaddress(address, 1)
        self.confirm()
        assert_equal(wallet.sweepprivkey(key)["assets"], {"OTHER": 2})
        self.confirm()

        self.log.info("Restricted assets")
        address, key = self.new_key()
        owner.issue("LIMITED")
        owner.issuequalifierasset("#KYC")
        self.confirm()
        good, bad = wallet.getnewaddress(), wallet.getnewaddress()
        for tagged in [address, good]:
            owner.addtagtoaddress("#KYC", tagged)
        self.confirm()
        owner.issuerestrictedasset("$LIMITED", 100, "KYC", address)
        owner.sendtoaddress(address, 5)
        self.confirm()
        # the asset stays, the coins go
        result = wallet.sweepprivkey(key)
        assert_equal(result["assets"], {})
        assert_equal(list(result["skipped"]), ["$LIMITED"])
        assert "to_address is needed" in result["skipped"]["$LIMITED"]
        self.confirm()
        assert_raises_rpc_error(-6, "no assets that can be moved", wallet.sweepprivkey, key, bad)
        owner.sendtoaddress(address, 5)
        owner.freezeaddress("$LIMITED", address)
        self.confirm()
        assert_equal(wallet.sweepprivkey(key, good)["skipped"], {"$LIMITED": "the address is frozen"})
        owner.unfreezeaddress("$LIMITED", address)
        owner.sendtoaddress(address, 5)
        self.confirm()
        result = wallet.sweepprivkey(key, good)
        assert_equal(result["assets"], {"$LIMITED": 100})
        assert_equal(result["skipped"], {})
        self.confirm()
        assert_equal(wallet.listmyassets("$LIMITED"), {"$LIMITED": 100})

        self.log.info("More outputs than fit in one transaction")
        address, key = self.new_key()
        for _ in range(3):
            owner.sendtoaddress(address, 1)
        for _ in range(2):
            for _ in range(250):
                owner.sendtoaddress(address, 1)
            self.confirm()
        result = wallet.sweepprivkey(key)
        assert_equal(result["inputs"], 500)
        assert_equal(result["remaining"], 3)
        self.sync_all()
        result = wallet.sweepprivkey(key)
        assert_equal(result["inputs"], 3)
        assert_equal(result["remaining"], 0)

        self.log.info("Errors")
        assert_raises_rpc_error(-5, "Invalid private key", wallet.sweepprivkey, "nonsense")
        assert_raises_rpc_error(-5, "Invalid Raven address", wallet.sweepprivkey, key, "nonsense")
        assert_raises_rpc_error(-4, "not one this wallet can spend from", wallet.sweepprivkey, key, owner.getnewaddress())
        own = wallet.getnewaddress()
        assert_raises_rpc_error(-8, "the one of the private key", wallet.sweepprivkey, wallet.dumpprivkey(own), own)


if __name__ == '__main__':
    SweepTest().main()
