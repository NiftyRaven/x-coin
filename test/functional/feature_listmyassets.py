#!/usr/bin/env python3
# Copyright (c) 2015-2016 The Bitcoin Core developers
# Copyright (c) 2017-2020 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test listmyassets RPC command."""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_contains_pair
from test_framework.xcoin_assets import claim_identity_root

class ListMyAssetsTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2

    def listmyassets_filter_zeros(self):
        """Sometimes the asset cache will contain zero-quantity holdings for some assets (until they're flushed).
           These shouldn't be returned by listmyassets.
        """

        # activate assets
        self.nodes[0].generate(500)
        self.sync_all()

        assert_equal(0, len(self.nodes[0].listmyassets()))
        assert_equal(0, len(self.nodes[1].listmyassets()))

        # X Coin: a user's own assets live under the identity root its X sign-in claims
        root = claim_identity_root(self.nodes[0], "testnode0")
        self.nodes[0].generate(1)
        self.sync_all()
        roots = self.nodes[0].listmyassets()
        assert_contains_pair(root + "!", 1, roots)
        foo = root + "/FOO"

        self.nodes[0].issue(foo, 1000)
        self.nodes[0].generate(10)
        self.sync_all()

        result = self.nodes[0].listmyassets()
        assert_equal(len(roots) + 2, len(result))
        assert_contains_pair(foo, 1000, result)
        assert_contains_pair(foo + "!", 1, result)

        address_to = self.nodes[1].getnewaddress()
        self.nodes[0].transfer(foo, 1000, address_to)
        self.nodes[0].generate(10)
        self.sync_all()

        # the zero holding of FOO is filtered out
        result = self.nodes[0].listmyassets()
        assert_equal(len(roots) + 1, len(result))
        assert foo not in result
        assert_contains_pair(foo + "!", 1, result)

        result = self.nodes[1].listmyassets()
        assert_equal(1, len(result))
        assert_contains_pair(foo, 1000, result)


    def run_test(self):
        self.listmyassets_filter_zeros()

if __name__ == '__main__':
    ListMyAssetsTest().main()
