#!/usr/bin/env python3
# Copyright (c) 2018-2019 The Bitcoin Core developers
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Test partially signed transactions (BIP174), with coins and with assets.

The nodes are three signers with a wallet each. node 3 is a coordinator that only watches.
"""

import base64
import json
import os
import random
import struct

from decimal import Decimal
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes_bi, JSONRPCException

BURN_ISSUE = "n1issueAssetXXXXXXXXXXXXXXXXWdnemQ"
BURN_REISSUE = "n1ReissueAssetXXXXXXXXXXXXXXWG9NLd"
BURN_TAG = "n1addTagBurnXXXXXXXXXXXXXXXXX5oLMH"
SWAP = "SINGLE|ANYONECANPAY"


def compact_size(n):
    if n < 253:
        return struct.pack("<B", n)
    if n < 0x10000:
        return b"\xfd" + struct.pack("<H", n)
    return b"\xfe" + struct.pack("<I", n)


class Reader:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def read(self, n):
        assert self.pos + n <= len(self.data)
        self.pos += n
        return self.data[self.pos - n:self.pos]

    def size(self):
        n = self.read(1)[0]
        if n < 253:
            return n
        length = {253: 2, 254: 4, 255: 8}[n]
        return int.from_bytes(self.read(length), "little")

    def map(self):
        result = []
        while True:
            key = self.read(self.size())
            if not key:
                return result
            result.append((key, self.read(self.size())))


class PSBT:
    """Just enough of the format to change a PSBT in ways the node would not."""

    def __init__(self, text):
        reader = Reader(base64.b64decode(text))
        assert_equal(reader.read(5), b"psbt\xff")
        self.globals = reader.map()
        self.maps = []
        while reader.pos < len(reader.data):
            self.maps.append(reader.map())

    def get_tx(self):
        return bytearray(dict(self.globals)[b"\x00"])

    def set_tx(self, tx):
        self.globals = [(k, bytes(tx) if k == b"\x00" else v) for k, v in self.globals]

    def text(self):
        out = b"psbt\xff"
        for records in [self.globals] + self.maps:
            for key, value in records:
                out += compact_size(len(key)) + key + compact_size(len(value)) + value
            out += b"\x00"
        return base64.b64encode(out).decode()


def chain_key():
    return b"\xfc\x06ASSETS\x00"


class PSBTTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 4
        self.extra_args = [["-assetindex", "-fallbackfee=0.01"] for _ in range(4)]

    def mine(self, blocks=1):
        self.sync_all()
        self.nodes[0].generate(blocks)
        self.sync_all()

    def complete_and_send(self, psbt, node=None):
        node = node or self.nodes[0]
        final = node.finalizepsbt(psbt)
        assert_equal(final["complete"], True)
        assert_equal(node.testmempoolaccept([final["hex"]])[0].get("reject-reason"), None)
        txid = node.sendrawtransaction(final["hex"])
        self.mine()
        assert node.getrawtransaction(txid, 1)["confirmations"] > 0
        return txid

    def setup_coins(self):
        self.log.info("Coins and activation")
        n0 = self.nodes[0]
        n0.generate(1)
        self.sync_all()
        for _ in range(18):  # in pieces, for slow machines
            n0.generate(25)
        self.sync_all()
        for node in self.nodes[1:3]:
            for _ in range(5):
                n0.sendtoaddress(node.getnewaddress(), 2000)
        self.mine()

    def utxo(self, node, minimum=1):
        return [{"txid": u["txid"], "vout": u["vout"]} for u in node.listunspent() if u["amount"] >= minimum and u["spendable"]][0]

    def asset_utxo(self, node, name):
        out = node.listmyassets(name, True)[name]["outpoints"][0]
        return {"txid": out["txid"], "vout": out["vout"]}

    # ------------------------------------------------------------------------------------------------------------------

    def test_vectors(self):
        self.log.info("BIP174 vectors")
        with open(os.path.join(os.path.dirname(os.path.realpath(__file__)), "data/rpc_psbt.json"), encoding="utf-8") as f:
            d = json.load(f)
        n0 = self.nodes[0]

        for invalid in d["invalid"]:
            assert_raises_rpc_error(-22, "TX decode failed", n0.decodepsbt, invalid)
        for valid in d["valid"]:
            n0.decodepsbt(valid)

        # The addresses of the creator vector are segwit, so only the inputs are compared
        for creator in d["creator"]:
            created = n0.createpsbt(creator["inputs"], {n0.getnewaddress(): 1})
            assert_equal(n0.decodepsbt(created)["tx"]["vin"][0]["txid"], creator["inputs"][0]["txid"])

        for signer in d["signer"]:
            for key in signer["privkeys"]:
                self.nodes[3].importprivkey(key, "", False)
        for signer in d["signer"][:1]:
            signed = self.nodes[3].walletprocesspsbt(signer["psbt"], True, "ALL", False, False)["psbt"]
            before = self.nodes[3].decodepsbt(signer["psbt"])
            after = self.nodes[3].decodepsbt(signed)
            assert_equal(after["signatures_valid"], True)
            assert sum(len(i.get("partial_signatures", {})) for i in after["inputs"]) > sum(len(i.get("partial_signatures", {})) for i in before["inputs"])

        for combiner in d["combiner"]:
            assert_equal(n0.combinepsbt(combiner["combine"]), combiner["result"])
        for finalizer in d["finalizer"]:
            assert_equal(n0.finalizepsbt(finalizer["finalize"], False)["psbt"], finalizer["result"])
        for extractor in d["extractor"]:
            assert_equal(n0.finalizepsbt(extractor["extract"], True)["hex"], extractor["result"])

    def test_coins(self):
        self.log.info("Coins: create, fund, sign, finalize, send")
        n0, n1 = self.nodes[:2]
        dest = n1.getnewaddress()
        funded = n0.walletcreatefundedpsbt([], {dest: 10})
        decoded = n0.decodepsbt(funded["psbt"])
        assert_equal(decoded["this_chain"], True)
        assert_equal(decoded["chain"], n0.getblockhash(0))
        assert_equal(decoded["fee"], funded["fee"])
        assert_equal(decoded["summary"]["change"], [funded["changepos"]])
        assert_equal(decoded["summary"]["wallet"]["coins"], -10 - funded["fee"])
        assert_equal(decoded["summary"]["warnings"], [])
        assert all("bip32_derivs" in i and "non_witness_utxo" in i for i in decoded["inputs"])
        assert "bip32_derivs" in decoded["outputs"][funded["changepos"]]
        assert_equal(n0.analyzepsbt(funded["psbt"])["next"], "signer")

        # Another wallet has nothing to sign with
        other = n1.walletprocesspsbt(funded["psbt"])
        assert_equal(other["complete"], False)
        assert_equal(other["signed"], [])

        # Not finalized, then finalized by a node without the keys
        signed = n0.walletprocesspsbt(funded["psbt"], True, "ALL", True, False)
        assert_equal(signed["complete"], True)
        assert_equal(n0.analyzepsbt(signed["psbt"])["next"], "finalizer")
        analysis = n0.analyzepsbt(signed["psbt"])
        assert_equal(analysis["rules"]["valid"], True)
        assert_equal(analysis["fee"], funded["fee"])
        assert analysis["estimated_vsize"] > 100
        only = n1.finalizepsbt(signed["psbt"], False)
        assert_equal(only["complete"], True)
        assert_equal(n1.analyzepsbt(only["psbt"])["next"], "extractor")
        txid = self.complete_and_send(signed["psbt"], n1)
        assert_equal(n1.gettransaction(txid)["amount"], 10)

        # Nothing that is already signed changes
        assert_equal(n0.walletprocesspsbt(only["psbt"])["psbt"], only["psbt"])

        # A replay shows
        state = n0.decodepsbt(signed["psbt"])
        assert_equal(state["inputs"][0]["state"], "spent or unknown")
        assert "spent or unknown" in state["summary"]["warnings"][0]
        assert "spent or unknown" in n0.walletprocesspsbt(funded["psbt"])["warnings"][0]
        assert_raises_rpc_error(-27, "already in block chain", n0.sendrawtransaction, n0.finalizepsbt(signed["psbt"])["hex"])

        # Fee from the outputs, position of the change, fee rate, order
        fund = n0.walletcreatefundedpsbt([], [{dest: 5}, {n0.getnewaddress(): 3}, {dest: 2}], 0, {"subtractFeeFromOutputs": [0], "changePosition": 1, "feeRate": 0.02})
        vout = n0.decodepsbt(fund["psbt"])["tx"]["vout"]
        assert_equal([o["value"] for i, o in enumerate(vout) if i != 1], [5 - fund["fee"], 3, 2])
        assert_equal(fund["changepos"], 1)
        assert_raises_rpc_error(-4, "Insufficient funds", n0.walletcreatefundedpsbt, [], {dest: 2000000000})
        assert_raises_rpc_error(-4, "Change index out of range", n0.walletcreatefundedpsbt, [], {dest: 1}, 0, {"changePosition": 9})
        assert_raises_rpc_error(-5, "Invalid", n0.createpsbt, [], {"nowhere": 1})
        assert_raises_rpc_error(-8, "missing asset operation", n0.createpsbt, [], {dest: {}})
        assert_raises_rpc_error(-8, "outputs must be", n0.createpsbt, [], "text")

        # lockUnspents
        locked = n0.walletcreatefundedpsbt([], {dest: 1}, 0, {"lockUnspents": True})
        outs = [{"txid": v["txid"], "vout": v["vout"]} for v in n0.decodepsbt(locked["psbt"])["tx"]["vin"]]
        assert_equal(n0.listlockunspent(), outs)
        n0.lockunspent(True, outs)

        # converttopsbt
        raw = n0.createrawtransaction(outs, {dest: 1})
        signed_raw = n0.signrawtransaction(raw)["hex"]
        assert_raises_rpc_error(-22, "must not have scriptSigs", n0.converttopsbt, signed_raw)
        assert_equal(n0.converttopsbt(signed_raw, True), n0.converttopsbt(raw))
        assert_equal(n0.converttopsbt(raw), n0.createpsbt(outs, {dest: 1}))
        assert_raises_rpc_error(-22, "TX decode failed", n0.converttopsbt, "00")
        assert_equal(n0.analyzepsbt(n0.converttopsbt(raw))["next"], "updater")
        updated = n1.utxoupdatepsbt(n0.converttopsbt(raw))
        assert "non_witness_utxo" in n1.decodepsbt(updated)["inputs"][0]
        assert_equal(n0.walletprocesspsbt(updated)["complete"], True)

    def test_multisig(self):
        self.log.info("2 of 3 multisig with a coordinator that only watches")
        signers = self.nodes[:3]
        n3 = self.nodes[3]
        pubkeys = [n.validateaddress(n.getnewaddress())["pubkey"] for n in signers]
        multi = n3.createmultisig(2, pubkeys)
        for node in signers:
            assert_equal(node.addmultisigaddress(2, pubkeys), multi["address"])
        n3.importaddress(multi["redeemScript"], "", False, True)
        for _ in range(2):
            signers[0].sendtoaddress(multi["address"], 100)
        self.mine()

        dest = signers[1].getnewaddress()
        # The coordinator can select and fund, but not sign
        funded = n3.walletcreatefundedpsbt([], {dest: 30}, 0, {"includeWatching": True, "changeAddress": multi["address"]})
        decoded = n3.decodepsbt(funded["psbt"])
        assert_equal(decoded["inputs"][0]["redeem_script"]["hex"], multi["redeemScript"])
        assert_equal(decoded["summary"]["outputs"][funded["changepos"]]["change"], "address of an input")
        processed = n3.walletprocesspsbt(funded["psbt"])
        assert_equal((processed["complete"], processed["signed"]), (False, []))

        # One after the other, in an order that is not the one of the keys
        first = signers[2].walletprocesspsbt(funded["psbt"])
        assert_equal((first["complete"], first["signed"]), (False, [0]))
        assert_equal(signers[0].analyzepsbt(first["psbt"])["next"], "signer")
        assert_equal(len(signers[0].analyzepsbt(first["psbt"])["inputs"][0]["missing"]["signatures"]), 2)
        second = signers[0].walletprocesspsbt(first["psbt"])
        assert_equal(second["complete"], True)
        # The derivation path of the change goes to all who know the keys
        self.complete_and_send(second["psbt"], n3)

        # At the same time, all three, combined in any order
        funded = n3.walletcreatefundedpsbt([], {dest: 50}, 0, {"includeWatching": True, "changeAddress": multi["address"]})
        parts = [n.walletprocesspsbt(funded["psbt"])["psbt"] for n in signers]
        for i in (0, 1, 2):
            assert_equal(n3.finalizepsbt(parts[i])["complete"], False)
        combined = n3.combinepsbt([parts[2], parts[0], parts[1]])
        assert_equal(len(n3.decodepsbt(combined)["inputs"][0]["partial_signatures"]), 3)
        assert_equal(n3.finalizepsbt(combined, False)["psbt"], n3.finalizepsbt(n3.combinepsbt(parts), False)["psbt"])
        # Final and partial
        final = n3.finalizepsbt(n3.combinepsbt(parts[:2]), False)["psbt"]
        assert_equal(n3.finalizepsbt(n3.combinepsbt([parts[2], final]))["complete"], True)

        # An altered PSBT is refused
        altered = PSBT(parts[0])
        tx = altered.get_tx()
        tx[-12] ^= 1
        altered.set_tx(tx)
        shown = n3.decodepsbt(altered.text())
        assert_equal(shown["signatures_valid"], False)
        assert "altered after signing" in shown["signature_error"]
        for call in (signers[1].walletprocesspsbt, n3.finalizepsbt):
            assert_raises_rpc_error(-8, "altered after signing", call, altered.text())
        assert_raises_rpc_error(-8, "altered after signing", n3.combinepsbt, [altered.text(), parts[1]])
        assert "altered after signing" in n3.analyzepsbt(altered.text())["error"]
        # ... and so is mixing different transactions
        unsigned = PSBT(funded["psbt"])
        unsigned.set_tx(tx)
        assert_raises_rpc_error(-8, "same transaction", n3.combinepsbt, [unsigned.text(), parts[1]])

        # A wrong redeem script
        wrong = PSBT(funded["psbt"])
        bad = bytearray.fromhex(multi["redeemScript"])
        bad[0] = 0x51
        wrong.maps[0] = [(k, bytes(bad) if k == b"\x04" else v) for k, v in wrong.maps[0]]
        assert_raises_rpc_error(-8, "redeem script", signers[0].walletprocesspsbt, wrong.text())
        assert_raises_rpc_error(-8, "redeem script", n3.combinepsbt, [wrong.text(), funded["psbt"]])
        # Without the output nobody can tell which one is right
        wrong.maps[0] = [r for r in wrong.maps[0] if r[0] != b"\x00"]
        assert_raises_rpc_error(-8, "different redeem scripts", n3.combinepsbt, [wrong.text(), funded["psbt"]])

        # A wrong previous transaction
        wrong = PSBT(funded["psbt"])
        wrong.maps[0] = [(k, v[:-5] + bytes([v[-5] ^ 1]) + v[-4:] if k == b"\x00" else v) for k, v in wrong.maps[0]]
        assert_raises_rpc_error(-22, "does not match outpoint hash", signers[0].walletprocesspsbt, wrong.text())

        # An output that is only claimed isn't enough for a legacy input, and a false claim is refused
        claim = PSBT(funded["psbt"])
        utxo = n3.decodepsbt(funded["psbt"])["inputs"][0]["utxo"]
        script = bytes.fromhex(utxo["scriptPubKey"]["hex"])
        value = struct.pack("<q", int(utxo["amount"] * 100000000) + 1) + compact_size(len(script)) + script
        claim.maps[0] = [(b"\x01", value)] + [r for r in claim.maps[0] if r[0] != b"\x00"]
        assert_equal(n3.analyzepsbt(claim.text())["inputs"][0]["missing"]["non_witness_utxo"], True)
        assert_raises_rpc_error(-8, "claims an output", signers[0].walletprocesspsbt, claim.text())
        assert_raises_rpc_error(-8, "claims an output", n3.utxoupdatepsbt, claim.text())
        self.complete_and_send(combined, n3)
        self.multi = multi

    def test_other_chain(self):
        self.log.info("Chain field")
        n0 = self.nodes[0]
        psbt = PSBT(n0.walletcreatefundedpsbt([], {n0.getnewaddress(): 1})["psbt"])
        assert_equal(dict(psbt.globals)[chain_key()][::-1].hex(), n0.getblockhash(0))
        psbt.globals = [(k, b"\x11" * 32 if k == chain_key() else v) for k, v in psbt.globals]
        assert_equal(n0.decodepsbt(psbt.text())["this_chain"], False)
        assert "another chain" in n0.decodepsbt(psbt.text())["summary"]["warnings"][0]
        for call in (n0.walletprocesspsbt, n0.finalizepsbt, n0.analyzepsbt, n0.utxoupdatepsbt):
            assert_raises_rpc_error(-8, "another chain", call, psbt.text())
        # Standard tools don't write it, that is fine
        psbt.globals = [r for r in psbt.globals if r[0] != chain_key()]
        assert "which chain" in n0.walletprocesspsbt(psbt.text())["warnings"][0]
        assert_equal(n0.walletprocesspsbt(psbt.text())["complete"], True)
        psbt.globals.append((chain_key(), b"\x11" * 31))
        assert_raises_rpc_error(-22, "chain field", n0.decodepsbt, psbt.text())

    def test_assets(self):
        self.log.info("Assets: two and three signers")
        n0, n1, n2 = self.nodes[:3]
        n0.issue("GOLD", 1000, "", "", 2, True)
        n1.issue("SILVER", 500, "", "", 0, True)
        self.mine()

        # One signer: the wallet adds the asset, its change and the fee
        dest = n2.getnewaddress()
        funded = n0.walletcreatefundedpsbt([], [{dest: {"transfer": {"GOLD": 25.5}}}])
        decoded = n0.decodepsbt(funded["psbt"])
        assets = decoded["summary"]["assets"]
        assert_equal([(a["name"], a["type"], a["in"], a["out"]) for a in assets], [("GOLD", "root", 1000, 1000)])
        assert_equal({t["vout"]: t["amount"] for t in assets[0]["to"]}, {0: Decimal("25.5"), funded["assetchangepos"][0]: Decimal("974.5")})
        assert_equal(decoded["summary"]["wallet"]["assets"], {"GOLD": Decimal("-25.5")})
        assert_equal(set(decoded["summary"]["change"]), set(funded["assetchangepos"] + [funded["changepos"]]))
        assert_equal(decoded["summary"]["warnings"], [])
        # Coin outputs come after asset outputs only because the outputs of the caller stay where they are
        signed = n0.walletprocesspsbt(funded["psbt"])
        assert_equal(signed["complete"], True)
        self.complete_and_send(signed["psbt"])
        assert_equal(n2.listmyassets("GOLD")["GOLD"], Decimal("25.5"))
        assert_raises_rpc_error(-4, "Insufficient asset funds: GOLD", n1.walletcreatefundedpsbt, [], [{dest: {"transfer": {"GOLD": 1}}}])

        # Three signers: n0 gives GOLD, n1 gives SILVER, n2 pays the fee
        gold, silver = self.asset_utxo(n0, "GOLD"), self.asset_utxo(n1, "SILVER")
        a0, a1 = n0.getnewaddress(), n1.getnewaddress()
        funded = n2.walletcreatefundedpsbt([gold, silver], [
            {a1: {"transfer": {"GOLD": 74.5}}}, {a0: {"transfer": {"GOLD": 900}}},
            {a0: {"transfer": {"SILVER": 100}}}, {a1: {"transfer": {"SILVER": 400}}}, {a0: 1}])
        assert_equal(funded["assetchangepos"], [])
        psbt = funded["psbt"]
        view = n1.decodepsbt(psbt)["summary"]
        assert_equal(view["wallet"]["assets"], {"GOLD": Decimal("74.5"), "SILVER": -100})
        assert_equal(view["wallet"]["coins"], 0)
        assert_equal(n0.decodepsbt(psbt)["summary"]["wallet"]["coins"], 1)
        # Inputs of others are change of nobody: what isn't in the outputs goes to whoever funds. That shows
        greedy = n2.walletcreatefundedpsbt([gold], [{a1: {"transfer": {"GOLD": 1}}}])
        assert_equal(n0.decodepsbt(greedy["psbt"])["summary"]["wallet"]["assets"], {"GOLD": Decimal("-974.5")})
        # Every order
        s2 = n2.walletprocesspsbt(psbt)
        assert_equal(len(s2["signed"]), len(n2.decodepsbt(psbt)["tx"]["vin"]) - 2)
        s20 = n0.walletprocesspsbt(s2["psbt"])
        assert_equal((s20["complete"], s20["signed"]), (False, [0]))
        s201 = n1.walletprocesspsbt(s20["psbt"])
        assert_equal((s201["complete"], s201["signed"]), (True, [1]))
        combined = self.nodes[3].combinepsbt([n1.walletprocesspsbt(psbt)["psbt"], s2["psbt"], n0.walletprocesspsbt(psbt)["psbt"]])
        assert_equal(self.nodes[3].finalizepsbt(combined)["hex"], self.nodes[3].finalizepsbt(s201["psbt"])["hex"])
        self.complete_and_send(combined, self.nodes[3])
        assert_equal(n1.listmyassets("GOLD")["GOLD"], Decimal("74.5"))
        assert_equal(n0.listmyassets("SILVER")["SILVER"], 100)

        # What the summary and the rules say about a transaction that loses or makes assets
        gold = self.asset_utxo(n1, "GOLD")
        coin = self.utxo(n1)
        burnt = n1.utxoupdatepsbt(n1.createpsbt([gold, coin], [{a1: {"transfer": {"GOLD": 70}}}]))
        assert any("GOLD: 74.50 in the inputs, 70.00 in the outputs" in w for w in n1.decodepsbt(burnt)["summary"]["warnings"])
        assert "bad-tx-inputs-outputs-mismatch" in n1.analyzepsbt(burnt)["rules"]["reject-reason"]
        made = n1.utxoupdatepsbt(n1.createpsbt([coin], [{a1: {"transfer": {"GOLD": 70}}}]))
        assert "bad-tx-inputs-outputs-mismatch" in n1.analyzepsbt(made)["rules"]["reject-reason"]


    def test_owner_tokens(self):
        self.log.info("Owner tokens and issuing")
        n0, n1, n2 = self.nodes[:3]

        # Issue: the owner token and the asset come last, change before them
        dest = n0.getnewaddress()
        funded = n0.walletcreatefundedpsbt([], [{BURN_ISSUE: 500}, {dest: {"issue": {"asset_name": "ACME", "asset_quantity": 100, "units": 0, "reissuable": 1, "has_ipfs": 0}}}])
        summary = n0.decodepsbt(funded["psbt"])["summary"]
        assert_equal([o["type"] for o in summary["outputs"]], ["coin", "coin", "issue owner token", "issue"])
        assert_equal(summary["coins"]["burned"], 500)
        assert_equal(summary["owner_tokens"][0]["issued"], 1)
        assert_equal(n0.analyzepsbt(funded["psbt"])["rules"]["valid"], True)
        self.complete_and_send(n0.walletprocesspsbt(funded["psbt"])["psbt"])

        # Reissue by the holder of the owner token, the fee and the burn paid by somebody else
        owner = self.asset_utxo(n0, "ACME!")
        funded = n1.walletcreatefundedpsbt([owner], [{BURN_REISSUE: 100}, {dest: {"reissue": {"asset_name": "ACME", "asset_quantity": 50}}}])
        summary = n0.decodepsbt(funded["psbt"])["summary"]
        assert_equal([(o["name"], o["in"], o["out"]) for o in summary["owner_tokens"]], [("ACME!", 1, 1)])
        assert_equal(summary["owner_tokens"][0]["to"][0]["address"], dest)
        assert_equal(n0.analyzepsbt(funded["psbt"])["rules"]["valid"], True)
        one = n1.walletprocesspsbt(funded["psbt"])
        assert_equal(one["complete"], False)
        # Who signs is told that an owner token is spent
        assert "Input 0: a signature spends the owner token ACME!" in one["warnings"]
        two = n0.walletprocesspsbt(one["psbt"])
        assert "Input 0: a signature spends the owner token ACME! of this wallet" in two["warnings"]
        assert "Input 0: a signature spends the owner token ACME! of this wallet" in n0.decodepsbt(one["psbt"])["summary"]["warnings"]
        assert_equal((two["complete"], two["signed"]), (True, [0]))
        self.complete_and_send(two["psbt"])
        assert_equal(n0.listmyassets("ACME")["ACME"], 150)

        # The wallet that has the token adds it by itself
        funded = n0.walletcreatefundedpsbt([], [{BURN_REISSUE: 100}, {dest: {"reissue": {"asset_name": "ACME", "asset_quantity": 1}}}])
        assert_equal(n0.decodepsbt(funded["psbt"])["summary"]["owner_tokens"][0]["in"], 1)

        # Handing over an owner token is shown
        away = n2.getnewaddress()
        funded = n0.walletcreatefundedpsbt([], [{away: {"transfer": {"ACME!": 1}}}])
        signed = n0.walletprocesspsbt(funded["psbt"])
        assert "ACME! moves to another address: %s" % away in signed["warnings"]
        self.complete_and_send(signed["psbt"])
        assert_equal(n2.listmyassets("ACME!")["ACME!"], 1)

        # Nobody but the holder can make the transaction complete
        owner = self.asset_utxo(n2, "ACME!")
        funded = n0.walletcreatefundedpsbt([owner], [{BURN_REISSUE: 100}, {dest: {"reissue": {"asset_name": "ACME", "asset_quantity": 5}}}])
        signed = n0.walletprocesspsbt(funded["psbt"])
        assert_equal(signed["complete"], False)
        assert_equal(n0.finalizepsbt(signed["psbt"])["complete"], False)

    def test_restricted(self):
        self.log.info("Restricted assets: issue, tag, transfer, freeze")
        n0, n1, n2 = self.nodes[:3]
        n0.issue("CORP", 1, "", "", 0, True)
        n0.issuequalifierasset("#KYC", 5)
        self.mine()

        holder = n1.getnewaddress()
        issuer = n0.getnewaddress()
        # Tags: the qualifier is in the wallet, change goes to the address that is given
        tag_change = n0.getnewaddress()
        funded = n0.walletcreatefundedpsbt([], [{BURN_TAG: Decimal("0.2")}, {tag_change: {"tag_addresses": {"qualifier": "#KYC", "addresses": [holder, issuer], "change_quantity": 5}}}])
        summary = n0.decodepsbt(funded["psbt"])["summary"]
        assert_equal([(o["type"], o.get("address")) for o in summary["outputs"] if "tag" in o["type"]], [("tag address", holder), ("tag address", issuer)])
        self.complete_and_send(n0.walletprocesspsbt(funded["psbt"])["psbt"])
        assert_equal(n0.checkaddresstag(holder, "#KYC"), True)

        n0.issuerestrictedasset("$CORP", 1000, "#KYC", issuer, "", 0, True)
        self.mine()

        # The change of a restricted asset goes back to an address that the verifier accepts
        funded = n0.walletcreatefundedpsbt([], [{holder: {"transfer": {"$CORP": 100}}}])
        summary = n0.decodepsbt(funded["psbt"])["summary"]
        assert_equal(summary["restricted_assets"], ["$CORP"])
        assert_equal({t["address"]: t["amount"] for t in summary["assets"][0]["to"]}, {holder: 100, issuer: 900})
        self.complete_and_send(n0.walletprocesspsbt(funded["psbt"])["psbt"])
        assert_equal(n1.listmyassets("$CORP")["$CORP"], 100)

        # To an address without the tag: the rules say so before anybody signs
        bad = n0.walletcreatefundedpsbt([], [{n2.getnewaddress(): {"transfer": {"$CORP": 1}}}])
        rules = n0.analyzepsbt(bad["psbt"])["rules"]
        assert_equal(rules["valid"], False)

        # Two signers: n1 moves its restricted asset, n0 pays
        corp = self.asset_utxo(n1, "$CORP")
        funded = n0.walletcreatefundedpsbt([corp], [{issuer: {"transfer": {"$CORP": 40}}}, {holder: {"transfer": {"$CORP": 60}}}])
        signed = n1.walletprocesspsbt(n0.walletprocesspsbt(funded["psbt"])["psbt"])
        assert_equal(signed["complete"], True)
        self.complete_and_send(signed["psbt"])

        corp = self.asset_utxo(n1, "$CORP")
        # Freeze: needs CORP!, the summary names the address, then the holder can't move it
        owner_to = n0.getnewaddress()
        funded = n0.walletcreatefundedpsbt([], [{owner_to: {"freeze_addresses": {"asset_name": "$CORP", "addresses": [holder]}}}])
        summary = n0.decodepsbt(funded["psbt"])["summary"]
        assert_equal([(o["asset"], o["address"]) for o in summary["outputs"] if o["type"] == "freeze address"], [("$CORP", holder)])
        assert_equal([o["name"] for o in summary["owner_tokens"]], ["CORP!"])
        self.complete_and_send(n0.walletprocesspsbt(funded["psbt"])["psbt"])
        frozen = n0.walletcreatefundedpsbt([corp], [{issuer: {"transfer": {"$CORP": 60}}}])
        assert_equal(n0.analyzepsbt(frozen["psbt"])["rules"]["reject-reason"], "bad-txns-restricted-asset-transfer-from-frozen-address")
        funded = n0.walletcreatefundedpsbt([], [{owner_to: {"freeze_asset": {"asset_name": "$CORP"}}}])
        assert any("freezes $CORP for all addresses" in w for w in n0.decodepsbt(funded["psbt"])["summary"]["warnings"])

        # Reissue without a new verifier
        funded = n0.walletcreatefundedpsbt([], [{BURN_REISSUE: 100}, {issuer: {"reissue_restricted": {"asset_name": "$CORP", "asset_quantity": 10}}}])
        assert_equal([o["type"] for o in n0.decodepsbt(funded["psbt"])["summary"]["outputs"]], ["coin", "coin", "transfer", "reissue"])
        assert_equal(n0.analyzepsbt(funded["psbt"])["rules"]["valid"], True)
        self.complete_and_send(n0.walletprocesspsbt(funded["psbt"])["psbt"])

    def test_swap(self):
        self.log.info("Swap offers: SINGLE|ANYONECANPAY")
        n0, n1, n2 = self.nodes[:3]
        gold = self.asset_utxo(n1, "GOLD")
        pay = n1.getnewaddress()
        offer = n1.createpsbt([dict(gold, sighashtype=SWAP)], [{pay: 25}])
        offer = n1.utxoupdatepsbt(offer)
        # The PSBT alone can't make the wallet use another hash type
        assert_raises_rpc_error(-8, "asks for a signature of type SINGLE|ANYONECANPAY", n1.walletprocesspsbt, offer)
        signed = n1.walletprocesspsbt(offer, True, SWAP)
        assert_equal(signed["complete"], True)
        assert any("all outputs but number 0 can be changed and inputs can be added" in w for w in signed["warnings"])
        offer = signed["psbt"]
        # Unless it was told to, it doesn't finalize, which keeps more for the taker to look at
        assert_equal(n2.decodepsbt(offer)["signatures_valid"], True)

        # The taker starts from the offer and pays with an own wallet
        to = n2.getnewaddress()
        taken = n2.walletcreatefundedpsbt([], [{to: {"transfer": {"GOLD": 74.5}}}], 0, {"psbt": offer})
        view = n2.decodepsbt(taken["psbt"])
        assert_equal(view["summary"]["wallet"]["assets"], {"GOLD": Decimal("74.5")})
        assert_equal(view["summary"]["wallet"]["coins"], -25 - taken["fee"])
        assert_equal(view["signatures_valid"], True)
        assert_equal(n2.analyzepsbt(taken["psbt"])["inputs"][0]["is_final"], True)
        done = n2.walletprocesspsbt(taken["psbt"])
        assert_equal(done["complete"], True)
        assert 0 not in done["signed"]
        self.complete_and_send(done["psbt"])
        assert_equal(n1.getreceivedbyaddress(pay), 25)

        # joinpsbts keeps it as well, if the offer is first
        gold = self.asset_utxo(n2, "GOLD")
        pay = n2.getnewaddress()
        offer = n2.walletprocesspsbt(n2.createpsbt([dict(gold, sighashtype=SWAP)], [{pay: 10}]), True, SWAP, True, False)["psbt"]
        mine = n0.createpsbt([self.utxo(n0, 100)], [{n0.getnewaddress(): 1}])
        joined = n0.joinpsbts([offer, mine])
        assert_equal(len(n0.decodepsbt(joined)["inputs"][0]["partial_signatures"]), 1)
        other = n0.joinpsbts([mine, offer])
        assert "partial_signatures" not in n0.decodepsbt(other)["inputs"][1]
        assert_raises_rpc_error(-8, "exists in multiple PSBTs", n0.joinpsbts, [mine, mine])
        assert_raises_rpc_error(-8, "At least two", n0.joinpsbts, [mine])

        # A changed price doesn't keep the signature
        changed = PSBT(offer)
        tx = changed.get_tx()
        tx[4 + 1 + 36 + 1 + 4 + 1] ^= 1
        changed.set_tx(tx)
        assert_raises_rpc_error(-8, "altered after signing", n0.walletcreatefundedpsbt, [], [{to: 1}], 0, {"psbt": changed.text()})

        # SINGLE needs an output
        coins = [u for u in n0.listunspent() if u["amount"] > 10][:2]
        coins = [{"txid": u["txid"], "vout": u["vout"]} for u in coins]
        assert_raises_rpc_error(-8, "SINGLE needs an output", n0.createpsbt, [coins[0], dict(coins[1], sighashtype="SINGLE")], [{to: 1}])
        two = n0.createpsbt(coins, [{to: 1}])
        assert_raises_rpc_error(-8, "SINGLE needs an output", n0.walletprocesspsbt, two, True, "SINGLE")
        assert_raises_rpc_error(-8, "Invalid sighash param", n0.walletprocesspsbt, two, True, "EVERYTHING")
        # Other types are shown
        none = n0.walletprocesspsbt(two, True, "NONE", True, False)
        assert any("hash type NONE: the outputs can be changed" in w for w in none["warnings"])
        # A field that contradicts the signature
        other = PSBT(none["psbt"])
        other.maps[0] = [(k, struct.pack("<I", 1) if k == b"\x03" else v) for k, v in other.maps[0]]
        assert_equal(n0.decodepsbt(other.text())["signatures_valid"], False)

    def test_keypaths(self):
        self.log.info("Derivation paths, watch-only keys and a signer without a wallet of its own")
        n0, n1, n3 = self.nodes[0], self.nodes[1], self.nodes[3]
        address = n1.getnewaddress()
        info = n1.validateaddress(address)
        n0.sendtoaddress(address, 20)
        n0.sendtoaddress(address, 20)
        self.mine()
        coin = [u for u in n1.listunspent() if u["address"] == address][0]
        coin = {"txid": coin["txid"], "vout": coin["vout"]}
        change = n1.getnewaddress()

        # The coordinator gives the origin of the key by itself
        psbt = n3.utxoupdatepsbt(n3.createpsbt([coin], [{n0.getnewaddress(): 5}, {change: Decimal("14.9")}]), ["[d34db33f/44'/175'/0'/0/7]" + info["pubkey"]])
        assert_equal(n3.decodepsbt(psbt)["inputs"][0]["bip32_derivs"], [{"pubkey": info["pubkey"], "master_fingerprint": "d34db33f", "path": "m/44'/175'/0'/0/7"}])
        for bad in ["[d34db33f", "[d34db3/1]" + info["pubkey"], "[d34db33f/x]" + info["pubkey"], "02", "xpub", info["pubkey"] + "/0"]:
            assert_raises_rpc_error(-8, "Invalid key expression", n3.utxoupdatepsbt, psbt, [bad])
        # The wallet that has the key knows better
        decoded = n1.decodepsbt(n1.walletprocesspsbt(psbt, False)["psbt"])
        path = decoded["inputs"][0]["bip32_derivs"][0]
        assert_equal(path["path"], info["hdkeypath"])
        assert path["master_fingerprint"] != "d34db33f"
        assert_equal(decoded["outputs"][1]["bip32_derivs"][0]["master_fingerprint"], path["master_fingerprint"])
        assert "bip32_derivs" not in n1.decodepsbt(n1.walletprocesspsbt(n1.createpsbt([coin], [{change: 1}]), False, "ALL", False)["psbt"])["inputs"][0]

        # Watch-only with a public key: fund, let the owner sign
        n3.importpubkey(info["pubkey"], "", False)
        n3.rescanblockchain()
        n3.lockunspent(False, [{"txid": u["txid"], "vout": u["vout"]} for u in n3.listunspent() if u["address"] == self.multi["address"]])
        funded = n3.walletcreatefundedpsbt([], {n0.getnewaddress(): 3}, 0, {"includeWatching": True, "changeAddress": address})
        assert_equal(n3.walletprocesspsbt(funded["psbt"])["complete"], False)
        summary = n3.decodepsbt(funded["psbt"])["summary"]
        assert_equal(len(summary["wallet"]["inputs"]), len(n3.decodepsbt(funded["psbt"])["inputs"]))
        signed = n1.walletprocesspsbt(funded["psbt"])
        assert_equal(signed["complete"], True)
        self.complete_and_send(signed["psbt"], n3)

        # Assets of a watched address: the coordinator names the input and the owner signs
        n0.transfer("ACME", 7, address)
        self.mine()
        acme = self.asset_utxo(n1, "ACME")
        funded = n3.walletcreatefundedpsbt([acme], [{n0.getnewaddress(): {"transfer": {"ACME": 7}}}], 0, {"includeWatching": True, "changeAddress": address})
        signed = n1.walletprocesspsbt(funded["psbt"])
        assert_equal(signed["complete"], True)
        self.complete_and_send(signed["psbt"], n3)

    def test_locked_wallet(self):
        self.log.info("Locked wallet")
        n2 = self.nodes[2]
        dest = self.nodes[0].getnewaddress()
        self.restart_encrypted(n2)
        funded = n2.walletcreatefundedpsbt([], {dest: 1})
        assert_raises_rpc_error(-13, "walletpassphrase", n2.walletprocesspsbt, funded["psbt"])
        assert_equal(n2.walletprocesspsbt(funded["psbt"], False)["complete"], False)
        n2.walletpassphrase("pass", 60)
        funded = n2.walletcreatefundedpsbt([], {dest: 1})
        before = n2.decodepsbt(funded["psbt"])["inputs"][0]["bip32_derivs"]
        assert_equal(n2.walletprocesspsbt(funded["psbt"])["complete"], True)
        n2.walletlock()
        # Once unlocked, the fingerprint is known
        again = n2.decodepsbt(n2.walletprocesspsbt(n2.createpsbt([{k: v[k] for k in ("txid", "vout")} for v in n2.decodepsbt(funded["psbt"])["tx"]["vin"]], {dest: 1}), False)["psbt"])
        assert_equal(again["inputs"][0]["bip32_derivs"], before)

    def restart_encrypted(self, node):
        index = self.nodes.index(node)
        node.node_encrypt_wallet("pass")
        self.start_node(index)
        for i in range(self.num_nodes):
            if i != index:
                connect_nodes_bi(self.nodes, i, index)
        self.sync_all()

    def test_p2sh_assets(self):
        n0, n1, n2, n3 = self.nodes
        script = n0.decodepsbt(n0.createpsbt([], {self.multi["address"]: {"transfer": {"ACME": 1}}}))["tx"]["vout"][0]["scriptPubKey"]
        if script["type"] != "transfer_asset":
            self.log.info("Assets on P2SH: not on this chain, skipped")
            return
        self.log.info("Assets on P2SH: 2 of 3 custody of an asset and of an owner token")
        n0.issue("VAULT", 100, "", "", 0, True)
        self.mine()
        n0.transfer("VAULT", 100, self.multi["address"])
        n0.transfer("VAULT!", 1, self.multi["address"])
        self.mine()
        outs = {}
        tip = n0.getblock(n0.getbestblockhash(), 2)
        for tx in tip["tx"]:
            for out in tx["vout"]:
                asset = out["scriptPubKey"].get("asset")
                if asset and asset["name"].startswith("VAULT") and self.multi["address"] in out["scriptPubKey"]["addresses"]:
                    outs[asset["name"]] = {"txid": tx["txid"], "vout": out["n"]}
        assert_equal(set(outs), {"VAULT", "VAULT!"})

        # Transfer, change back to the custody address, fee from n0
        dest = n2.getnewaddress()
        funded = n0.walletcreatefundedpsbt([outs["VAULT"]], [{dest: {"transfer": {"VAULT": 30}}}], 0, {"assetChangeAddress": self.multi["address"]})
        assert_equal(n3.decodepsbt(funded["psbt"])["summary"]["assets"][0]["in"], 100)
        paid = n0.walletprocesspsbt(funded["psbt"], True, "ALL", True, False)["psbt"]
        # Somebody without the script or keys
        assert_equal(n3.analyzepsbt(paid)["next"], "signer")
        done = n2.walletprocesspsbt(paid)
        assert_equal(done["complete"], True)
        self.complete_and_send(done["psbt"], n3)
        assert_equal(n2.listmyassets("VAULT")["VAULT"], 30)

        # Reissue with an owner token in custody, two signers at the same time, n2 pays
        funded = n2.walletcreatefundedpsbt([outs["VAULT!"]], [{BURN_REISSUE: 100}, {dest: {"reissue": {"asset_name": "VAULT", "asset_quantity": 5, "owner_change_address": self.multi["address"]}}}])
        fee = n2.walletprocesspsbt(funded["psbt"], True, "ALL", True, False)["psbt"]
        combined = n3.combinepsbt([fee, n1.walletprocesspsbt(funded["psbt"], True, "ALL", True, False)["psbt"]])
        assert_equal(n3.finalizepsbt(combined)["complete"], True)
        self.complete_and_send(combined, n3)
        assert_equal(n2.listmyassets("VAULT")["VAULT"], 35)


    def test_malformed(self):
        self.log.info("Malformed PSBTs")
        n0 = self.nodes[0]
        dest = n0.getnewaddress()
        for text in ["", "cHNidP8=", "AAAA", "!!!!", "cHNidP8B", "cHNidP8A"]:
            assert_raises_rpc_error(-22, "TX decode failed", n0.decodepsbt, text)
        funded = n0.walletcreatefundedpsbt([], [{dest: {"transfer": {"SILVER": 1}}}])
        signed = n0.walletprocesspsbt(funded["psbt"], True, "ALL", True, False)["psbt"]
        final = n0.walletprocesspsbt(funded["psbt"])["psbt"]
        assert_raises_rpc_error(-22, "extra data", n0.decodepsbt, base64.b64encode(base64.b64decode(signed) + b"\x00").decode())

        # A PSBT of version 2, duplicates
        for change, text in [
                (lambda p: p.globals.append((b"\xfb", struct.pack("<I", 2))), "Unsupported version"),
                (lambda p: p.globals.append(p.globals[0]), "Duplicate Key"),
                (lambda p: p.maps[0].append(p.maps[0][0]), "Duplicate Key"),
                (lambda p: p.maps[0].append((b"\x0c" + b"\x22" * 20, b"no")), "does not have the hash"),
                (lambda p: p.maps[0].append((b"\x02" + b"\x03" * 33, b"\x30" * 71)), "Invalid pubkey"),
                (lambda p: p.maps[0].append((b"\x03\x00", b"\x01\x00\x00\x00")), "wrong size"),
                (lambda p: p.maps[0].append((b"\x03", b"\x01\x00\x00")), "end of data"),
                (lambda p: p.maps.pop(), "does not match the number of outputs"),
        ]:
            psbt = PSBT(funded["psbt"])
            change(psbt)
            assert_raises_rpc_error(-22, text, n0.decodepsbt, psbt.text())
        # Version 0 and unknown fields are fine, and unknown fields are kept
        psbt = PSBT(funded["psbt"])
        psbt.globals.append((b"\xfb", struct.pack("<I", 0)))
        psbt.maps[0].append((b"\xfc\x03xyz\x07k", b"value"))
        psbt.maps[-1].append((b"\x77", b""))
        processed = n0.walletprocesspsbt(psbt.text())["psbt"]
        assert (b"\xfc\x03xyz\x07k", b"value") in PSBT(processed).maps[0]
        assert (b"\x77", b"") in PSBT(processed).maps[-1]

        rng = random.Random(174)
        refused = accepted = 0
        for base in (funded["psbt"], signed, final):
            raw = base64.b64decode(base)
            for _ in range(150):
                data = bytearray(raw)
                kind = rng.randrange(4)
                if kind == 0:
                    for _ in range(rng.randrange(1, 4)):
                        data[rng.randrange(5, len(data))] = rng.randrange(256)
                elif kind == 1:
                    data = data[:rng.randrange(len(data))]
                elif kind == 2:
                    at = rng.randrange(5, len(data))
                    data[at:at] = bytes(rng.randrange(256) for _ in range(rng.randrange(1, 5)))
                else:
                    at = rng.randrange(5, len(data))
                    del data[at:at + rng.randrange(1, 40)]
                text = base64.b64encode(bytes(data)).decode()
                for call in (n0.decodepsbt, n0.analyzepsbt, n0.finalizepsbt, n0.utxoupdatepsbt, lambda t: n0.walletprocesspsbt(t, False), lambda t: n0.combinepsbt([t, base]), lambda t: n0.joinpsbts([t, self.other_psbt])):
                    try:
                        call(text)
                        accepted += 1
                    except JSONRPCException as e:
                        assert e.error["code"] in (-22, -8, -5, -1, -3), e.error
                        refused += 1
        self.log.info("%d refused, %d accepted", refused, accepted)
        assert refused > accepted

    def run_test(self):
        self.setup_coins()
        self.other_psbt = self.nodes[1].createpsbt([self.utxo(self.nodes[1])], {self.nodes[1].getnewaddress(): 1})
        self.test_vectors()
        self.test_coins()
        self.test_multisig()
        self.test_other_chain()
        self.test_assets()
        self.test_owner_tokens()
        self.test_restricted()
        self.test_swap()
        self.test_keypaths()
        self.test_p2sh_assets()
        self.test_malformed()
        self.test_locked_wallet()


if __name__ == "__main__":
    PSBTTest().main()
