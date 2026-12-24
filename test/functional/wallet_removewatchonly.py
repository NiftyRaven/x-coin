#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the removewatchonly RPC."""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes_bi, sync_blocks


class RemoveWatchOnlyTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2

    def watched_balance(self):
        # X Coin: the watcher holds a lottery seat too, so its own balance grows with draw winnings; count only the
        # watch-only part.
        node = self.nodes[0]
        return node.getbalance("*", 1, True) - node.getbalance("*", 1, False)

    def watched(self, address):
        return self.nodes[0].validateaddress(address)["iswatchonly"]

    def run_test(self):
        watcher, owner = self.nodes
        owner.generate(110)
        self.sync_all()

        self.log.info("An address, with its balance and label")
        address = owner.getnewaddress()
        watcher.importaddress(address, "watched", False)
        owner.sendtoaddress(address, 5)
        owner.generate(1)
        self.sync_all()
        assert self.watched(address)
        assert_equal(self.watched_balance(), 5)
        assert_equal(watcher.getaccount(address), "watched")
        watcher.removewatchonly(address)
        assert not self.watched(address)
        assert_equal(self.watched_balance(), 0)
        assert_equal(watcher.listunspent(0, 9999999, [address]), [])
        assert address not in watcher.getaddressesbyaccount("watched")
        assert_raises_rpc_error(-4, "Address is not watch-only", watcher.removewatchonly, address)

        self.log.info("It stays removed after a restart")
        self.restart_node(0)
        assert not self.watched(address)
        assert_equal(self.watched_balance(), 0)

        self.log.info("It can be imported again")
        watcher.importaddress(address)
        assert self.watched(address)
        assert_equal(self.watched_balance(), 5)
        watcher.removewatchonly(address)

        self.log.info("A public key adds two scripts and both go")
        address = owner.getnewaddress()
        pubkey = owner.validateaddress(address)["pubkey"]
        p2pk = "21" + pubkey + "ac"
        watcher.importpubkey(pubkey, "", False)
        assert self.watched(address)
        watcher.removewatchonly(address)
        assert not self.watched(address)
        assert_raises_rpc_error(-4, "Address is not watch-only", watcher.removewatchonly, p2pk)
        assert_equal(self.watched_balance(), 0)

        self.log.info("A P2SH address goes together with its redeem script")
        multisig = owner.createmultisig(1, [pubkey])
        watcher.importaddress(multisig["redeemScript"], "", False, True)
        assert self.watched(multisig["address"])
        watcher.removewatchonly(multisig["address"])
        assert not self.watched(multisig["address"])
        assert_raises_rpc_error(-4, "Address is not watch-only", watcher.removewatchonly, multisig["redeemScript"])

        self.log.info("A bare script")
        watcher.importaddress("51", "", False)
        watcher.removewatchonly("51")
        assert_raises_rpc_error(-4, "Address is not watch-only", watcher.removewatchonly, "51")

        self.log.info("Assets at a watched address go with it (listmyassets include_watchonly)")
        # X Coin: users can't issue roots; the owner signs an X account in (regtest mock) and takes its identity root
        # The nodes are apart since the restart; they meet again once the claim is in a block (relaying an identity
        # claim through the mempool needs fix/mempool-xid1-check, which this branch doesn't have)
        owner.generate(451 - owner.getblockcount())
        owner.mockxsignin("gold")
        owner.linkxaccount("gold")
        owner.generate(1)
        connect_nodes_bi(self.nodes, 0, 1)
        sync_blocks(self.nodes)
        owner.issue("GOLD/BAR", 1000, "", "", 2)
        owner.generate(1)
        address = owner.getnewaddress()
        owner.transfer("GOLD/BAR", 25, address)
        owner.transfer("GOLD!", 1, address)
        owner.generate(1)
        sync_blocks(self.nodes)
        watcher.importaddress(address, "cold", True)
        assert_equal(watcher.listmyassets("*", False, 100, 0, 0, True), {"GOLD/BAR": 25, "GOLD!": 1})
        assert_equal(watcher.listmyassets(), {})
        watcher.removewatchonly(address)
        assert_equal(watcher.listmyassets("*", False, 100, 0, 0, True), {})
        assert_raises_rpc_error(-4, "Address is not watch-only", watcher.removewatchonly, address)
        self.restart_node(0)
        assert_equal(watcher.listmyassets("*", False, 100, 0, 0, True), {})

        self.log.info("Addresses of the wallet's own keys are left alone")
        own = watcher.getnewaddress("mine")
        assert_raises_rpc_error(-4, "Address is not watch-only", watcher.removewatchonly, own)
        assert watcher.validateaddress(own)["ismine"]
        assert_equal(watcher.getaccount(own), "mine")
        assert_raises_rpc_error(-5, "Invalid Raven address or script", watcher.removewatchonly, "not an address")


if __name__ == '__main__':
    RemoveWatchOnlyTest().main()
