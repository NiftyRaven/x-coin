#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Asset RPCs refuse script (P2SH) destinations up front.

X Coin keeps asset outputs on pay-to-public-key-hash scripts. Sending an asset to a script address used to fail late,
with the wallet's misleading "Transaction amount too small". Every asset RPC that creates an asset output for an
address (transfer, transferfromaddress, transferfromaddresses, issue, issueunique, reissue, and the asset change and
owner-token change addresses) now refuses a script address with a clear error and spends nothing.
"""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error

MSG = "Assets can only be sent to pay-to-public-key-hash addresses"


class AssetP2SHDestinationTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-assetindex"]]

    def run_test(self):
        n0 = self.nodes[0]
        n0.generate(130)  # past the open lottery and coinbase maturity
        n0.linkxaccount("testnode0")  # the mock X sign-in claims the identity root TESTNODE0
        n0.generate(1)
        holder = n0.getnewaddress()
        n0.issue("TESTNODE0/GOLD", 1000, holder, "", 0, True, False)
        n0.generate(1)
        assert_equal(n0.listassetbalancesbyaddress(holder)["TESTNODE0/GOLD"], 1000)

        p2sh = n0.createmultisig(1, [n0.validateaddress(holder)["pubkey"]])["address"]
        assert n0.validateaddress(p2sh)["isscript"]
        p2pkh = n0.getnewaddress()
        balance_before = n0.getbalance()

        self.log.info("transfer, transferfromaddress, transferfromaddresses to a script address")
        assert_raises_rpc_error(-5, MSG, n0.transfer, "TESTNODE0/GOLD", 1, p2sh)
        assert_raises_rpc_error(-5, MSG, n0.transferfromaddress, "TESTNODE0/GOLD", holder, 1, p2sh)
        assert_raises_rpc_error(-5, MSG, n0.transferfromaddresses, "TESTNODE0/GOLD", [holder], 1, p2sh)

        self.log.info("asset change to a script address")
        assert_raises_rpc_error(-5, MSG, n0.transfer, "TESTNODE0/GOLD", 1, p2pkh, "", 0, "", p2sh)

        self.log.info("issue, issueunique, reissue to a script address, and owner-token change to one")
        assert_raises_rpc_error(-5, MSG, n0.issue, "TESTNODE0/SILVER", 10, p2sh, "", 0, True, False)
        assert_raises_rpc_error(-5, MSG, n0.issue, "TESTNODE0/SILVER", 10, p2pkh, p2sh, 0, True, False)
        assert_raises_rpc_error(-5, MSG, n0.issueunique, "TESTNODE0", ["t1"], None, p2sh)
        assert_raises_rpc_error(-5, MSG, n0.reissue, "TESTNODE0/GOLD", 5, p2sh)
        assert_raises_rpc_error(-5, MSG, n0.reissue, "TESTNODE0/GOLD", 5, p2pkh, p2sh)

        self.log.info("nothing was spent")
        assert_equal(n0.getrawmempool(), [])
        assert_equal(n0.getbalance(), balance_before)
        assert_equal(n0.listassetbalancesbyaddress(holder)["TESTNODE0/GOLD"], 1000)

        self.log.info("ordinary addresses still work")
        n0.transfer("TESTNODE0/GOLD", 7, p2pkh)
        n0.generate(1)
        assert_equal(n0.listassetbalancesbyaddress(p2pkh)["TESTNODE0/GOLD"], 7)


if __name__ == '__main__':
    AssetP2SHDestinationTest().main()
