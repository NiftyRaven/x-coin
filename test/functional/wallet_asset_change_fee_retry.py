#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""An asset transfer keeps its asset change when the wallet rebuilds the transaction for the fee.

CreateTransaction loops until the fee is right. When a pass ends with no coin change and more fee than needed, the next
pass keeps the inputs (pick_new_inputs = false) and adds a coin change output. The asset amounts of the selected asset
inputs were kept only for the pass that picked them, so that next pass wrote no asset change: the transaction spent the
whole asset coin, sent only the recipient's amount, and the mempool refused it ("Assets would be burnt").

The wallet here holds coinbases from every halving (many of them a few satoshis) at a high fee rate, as on a long
regtest chain, which makes the fee loop take that path often.
"""
import time
from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal


class WalletAssetChangeFeeRetryTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.extra_args = [[], ["-fallbackfee=0.01"], []]

    def run_test(self):
        n0, n1, n2 = self.nodes
        n0.generate(150)
        while n0.getblockchaininfo()["bip9_softforks"].get("assets", {"status": "active"})["status"] != "active":
            n0.generate(50)
        self.sync_all()
        n0.issue("CHANGEFEE", 100000)
        n0.generate(1)
        self.sync_all()
        # node 1's coins: the coinbases of a long regtest chain, from 5000 down to a few satoshis and then nothing
        # (halving every 150 blocks; from height 4950 on a coinbase pays only the fees)
        # (mock time moves a minute per block, so that the block times stay below two hours ahead)
        t = int(time.time())
        for _ in range(60):
            t += 100 * 60
            for n in self.nodes:
                n.setmocktime(t)
            n1.generate(100)
        self.sync_all()
        n0.generate(101)
        self.sync_all()
        a1 = n1.getnewaddress()
        n0.transfer("CHANGEFEE", 100000, a1)
        n0.generate(1)
        self.sync_all()
        assert_equal(n1.listmyassets("CHANGEFEE")["CHANGEFEE"], 100000)

        sent = 0
        rounds = 40
        for i in range(rounds):
            to = n2.getnewaddress()
            n1.transfer("CHANGEFEE", 1, to)
            sent += 1
            if i % 4 == 3:
                n1.generate(1)
                self.sync_all()
        n1.generate(1)
        self.sync_all()
        assert_equal(n1.listmyassets("CHANGEFEE")["CHANGEFEE"], 100000 - sent)
        assert_equal(n2.listmyassets("CHANGEFEE")["CHANGEFEE"], sent)
        self.log.info("%d asset transfers from a wallet of small coins kept their asset change", rounds)


if __name__ == '__main__':
    WalletAssetChangeFeeRetryTest().main()
