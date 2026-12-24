#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Flags in RPC results are JSON booleans (true/false), not the numbers 1/0.

One node. Checks every call that used to write a C++ bool through the int overload of UniValue:
logging, testmempoolaccept "allowed", the asset part of a decoded script ("reissuable": getrawtransaction,
decoderawtransaction, decodescript, gettxout, getblock 2) for an issue and a reissue, and "mine" in postask and
listmarket. Python's True == 1, so each check looks at the type.
"""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal


def assert_bool(value, what):
    assert type(value) is bool, "%s is %r (%s), not a JSON boolean" % (what, value, type(value).__name__)


class JsonBooleansTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def asset_outputs(self, tx):
        return [o for o in tx["vout"] if "asset" in o["scriptPubKey"] and "reissuable" in o["scriptPubKey"]["asset"]]

    def check_decoded(self, txid, what):
        n = self.nodes[0]
        tx = n.getrawtransaction(txid, True)
        outs = self.asset_outputs(tx)
        assert outs, "%s: no asset output with reissuable" % what
        for o in outs:
            assert_bool(o["scriptPubKey"]["asset"]["reissuable"], what + " getrawtransaction reissuable")
        for o in self.asset_outputs(n.decoderawtransaction(tx["hex"])):
            assert_bool(o["scriptPubKey"]["asset"]["reissuable"], what + " decoderawtransaction reissuable")
        d = n.decodescript(outs[0]["scriptPubKey"]["hex"])
        assert_bool(d["asset"]["reissuable"], what + " decodescript reissuable")
        txo = n.gettxout(txid, outs[0]["n"])
        assert_bool(txo["scriptPubKey"]["asset"]["reissuable"], what + " gettxout reissuable")
        block = n.getblock(tx["blockhash"], 2)
        btx = [t for t in block["tx"] if t["txid"] == txid][0]
        for o in self.asset_outputs(btx):
            assert_bool(o["scriptPubKey"]["asset"]["reissuable"], what + " getblock reissuable")

    def run_test(self):
        n = self.nodes[0]

        self.log.info("logging: every category is a boolean")
        for k, v in n.logging().items():
            assert_bool(v, "logging " + k)

        n.generate(432)

        self.log.info("testmempoolaccept: allowed")
        raw = n.createrawtransaction([], {n.getnewaddress(): 1})
        signed = n.signrawtransaction(n.fundrawtransaction(raw)["hex"])["hex"]
        r = n.testmempoolaccept([signed])[0]
        assert_equal(r["allowed"], True)
        assert_bool(r["allowed"], "testmempoolaccept allowed")

        self.log.info("Asset scripts: reissuable after an issue and a reissue")
        root = n.linkxaccount()["asset"]
        n.generate(1)
        sub = root + "/FLAGS"
        txid = n.issue(sub, 100, "", "", 0, True)[0]
        n.generate(1)
        self.check_decoded(txid, "issue")
        txid = n.reissue(sub, 10, n.getnewaddress(), "", False)[0]
        n.generate(1)
        self.check_decoded(txid, "reissue")
        assert_equal(n.getrawtransaction(txid, True) is not None, True)

        self.log.info("Market: mine in postask and listmarket")
        ask = n.postask(sub, 5)
        assert_equal(ask["mine"], True)
        assert_bool(ask["mine"], "postask mine")
        asks = n.listmarket(sub)
        assert asks, "listmarket shows the ask"
        for a in asks:
            assert_bool(a["mine"], "listmarket mine")


if __name__ == '__main__':
    JsonBooleansTest().main()
