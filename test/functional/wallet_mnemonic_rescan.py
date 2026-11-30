#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test that a wallet created from a mnemonic rescans an existing chain."""

import os

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal

MNEMONIC = "climb imitate repair vacant moral analyst barely night enemy fault report funny"


class WalletMnemonicRescanTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-bip44=1", "-mnemonic=" + MNEMONIC]]

    def restore(self, extra_args=None):
        """Recreate the wallet from the mnemonic"""
        self.stop_node(0)
        os.remove(os.path.join(self.nodes[0].datadir, "regtest", "wallet.dat"))
        self.start_node(0, extra_args)

    def run_test(self):
        node = self.nodes[0]

        # Blocks that are much older than the keys of the restored wallet will be
        node.setmocktime(node.getblockheader(node.getblockhash(0))["time"] + 1000)
        address = node.getnewaddress()
        node.generatetoaddress(101, address)
        node.setmocktime(0)
        balance_before_restore = node.getbalance()
        assert balance_before_restore > 0

        self.log.info("A wallet restored from a mnemonic finds its history")
        self.restore()
        assert_equal(node.getbalance(), balance_before_restore)
        assert node.validateaddress(address)["ismine"]

        self.log.info("A later rescan finds it too")
        self.restart_node(0, ["-zapwallettxes=2"])
        assert_equal(node.getbalance(), balance_before_restore)

        self.log.info("A wallet with a new mnemonic does not rescan")
        self.restore(["-bip44=1"])
        assert_equal(node.getbalance(), 0)
        with open(os.path.join(node.datadir, "regtest", "debug.log"), encoding="utf8") as log:
            last_start = log.read().rsplit("Using data directory", 1)[1]
        assert "Rescanning last" not in last_start


if __name__ == "__main__":
    WalletMnemonicRescanTest().main()
