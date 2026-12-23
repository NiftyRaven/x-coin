#!/usr/bin/env python3
# Copyright (c) 2017-2020 The Raven Core developers
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""X Coin removed restricted assets: check that createrawtransaction refuses to build them.

Ravencoin's test built restricted issues, reissues, qualifiers, tags and freezes with createrawtransaction.
X Coin removed those features by design (docs/ASSETS.md, docs/FORK.md), and createrawtransaction refuses every one of
their output keys. This test checks each key. What consensus does with such a transaction built by hand is not tested
here (it is an open question for the X Coin maintainers).
"""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_raises_rpc_error
from test_framework.xcoin_assets import ISSUE_RESTRICTED_BURN

REMOVED_KEYS = {
    "issue_restricted": {"asset_name": "$TESTNODE0", "asset_quantity": 1, "verifier_string": "true", "units": 0,
                         "reissuable": 1, "has_ipfs": 0},
    "reissue_restricted": {"asset_name": "$TESTNODE0", "asset_quantity": 1},
    "issue_qualifier": {"asset_name": "#QUALIFIER", "asset_quantity": 1},
    "tag_addresses": {"qualifier": "#QUALIFIER", "addresses": []},
    "untag_addresses": {"qualifier": "#QUALIFIER", "addresses": []},
    "freeze_addresses": {"asset_name": "$TESTNODE0", "addresses": []},
    "unfreeze_addresses": {"asset_name": "$TESTNODE0", "addresses": []},
    "freeze_asset": {"asset_name": "$TESTNODE0"},
    "unfreeze_asset": {"asset_name": "$TESTNODE0"},
}


class RawRestrictedAssetsTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def run_test(self):
        n0 = self.nodes[0]
        n0.generate(150)
        unspent = n0.listunspent()[0]
        inputs = [{k: unspent[k] for k in ['txid', 'vout']}]
        to_address = n0.getnewaddress()
        for key, data in REMOVED_KEYS.items():
            self.log.info("createrawtransaction refuses %s" % key)
            outputs = {ISSUE_RESTRICTED_BURN: 1500, to_address: {key: data}}
            assert_raises_rpc_error(-8, "Restricted assets were removed", n0.createrawtransaction, inputs, outputs)


if __name__ == '__main__':
    RawRestrictedAssetsTest().main()
