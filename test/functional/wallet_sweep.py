#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Send-all includes dust. Consolidate spends a whole address."""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, Decimal


class SweepTest(RavenTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [["-acceptnonstdtxn"]]

    def run_test(self):
        node = self.nodes[0]
        node.generate(101)

        utxo = node.listunspent()[0]
        source = node.getnewaddress()
        change = node.getnewaddress()
        dust = Decimal("0.00000500")
        fee = Decimal("0.01")
        change_amt = utxo["amount"] - dust - fee
        raw = node.createrawtransaction(
            [{"txid": utxo["txid"], "vout": utxo["vout"]}],
            {source: dust, change: change_amt})
        signed = node.signrawtransaction(raw)
        assert signed["complete"]
        node.sendrawtransaction(signed["hex"])
        node.generate(1)

        node.sendtoaddress(source, 1)
        node.sendtoaddress(source, 2)
        node.generate(1)

        at_source = [u for u in node.listunspent() if u["address"] == source]
        assert_equal(len(at_source), 3)
        assert any(u["amount"] == dust for u in at_source)

        # minimumAmount now actually filters. The dust output is below 1.
        above = node.listunspent(0, 9999999, [source], True, {"minimumAmount": 1})
        assert_equal(len(above), 2)
        assert all(u["amount"] >= 1 for u in above)

        dest = node.getnewaddress()
        before = node.getmempoolinfo()["size"]
        preview = node.sendallfromaddress(source, dest, True)
        assert_equal(preview["preview"], True)
        assert_equal(preview["inputs"], 3)
        assert_equal(preview["txids"], [])
        assert_equal(node.getmempoolinfo()["size"], before)
        assert_equal(Decimal(str(preview["result"])) + Decimal(str(preview["fee"])) + Decimal(str(preview["change"])), Decimal(str(preview["input_amount"])))
        assert_equal(Decimal(str(preview["input_amount"])), dust + Decimal(3))

        sent = node.sendallfromaddress(source, dest)
        assert_equal(sent["preview"], False)
        assert_equal(sent["inputs"], 3)
        assert_equal(len(sent["txids"]), sent["transactions"])
        assert_equal([u for u in node.listunspent(0, 9999999) if u["address"] == source], [])

        node.generate(1)
        arrived = [u for u in node.listunspent() if u["address"] == dest]
        assert len(arrived) >= 1
        assert sum(u["amount"] for u in arrived) == Decimal(sent["result"])

        fragment = node.getnewaddress()
        node.sendtoaddress(fragment, Decimal("0.1"))
        node.sendtoaddress(fragment, Decimal("0.1"))
        node.sendtoaddress(fragment, Decimal("0.1"))
        pieces = [u for u in node.listunspent(0, 9999999) if u["address"] == fragment]
        assert_equal(len(pieces), 3)

        pooled = node.getmempoolinfo()["size"]
        look = node.consolidatexfer(fragment, True)
        assert_equal(look["preview"], True)
        assert_equal(look["inputs"], 3)
        assert_equal(node.getmempoolinfo()["size"], pooled)

        done = node.consolidatexfer(fragment)
        assert_equal(done["inputs"], 3)
        assert_equal([u for u in node.listunspent(0, 9999999) if u["address"] == fragment], [])
        assert done["transactions"] >= 1
        assert_equal(Decimal(str(done["result"])) + Decimal(str(done["fee"])) + Decimal(str(done["change"])), Decimal(str(done["input_amount"])))
        for batch in done["batches"]:
            assert batch["destination"] != fragment


if __name__ == "__main__":
    SweepTest().main()
