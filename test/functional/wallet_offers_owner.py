#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Owner tokens in offers on X Coin: the identity root's owner token and a sub-asset's. createoffer refuses them without
allow_owner_token and decodeoffer warns, with texts that say what the token does on X Coin, and the test checks that
the texts hold: an identity root can't be reissued; whoever holds a sub-asset's owner token can reissue it; creating
sub-assets and unique assets needs the owner token, and the wallet builds them only for the root's signed-in X account.

wallet_offers.py issues root assets, which X Coin users can't; this test takes the root through the regtest X sign-in
mock (-xoauthmock in the framework, mockxsignin + linkxaccount). The nodes meet once the claim is in a block.
"""
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes_bi, sync_blocks, sync_mempools

WALLET_RULE = "X Coin wallets let the holder do that only when signed in with {root}'s X account (a wallet rule, not a network rule)"
ROOT_TEXT = ("{root} is an identity root and can't be reissued. Creating {root}'s sub-assets and unique assets needs this token, "
             "so {root}'s X account can't create any while someone else holds it; " + WALLET_RULE)
SUB_TEXT = "whoever holds it can reissue {name}; creating {name}'s sub-assets and unique assets needs it too, and " + WALLET_RULE
FIXED_TEXT = "{name} can't be reissued any more; creating {name}'s sub-assets and unique assets needs it too, and " + WALLET_RULE


def owner_text(root, name, reissuable=True):
    if name == root:
        return ROOT_TEXT.format(root=root)
    return (SUB_TEXT if reissuable else FIXED_TEXT).format(root=root, name=name)


class OffersOwnerTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [["-assetindex", "-txindex", "-fallbackfee=0.01"] for _ in range(2)]

    def setup_network(self):
        self.setup_nodes()  # apart until the claim is in a block (relaying a claim needs fix/mempool-xid1-check)

    def mine(self):
        self.nodes[0].generate(1)
        sync_blocks(self.nodes)

    def give(self, src, dst, asset):
        src.transfer(asset, 1, dst.getnewaddress())
        sync_mempools(self.nodes)
        self.mine()
        assert_equal(dst.listmyassets(asset).get(asset, 0), 1)

    def run_test(self):
        n0, n1 = self.nodes
        n0.generate(451)
        n0.mockxsignin("tok")
        root = n0.linkxaccount("tok")["asset"]
        n0.generate(1)
        connect_nodes_bi(self.nodes, 0, 1)
        sync_blocks(self.nodes)
        assert root in n0.listmyassets(), n0.listmyassets()
        coin, fixed = root + "/COIN", root + "/FIXED"
        n0.issue(coin, 10)
        n0.issue(fixed, 10, "", "", 0, False)
        n0.sendtoaddress(n1.getnewaddress(), 1000)
        self.mine()
        assert_equal(n0.getassetdata(root)["reissuable"], 0)

        for name, reissuable in ((root, False), (coin, True), (fixed, False)):
            self.log.info("Texts for the owner token " + name + "!")
            text = owner_text(root, name, reissuable)
            assert_raises_rpc_error(-4, name + "! is an owner token: " + text + ". Set allow_owner_token to offer it anyway",
                                    n0.createoffer, {"asset": name + "!", "quantity": 1}, {"coins": 100})
            made = n0.createoffer({"asset": name + "!", "quantity": 1}, {"coins": 100}, {"allow_owner_token": True})
            self.mine()
            d = n1.decodeoffer(made["offer"])
            assert_equal(d["give"]["kind"], "owner token")
            assert "the offer gives away the owner token " + name + "!: " + text in d["warnings"], d["warnings"]
            # the old texts promised what X Coin doesn't give
            assert not any("token-controlled" in w or "create its sub-assets" in w for w in made["warnings"] + d["warnings"])
            n0.canceloffer(made["offer"])
            self.mine()

        self.log.info("The identity root can't be reissued, by the root's account or anybody")
        assert_raises_rpc_error(-25, "reissuable is set to false", n0.reissue, root, 1, n0.getnewaddress())
        self.log.info("A sub-asset's owner token held elsewhere: the holder reissues, but creates nothing without the root's X account")
        self.give(n0, n1, coin + "!")
        n1.reissue(coin, 5, n1.getnewaddress())
        self.mine()
        assert_equal(n1.listmyassets(coin)[coin], 5)
        assert_raises_rpc_error(-8, "Claim your main asset first", n1.issue, coin + "/DEEP", 1)
        assert_raises_rpc_error(-8, "Claim your main asset first", n1.issueunique, coin, ["ONE"])
        # and the root's account can't create under it while the token is away
        assert_raises_rpc_error(-32600, "Wallet doesn't have asset: " + coin + "!", n0.issue, coin + "/DEEP", 1)
        self.give(n1, n0, coin + "!")
        n0.issue(coin + "/DEEP", 1)
        self.mine()
        self.log.info("A sub-asset that is no longer reissuable")
        assert_raises_rpc_error(-25, "reissuable is set to false", n0.reissue, fixed, 1, n0.getnewaddress())

        self.log.info("The identity root's owner token held elsewhere: no reissue, and nobody's wallet creates under it")
        self.give(n0, n1, root + "!")
        assert_raises_rpc_error(-25, "reissuable is set to false", n1.reissue, root, 1, n1.getnewaddress())
        assert_raises_rpc_error(-8, "Claim your main asset first", n1.issue, root + "/NEW", 1)
        assert_raises_rpc_error(-8, "Claim your main asset first", n1.issueunique, root, ["TWO"])
        assert_raises_rpc_error(-32600, "Wallet doesn't have asset: " + root + "!", n0.issue, root + "/NEW", 1)
        assert_raises_rpc_error(-32600, "Wallet doesn't have asset: " + root + "!", n0.issueunique, root, ["TWO"])
        self.give(n1, n0, root + "!")
        n0.issue(root + "/NEW", 1)
        n0.issueunique(root, ["TWO"])
        self.mine()
        assert root + "#TWO" in n0.listmyassets()


if __name__ == '__main__':
    OffersOwnerTest().main()
