#!/usr/bin/env python3
# Copyright (c) 2017-2020 The Raven Core developers
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""X Coin removed restricted assets: check that the wallet RPCs are gone.

Ravencoin's test exercised issuerestrictedasset, qualifiers, tags and freezes. X Coin removed restricted assets,
qualifiers, tags and freezes by design (docs/ASSETS.md "Removed. No create, transfer, RPC, or activation.",
docs/FORK.md): the RPCs are unregistered and issue refuses $NAME and #NAME. This test checks that, so nothing brings
them back by accident. The raw-transaction side is in feature_raw_restricted_assets.py.
"""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error
from test_framework.xcoin_assets import claim_identity_root

# Every restricted-asset RPC that Ravencoin 4.x registers
REMOVED_RPCS = [
    "addtagtoaddress", "checkaddressrestriction", "checkaddresstag", "checkglobalrestriction", "freezeaddress",
    "freezerestrictedasset", "getverifierstring", "issuequalifierasset", "issuerestrictedasset",
    "isvalidverifierstring", "listaddressesfortag", "listaddressrestrictions", "listglobalrestrictions",
    "listtagsforaddress", "reissuerestrictedasset", "removetagfromaddress", "transferqualifier", "unfreezeaddress",
    "unfreezerestrictedasset", "viewmyrestrictedaddresses", "viewmytaggedaddresses",
]


class RestrictedAssetsTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def run_test(self):
        n0 = self.nodes[0]
        n0.generate(432)
        root = claim_identity_root(n0, "testnode0")
        n0.generate(1)

        self.log.info("The restricted-asset RPCs are not registered")
        for rpc in REMOVED_RPCS:
            assert_raises_rpc_error(-32601, "Method not found", getattr(n0, rpc))
        help_text = n0.help()
        for rpc in REMOVED_RPCS:
            assert rpc + " " not in help_text and rpc + "\n" not in help_text, rpc

        self.log.info("issue refuses restricted and qualifier names")
        for name in ("$" + root, "#QUALIFIER", "#QUALIFIER/#SUB"):
            assert_raises_rpc_error(-8, "Restricted assets were removed", n0.issue, name)
        assert_equal(n0.getrawmempool(), [])

        self.log.info("Ordinary sub-assets still work")
        n0.issue(root + "/PLAIN", 10)
        n0.generate(1)
        assert_equal(n0.listmyassets(root + "/PLAIN")[root + "/PLAIN"], 10)


if __name__ == '__main__':
    RestrictedAssetsTest().main()
