#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the amount limits of listunspent."""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal


class ListUnspentTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def run_test(self):
        node = self.nodes[0]
        node.generate(101)
        for amount in [1, 2, 3]:
            node.sendtoaddress(node.getnewaddress(), amount)
        node.generate(1)

        amounts = [utxo["amount"] for utxo in node.listunspent()]
        assert len(amounts) >= 4
        low, high = min(amounts), max(amounts)
        for options, expected in [({"minimumAmount": high}, [a for a in amounts if a >= high]),
                                  ({"maximumAmount": low}, [a for a in amounts if a <= low]),
                                  ({"minimumAmount": high + 1}, []),
                                  ({"minimumAmount": 2, "maximumAmount": 3}, [2, 3]),
                                  ({"minimumAmount": low, "maximumAmount": high}, amounts)]:
            found = node.listunspent(1, 9999999, [], True, options)
            assert_equal(sorted(utxo["amount"] for utxo in found), sorted(expected))


if __name__ == '__main__':
    ListUnspentTest().main()
