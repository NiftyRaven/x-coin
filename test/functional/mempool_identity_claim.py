#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""An identity-root claim in the mempool of a node that checks its mempool.

A claim (linkxaccount) spends a dummy XID1 prevout that is never a coin. Regtest nodes run with -checkmempool, so
a node that receives the claim from a peer checks every mempool input against its coins: the claim's dummy input
has to pass, without the node stopping on a failed assertion.
"""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal


class MempoolIdentityClaimTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [["-assetindex", "-checkmempool=1"], ["-assetindex", "-checkmempool=1"]]

    def run_test(self):
        n0, n1 = self.nodes
        n0.generate(451)  # assets are active from here on regtest
        self.sync_all()

        n0.mockxsignin("claimer")
        claim = n0.linkxaccount("claimer")
        tx = n0.getrawtransaction(claim["txid"], True)
        # the claim's one input is the dummy XID1 prevout, not a coin
        assert_equal(len(tx["vin"]), 1)
        assert_equal(n1.gettxout(tx["vin"][0]["txid"], tx["vin"][0]["vout"], True), None)

        self.sync_all()  # the peer takes the claim into its mempool and checks it
        assert claim["txid"] in n1.getrawmempool()
        n0.sendtoaddress(n1.getnewaddress(), 1)  # one more check, with another transaction next to it
        self.sync_all()
        n1.generate(1)
        self.sync_all()
        assert_equal(n0.getrawmempool(), [])
        assert_equal(n1.listassets("CLAIMER"), ["CLAIMER"])


if __name__ == '__main__':
    MempoolIdentityClaimTest().main()
