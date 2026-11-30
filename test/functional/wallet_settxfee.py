#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test the limits of settxfee."""

from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error


class SetTxFeeTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def run_test(self):
        self.log.info('Check that settxfee refuses a fee the wallet would not use')
        self.restart_node(0, extra_args=['-mintxfee=0.02', '-minrelaytxfee=0.01'])
        assert_raises_rpc_error(-8, "The fee can't be less than the minimum of 0.02000000", self.nodes[0].settxfee, 0.0199)
        assert_equal(self.nodes[0].getwalletinfo()['paytxfee'], 0)
        self.restart_node(0, extra_args=['-mintxfee=0.01', '-minrelaytxfee=0.03'])
        assert_raises_rpc_error(-8, "The fee can't be less than the minimum of 0.03000000", self.nodes[0].settxfee, 0.0299)
        assert_equal(self.nodes[0].getwalletinfo()['paytxfee'], 0)
        self.nodes[0].settxfee(0.03)
        assert_equal(self.nodes[0].getwalletinfo()['paytxfee'], Decimal('0.03'))
        self.nodes[0].settxfee(0)
        assert_equal(self.nodes[0].getwalletinfo()['paytxfee'], 0)


if __name__ == '__main__':
    SetTxFeeTest().main()
