#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Owner tokens in offers on X Coin: the identity root's owner token and a sub-asset's. createoffer refuses them without
allow_owner_token and decodeoffer warns, with texts that say what the token does on X Coin.

wallet_offers.py issues root assets, which X Coin users can't; this test takes the root through the regtest X sign-in
mock (-xoauthmock in the framework, mockxsignin + linkxaccount). The nodes meet once the claim is in a block.
"""
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes_bi, sync_blocks

TEXT = "whoever takes the offer can reissue {0} and create its sub-assets and unique assets"
WARN = "the offer gives away the owner token {0}!: whoever takes it can reissue {0} and create its sub-assets and unique assets"


class OffersOwnerTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [["-assetindex", "-txindex", "-fallbackfee=0.01"] for _ in range(2)]

    def setup_network(self):
        self.setup_nodes()  # apart until the claim is in a block (relaying a claim needs fix/mempool-xid1-check)

    def run_test(self):
        n0, n1 = self.nodes
        n0.generate(451)
        n0.mockxsignin("tok")
        root = n0.linkxaccount("tok")["asset"]
        n0.generate(1)
        connect_nodes_bi(self.nodes, 0, 1)
        sync_blocks(self.nodes)
        assert root in n0.listmyassets(), n0.listmyassets()
        n0.issue(root + "/COIN", 10)
        n0.generate(1)
        sync_blocks(self.nodes)
        for name in (root, root + "/COIN"):
            self.log.info("owner token " + name + "!")
            assert_raises_rpc_error(-4, name + "! is an owner token: " + TEXT.format(name), n0.createoffer, {"asset": name + "!", "quantity": 1}, {"coins": 100})
            made = n0.createoffer({"asset": name + "!", "quantity": 1}, {"coins": 100}, {"allow_owner_token": True})
            n0.generate(1)
            sync_blocks(self.nodes)
            d = n1.decodeoffer(made["offer"])
            assert_equal(d["give"]["kind"], "owner token")
            assert WARN.format(name) in d["warnings"], d["warnings"]
            assert not any("token-controlled" in w for w in made["warnings"] + d["warnings"])
            n0.canceloffer(made["offer"])
            n0.generate(1)
            sync_blocks(self.nodes)


if __name__ == '__main__':
    OffersOwnerTest().main()
