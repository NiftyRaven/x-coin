#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Test PayJoin (BIP 78) between two wallets: node 0 sends, node 1 receives on its loopback endpoint (-payjoinport).

Coins only: originals with asset outputs are refused. Also: sender fallback to the original, receiver fallback
broadcast, the BIP 78 error answers, the helper RPCs for external transports, and the sender checks.
"""

import http.server
import json
import os
import threading
import time
import urllib.error
import urllib.request

from decimal import Decimal
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_greater_than, assert_raises_rpc_error, connect_nodes_bi, p2p_port

SCHEME = "raven"
ASSET = "PAYJOINASSET"


class PayjoinTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.port = p2p_port(7)
        self.extra_args = [["-fallbackfee=0.01"],
                           ["-fallbackfee=0.01", "-payjoinport=%d" % self.port, "-payjoinfallback=5"]]

    def setup_network(self):
        self.setup_nodes()
        connect_nodes_bi(self.nodes, 0, 1)

    def mine(self, n=1):
        self.sync_all()
        self.nodes[0].generate(n)
        self.sync_all()

    def post(self, path, body, query="v=1", method="POST"):
        url = "http://127.0.0.1:%d%s%s" % (self.port, path, ("?" + query) if query else "")
        req = urllib.request.Request(url, data=body.encode() if body is not None else None, method=method,
                                     headers={"Content-Type": "text/plain"})
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                return r.status, r.read().decode(), dict(r.headers)
        except urllib.error.HTTPError as e:
            return e.code, e.read().decode(), dict(e.headers)

    def run_test(self):
        sender, receiver = self.nodes
        for _ in range(18):  # assets activate on regtest after these; in pieces for slow machines
            sender.generate(25)
        self.sync_all()
        receiver.generate(5)  # coins of its own to add
        self.mine(101)
        for _ in range(4):
            sender.sendtoaddress(receiver.getnewaddress(), 3)
        self.mine()

        self.test_basic()
        self.test_rbf_sequence()
        self.test_session_used()
        self.test_oversized_answer()
        self.test_endpoint_rules()
        self.test_helpers_and_sender_checks()
        self.test_receiver_refusals()
        self.test_assets_refused()
        self.test_receiver_holds_assets()
        self.test_restricted_refused()
        self.test_receiver_fallback()

    def test_basic(self):
        self.log.info("PayJoin between two wallets")
        sender, receiver = self.nodes
        session = receiver.payjoinreceive(10, "shop")
        uri = session["uri"]
        assert uri.startswith(SCHEME + ":" + session["address"] + "?amount=10")
        assert "pjos=0" in uri
        assert_equal(session["endpoint"], "http://127.0.0.1:%d/pj/%s" % (self.port, session["session"]))
        before_r = receiver.getbalance()
        res = sender.payjoinsend(uri)
        assert_equal(res["payjoin"], True)
        assert res["txid"] != res["original_txid"]
        self.sync_all()
        tx = receiver.getrawtransaction(res["txid"], True)
        prev_receiver = [vin for vin in tx["vin"] if receiver.gettransaction(vin["txid"])["details"]
                         and any(d["category"] in ("receive", "generate") and d["vout"] == vin["vout"]
                                 for d in receiver.gettransaction(vin["txid"])["details"])]
        assert_equal(len(prev_receiver), 1)
        self.mine()
        delta = receiver.getbalance() - before_r
        # the receiver gets the payment; at most a few satoshis go to its own input's fee
        assert delta <= Decimal("10") and delta >= Decimal("9.9999"), delta
        assert_equal(len({vin["sequence"] for vin in tx["vin"]}), 1)
        self.payjoin_txid = res["txid"]

    def test_rbf_sequence(self):
        self.log.info("Sequence: the receiver copies the sender's (replaceable)")
        sender, receiver = self.nodes
        uri = receiver.payjoinreceive(1)["uri"]
        res = sender.payjoinsend(uri, {"replaceable": True})
        assert_equal(res["payjoin"], True)
        tx = sender.getrawtransaction(res["txid"], True)
        assert_equal({vin["sequence"] for vin in tx["vin"]}, {0xfffffffd})
        self.mine()

    def test_session_used(self):
        self.log.info("A session takes one original; then the sender falls back")
        sender, receiver = self.nodes
        uri = receiver.payjoinreceive(2)["uri"]
        assert_equal(sender.payjoinsend(uri)["payjoin"], True)
        res = sender.payjoinsend(uri)
        assert_equal(res["payjoin"], False)
        assert_equal(res["error"], "unavailable")
        assert_equal(res["txid"], res["original_txid"])
        res = sender.payjoinsend(uri, {"fallback": False})
        assert_equal(res["payjoin"], False)
        assert "txid" not in res
        self.mine()

    def test_oversized_answer(self):
        self.log.info("An answer larger than a proposal can be is not read: the sender falls back to the original")
        sender, receiver = self.nodes
        addr = receiver.getnewaddress()

        class Big(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                self.rfile.read(int(self.headers.get("Content-Length", 0)))
                body = b"A" * 300000
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        srv = http.server.HTTPServer(("127.0.0.1", 0), Big)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        try:
            uri = "%s:%s?amount=1&pj=http://127.0.0.1:%d/pj/big" % (SCHEME, addr, srv.server_address[1])
            res = sender.payjoinsend(uri)
            assert_equal(res["payjoin"], False)
            assert_equal(res["error"], "transport")
            assert_equal(res["txid"], res["original_txid"])
        finally:
            srv.shutdown()
        self.mine()

    def test_endpoint_rules(self):
        self.log.info("Endpoint: loopback only, POST /pj/<id> only, BIP 78 errors")
        sender, receiver = self.nodes
        addr = receiver.getnewaddress()
        assert_raises_rpc_error(-8, "loopback", sender.payjoinsend,
                                "%s:%s?amount=1&pj=https://example.com/pj" % (SCHEME, addr))
        assert_raises_rpc_error(-8, "loopback", sender.payjoinsend,
                                "%s:%s?amount=1&pj=http://10.0.0.1:%d/pj/x" % (SCHEME, addr, self.port))
        assert_raises_rpc_error(-8, "no PayJoin endpoint", sender.payjoinsend, "%s:%s?amount=1" % (SCHEME, addr))
        assert_raises_rpc_error(-8, "req-foo", sender.payjoinsend,
                                "%s:%s?amount=1&req-foo=1&pj=http://127.0.0.1:1/pj/x" % (SCHEME, addr))
        status, body, headers = self.post("/", None, None, method="GET")
        assert_equal(status, 405)
        status, body, headers = self.post("/other", "x", None)
        assert_equal(status, 404)
        status, body, headers = self.post("/pj/nosuchsession", "cHNidP8=")
        assert_equal(status, 400)
        assert_equal(json.loads(body)["errorCode"], "unavailable")
        assert_equal(headers.get("Access-Control-Allow-Origin"), "*")
        session = receiver.payjoinreceive(1)
        status, body, headers = self.post("/pj/" + session["session"], "cHNidP8=", "v=2")
        assert_equal(status, 400)
        err = json.loads(body)
        assert_equal(err["errorCode"], "version-unsupported")
        assert_equal(err["supported"], [1])
        status, body, headers = self.post("/pj/" + session["session"], "notapsbt")
        assert_equal(json.loads(body)["errorCode"], "original-psbt-rejected")

    def test_helpers_and_sender_checks(self):
        self.log.info("Helpers for external transports; sender checks")
        sender, receiver = self.nodes
        addr = receiver.getnewaddress()
        uri = "%s:%s?amount=4&pj=%s" % (SCHEME, addr, "http%3A%2F%2F127.0.0.1%3A1%2Fpj%2Fx")
        orig = sender.payjoincreateoriginal(uri)
        assert_equal(orig["endpoint"], "http://127.0.0.1:1/pj/x")
        assert orig["query"].startswith("v=1&additionalfeeoutputindex=")
        assert "disableoutputsubstitution=true" in orig["query"]
        res = receiver.payjoinprocessoriginal(orig["psbt"], addr, orig["query"], 4)
        assert_equal(res["ok"], True)
        proposal = res["proposal"]
        dec = sender.decodepsbt(proposal)
        assert_equal(len(dec["tx"]["vin"]), len(sender.decodepsbt(orig["psbt"])["tx"]["vin"]) + 1)
        if os.getenv("PAYJOIN_VECTORS_OUT"):
            with open(os.getenv("PAYJOIN_VECTORS_OUT"), "w", encoding="utf8") as f:
                json.dump({"original": orig["psbt"], "proposal": proposal, "address": addr,
                           "payment_script": receiver.validateaddress(addr)["scriptPubKey"],
                           "query": orig["query"]}, f, indent=1)
        bad = sender.payjoinsignproposal(orig["psbt"], proposal, addr, orig["query"].split("&minfeerate")[0] + "&minfeerate=100000")
        assert_equal(bad["ok"], False)
        assert_equal(bad["error"], "fee-rate-below-min")
        bad = sender.payjoinsignproposal(orig["psbt"], proposal, sender.getnewaddress(), orig["query"])
        assert_equal(bad["ok"], False)
        good = sender.payjoinsignproposal(orig["psbt"], proposal, addr, orig["query"])
        assert_equal(good["ok"], True)
        sender.sendrawtransaction(good["hex"])
        self.mine()

    def test_receiver_refusals(self):
        self.log.info("Receiver: its own coins, seen inputs, too little")
        sender, receiver = self.nodes
        addr = receiver.getnewaddress()
        own = receiver.payjoincreateoriginal("%s:%s?amount=1&pj=http://127.0.0.1:1/x" % (SCHEME, addr))
        res = receiver.payjoinprocessoriginal(own["psbt"], addr, own["query"])
        assert_equal(res["ok"], False)
        assert_equal(res["errorCode"], "original-psbt-rejected")
        assert "coin of the receiver" in res["message"]

        orig = sender.payjoincreateoriginal("%s:%s?amount=1&pj=http://127.0.0.1:1/x" % (SCHEME, addr))
        res = receiver.payjoinprocessoriginal(orig["psbt"], addr, orig["query"], 2)
        assert_equal(res["ok"], False)
        assert "less than was asked" in res["message"]
        assert_equal(receiver.payjoinprocessoriginal(orig["psbt"], addr, orig["query"])["ok"], True)
        res = receiver.payjoinprocessoriginal(orig["psbt"], addr, orig["query"])
        assert_equal(res["ok"], False)
        assert "seen before" in res["message"]
        res = receiver.payjoinprocessoriginal(orig["psbt"], receiver.getnewaddress(), orig["query"])
        assert_equal(res["ok"], False)
        assert "does not pay" in res["message"]
        # an unsigned original is not broadcastable
        unsigned = sender.walletcreatefundedpsbt([], [{addr: 1}])["psbt"]
        res = receiver.payjoinprocessoriginal(unsigned, addr)
        assert_equal(res["ok"], False)
        assert "not finalized" in res["message"]
        assert_raises_rpc_error(-5, "not this wallet's", receiver.payjoinprocessoriginal, orig["psbt"], sender.getnewaddress())

    def test_assets_refused(self):
        self.log.info("Assets cannot take part")
        sender, receiver = self.nodes
        sender.issue(ASSET, 100)
        self.mine()
        addr = receiver.getnewaddress()
        psbt = sender.walletcreatefundedpsbt([], [{addr: {"transfer": {ASSET: 1}}}, {addr: 1}])["psbt"]
        signed = sender.walletprocesspsbt(psbt, True, "ALL", False, True)
        assert_equal(signed["complete"], True)
        res = receiver.payjoinprocessoriginal(signed["psbt"], addr)
        assert_equal(res["ok"], False)
        assert_equal(res["errorCode"], "original-psbt-rejected")
        assert "asset" in res["message"]
        # a session paid with an asset transfer gets the same answer from the endpoint
        session = receiver.payjoinreceive()
        psbt = sender.walletcreatefundedpsbt([], [{session["address"]: {"transfer": {ASSET: 1}}}, {session["address"]: 1}])["psbt"]
        signed = sender.walletprocesspsbt(psbt, True, "ALL", False, True)
        status, body, headers = self.post("/pj/" + session["session"], signed["psbt"])
        assert_equal(status, 400)
        assert_equal(json.loads(body)["errorCode"], "original-psbt-rejected")

    def test_receiver_holds_assets(self):
        self.log.info("A receiver holding assets adds a plain coin, never an asset")
        sender, receiver = self.nodes
        for _ in range(3):
            sender.transfer(ASSET, 5, receiver.getnewaddress())
        self.mine()
        res = sender.payjoinsend(receiver.payjoinreceive(1)["uri"])
        assert_equal(res["payjoin"], True)
        tx = sender.getrawtransaction(res["txid"], True)
        for vin in tx["vin"]:
            prev = sender.getrawtransaction(vin["txid"], True)["vout"][vin["vout"]]["scriptPubKey"]
            assert_equal(prev["type"], "pubkeyhash")
        assert all(o["scriptPubKey"]["type"] == "pubkeyhash" for o in tx["vout"])
        self.mine()

    def test_restricted_refused(self):
        self.log.info("Restricted assets (and so frozen holders) cannot take part")
        sender, receiver = self.nodes
        sender.issue("PJCORP", 1, "", "", 0, True)
        sender.issuequalifierasset("#PJKYC", 5)
        self.mine()
        holder = receiver.getnewaddress()
        issuer = sender.getnewaddress()
        sender.addtagtoaddress("#PJKYC", holder)
        sender.addtagtoaddress("#PJKYC", issuer)
        self.mine()
        sender.issuerestrictedasset("$PJCORP", 1000, "#PJKYC", issuer, "", 0, True)
        self.mine()
        psbt = sender.walletcreatefundedpsbt([], [{holder: {"transfer": {"$PJCORP": 10}}}, {holder: 1}])["psbt"]
        signed = sender.walletprocesspsbt(psbt, True, "ALL", False, True)
        assert_equal(signed["complete"], True)
        res = receiver.payjoinprocessoriginal(signed["psbt"], holder)
        assert_equal(res["ok"], False)
        assert_equal(res["errorCode"], "original-psbt-rejected")
        # a tag (null-asset data output) is refused too
        psbt = sender.walletcreatefundedpsbt([], [{"n1addTagBurnXXXXXXXXXXXXXXXXX5oLMH": Decimal("0.1")},
                                                  {holder: 1},
                                                  {issuer: {"tag_addresses": {"qualifier": "#PJKYC", "addresses": [holder], "change_quantity": 5}}}])["psbt"]
        signed = sender.walletprocesspsbt(psbt, True, "ALL", False, True)
        res = receiver.payjoinprocessoriginal(signed["psbt"], holder)
        assert_equal(res["ok"], False)
        assert "asset" in res["message"]

    def test_receiver_fallback(self):
        self.log.info("Receiver broadcasts the original when the PayJoin does not appear")
        sender, receiver = self.nodes
        session = receiver.payjoinreceive(1)
        orig = sender.payjoincreateoriginal(session["uri"])
        status, body, headers = self.post("/pj/" + session["session"], orig["psbt"], orig["query"])
        assert_equal(status, 200)
        assert_equal(headers.get("Access-Control-Allow-Origin"), "*")
        original_txid = sender.decoderawtransaction(orig["hex"])["txid"]
        assert original_txid not in receiver.getrawmempool()
        deadline = time.time() + 30
        while original_txid not in receiver.getrawmempool() and time.time() < deadline:
            time.sleep(0.5)
        assert original_txid in receiver.getrawmempool()
        self.mine()
        assert_greater_than(receiver.gettransaction(original_txid)["confirmations"], 0)


if __name__ == '__main__':
    PayjoinTest().main()
