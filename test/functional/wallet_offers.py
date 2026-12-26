#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Asset trade offers (createoffer, decodeoffer, takeoffer, canceloffer, listoffers) and HTLCs (createhtlc, decodehtlc,
claimhtlc, refundhtlc). docs/proposals/asset-offers.md.

node 0 and node 1 trade; node 2 is a third party (double takes, reorgs).

X Coin: users can't issue root assets. Each trader takes its identity root through the regtest X sign-in mock
(mockxsignin + linkxaccount) and trades sub-assets and a unique asset of it. Nodes 0 and 1 sign in unverified, so the
lottery (which pays X Verified nodes from every block) doesn't change their balances; node 2 is the verified one and
funds them. A claim is relayed only inside a block here (relaying it from the mempool needs fix/mempool-xid1-check),
so the claiming node is cut off until its claim is mined. Assets at script-hash addresses aren't allowed on this
branch, so the asset HTLC is checked as refused and the two-HTLC exchange runs with coins. Not ported: restricted assets (X Coin has none) and names (X Coin's names are @handles, not on this
branch; the ".XFER" name texts of the offers code can't fire, as no root can be issued with that ending).
"""

import base64
import struct
import time
from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import (assert_equal, assert_raises_rpc_error, connect_nodes_bi, disconnect_nodes, sync_blocks,
                                 sync_mempools, set_node_times)

ENVELOPE_KEY = b"\xfc\x06ASSETS\x01"
CHAIN_KEY = b"\xfc\x06ASSETS\x00"


def compact_size(n):
    if n < 253:
        return struct.pack("<B", n)
    if n < 0x10000:
        return b"\xfd" + struct.pack("<H", n)
    return b"\xfe" + struct.pack("<I", n)


class PSBT:
    """Enough of BIP174 to alter an offer in ways the node would not"""

    def __init__(self, text):
        self.data = base64.b64decode(text)
        self.pos = 5
        assert self.data[:5] == b"psbt\xff"
        self.globals = self.read_map()
        self.maps = []
        while self.pos < len(self.data):
            self.maps.append(self.read_map())

    def read(self, n):
        self.pos += n
        return self.data[self.pos - n:self.pos]

    def size(self):
        n = self.read(1)[0]
        if n < 253:
            return n
        return int.from_bytes(self.read({253: 2, 254: 4, 255: 8}[n]), "little")

    def read_map(self):
        result = []
        while True:
            key = self.read(self.size())
            if not key:
                return result
            result.append([key, self.read(self.size())])

    def get(self, key):
        return dict((bytes(k), v) for k, v in self.globals)[key]

    def set(self, key, value):
        for entry in self.globals:
            if entry[0] == key:
                entry[1] = value
                return
        self.globals.append([key, value])

    def remove(self, key):
        self.globals = [e for e in self.globals if e[0] != key]

    def text(self):
        out = b"psbt\xff"
        for m in [self.globals] + self.maps:
            for k, v in m:
                out += compact_size(len(k)) + k + compact_size(len(v)) + v
            out += b"\x00"
        return base64.b64encode(out).decode()


class OffersTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        # X Coin's lottery pays the X Verified nodes from every block, whoever mined it (and a block needs one in the
        # draw). The traders are unverified, so only their trades change their balances; node 2 stays verified.
        self.extra_args = [["-assetindex", "-txindex", "-fallbackfee=0.01"] + (["-xoauthmock=testnode%d:unverified" % i] if i < 2 else [])
                           for i in range(3)]

    def setup_network(self):
        self.setup_nodes()
        self.join()

    def join(self):
        connect_nodes_bi(self.nodes, 0, 1)
        connect_nodes_bi(self.nodes, 1, 2)
        connect_nodes_bi(self.nodes, 0, 2)
        sync_blocks(self.nodes)

    def apart(self):
        for a in range(3):
            for b in range(3):
                if a != b:
                    disconnect_nodes(self.nodes[a], b)
        for _ in range(100):
            if not any(node.getpeerinfo() for node in self.nodes):
                return
            time.sleep(0.1)
        raise AssertionError("nodes still connected")

    def claim_root(self, node, handle):
        """The identity root of an X account (regtest sign-in mock), mined while the node is apart"""
        self.apart()
        node.mockxsignin(handle + ":unverified")
        made = node.linkxaccount(handle)
        assert_equal(made["already_assigned"], False)
        node.generate(1)
        self.join()
        root = made["asset"]
        assert_equal(node.listmyassets(root), {root: 1, root + "!": 1})
        return root

    def mine(self, n=1, node=None):
        # node 2 mines, so that the balances of the traders change only by their trades
        self.sync_all()
        (node or self.nodes[2]).generate(n)
        self.sync_all()

    def balance(self, node, asset):
        return node.listmyassets(asset).get(asset, 0)

    # ------------------------------------------------------------------------------------------------------------------

    def setup_chain_state(self):
        self.log.info("Coins, identity roots, and sub-assets and a unique asset of them")
        n0, n1, n2 = self.nodes
        # Node 2, the only X Verified node, is paid by every block: it funds the traders
        n2.generate(1)
        self.sync_all()
        for _ in range(18):
            n2.generate(25)
        self.sync_all()
        for node in (n0, n1):
            for _ in range(4):
                n2.sendtoaddress(node.getnewaddress(), 2000)
        self.mine()
        softforks = n0.getblockchaininfo()["bip9_softforks"]
        if "assets_v2" in softforks:
            for _ in range(40):
                if n0.getblockchaininfo()["bip9_softforks"]["assets_v2"]["status"] == "active":
                    break
                n0.generate(144)
            self.sync_all()
            assert_equal(n0.getblockchaininfo()["bip9_softforks"]["assets_v2"]["status"], "active")
        # Users can't issue roots on X Coin
        assert_raises_rpc_error(-8, "Users cannot create main assets", n0.issue, "GOLD", 1000)
        self.root0 = self.claim_root(n0, "alpha")
        self.root1 = self.claim_root(n1, "beta")
        # One identity root per X account
        assert_equal(n1.linkxaccount("beta")["already_assigned"], True)
        self.gold = self.root0 + "/GOLD"
        self.silver = self.root1 + "/SILVER"
        self.token = self.root1 + "/TOKEN"
        self.unique = self.root0 + "#ONE"
        n0.issue(self.gold, 1000, "", "", 2, True)
        n1.issue(self.silver, 500, "", "", 0, True)
        n0.issueunique(self.root0, ["ONE"])
        self.mine()
        assert_equal(self.balance(n0, self.gold), 1000)
        assert_equal(self.balance(n1, self.silver), 500)
        assert_equal(self.balance(n0, self.unique), 1)

    def test_sell(self):
        self.log.info("Sell: asset for coins, with a setup transaction")
        n0, n1, n2 = self.nodes
        dry = n0.createoffer({"asset": self.gold, "quantity": 10}, {"coins": 25}, {"dry_run": True})
        assert_equal(dry["needs_setup"], True)
        assert type(dry["needs_setup"]) is bool
        assert dry["setup_fee"] > 0
        assert_equal(dry["offers"], [])

        made = n0.createoffer({"asset": self.gold, "quantity": 10}, {"coins": 25}, {"label": "first"})
        assert "setup_txid" in made
        offer = made["offer"]
        assert offer.startswith("cHNidP8")
        # The offered output is locked against ordinary sends
        assert {"txid": made["outpoints"][0][:64], "vout": int(made["outpoints"][0][65:])} in n0.listlockunspent()

        self.sync_all()
        d = n1.decodeoffer(offer)
        assert_equal((d["valid"], d["errors"]), (True, []))
        assert_equal(d["kind"], "sell")
        assert_equal(d["state"], "unconfirmed")
        assert_equal(d["give"], {"asset": self.gold, "kind": "sub", "quantity": 10})
        assert_equal(d["want"], {"coins": 25})
        assert_equal(d["taker_gives"], {"coins": 25})
        assert_equal(Decimal(d["price"]), Decimal("2.5"))
        assert_equal(d["legacy"], False)
        assert_equal(d["this_chain"], True)
        assert_equal(d["mine"], False)
        assert_equal(n0.decodeoffer(offer)["mine"], True)
        # JSON true/false, not 1/0 (assert_equal(1, True) would pass)
        assert all(type(d[k]) is bool for k in ("valid", "legacy", "this_chain", "mine"))
        assert_equal(d["expiry_height"], n0.getblockcount() + 1440)

        # Unconfirmed input: refused unless minconf 0
        assert_raises_rpc_error(-4, "fewer than 1", n1.takeoffer, offer)
        self.mine()
        assert_equal(n1.decodeoffer(offer)["state"], "open")
        # The maker can't take its own offer
        assert_raises_rpc_error(-4, "offer of this wallet", n0.takeoffer, offer)

        preview = n1.takeoffer(offer, {"dry_run": True})
        assert "txid" not in preview
        assert preview["fee"] > 0
        assert_equal(preview["you_give"], {"coins": 25})
        assert_equal(preview["you_receive"]["quantity"], 10)

        taken = n1.takeoffer(offer)
        self.mine()
        assert_equal(self.balance(n1, self.gold), 10)
        # (node 0's balance also grows by maturing coinbases)
        assert_equal(n0.getreceivedbyaddress(d["maker_receive_address"]), 25)
        tx = n1.getrawtransaction(taken["txid"], 1)
        assert_equal(tx["vin"][0]["txid"] + ":" + str(tx["vin"][0]["vout"]), made["outpoints"][0])
        assert_equal(n1.decodeoffer(offer)["state"], "spent")
        assert_raises_rpc_error(-4, "spent", n1.takeoffer, offer)
        mine = n0.listoffers(True)
        entry = [o for o in mine if o["outpoint"] == made["outpoints"][0]][0]
        assert_equal(entry["state"], "taken")
        assert_equal(entry["spent_by"], taken["txid"])
        assert_equal(entry["label"], "first")
        assert made["outpoints"][0] not in [o["outpoint"] for o in n0.listoffers()]

    def test_buy_and_swap(self):
        self.log.info("Buy (coins for an asset) and swap (asset for asset)")
        n0, n1, n2 = self.nodes
        made = n1.createoffer({"coins": 30}, {"asset": self.gold, "quantity": "2.5"})
        self.mine()
        d = n0.decodeoffer(made["offer"])
        assert_equal(d["kind"], "buy")
        assert_equal(Decimal(d["price"]), Decimal(12))
        gold0, coins1 = self.balance(n0, self.gold), n1.getbalance()
        taken = n0.takeoffer(made["offer"])
        self.mine()
        assert_equal(self.balance(n0, self.gold), gold0 - Decimal("2.5"))
        assert_equal(self.balance(n1, self.gold), Decimal("12.5"))
        # The maker's coins went to the taker, who paid the fee
        assert_equal(n1.getbalance(), coins1 - 30)

        made = n1.createoffer({"asset": self.silver, "quantity": 7}, {"asset": self.gold, "quantity": 3})
        self.mine()
        d = n0.decodeoffer(made["offer"])
        assert_equal(d["kind"], "swap")
        assert "price" not in d
        n0.takeoffer(made["offer"])
        self.mine()
        assert_equal(self.balance(n0, self.silver), 7)
        assert_equal(self.balance(n1, self.gold), Decimal("15.5"))

        # Amounts that the asset's units don't allow, coins for coins, same asset
        assert_raises_rpc_error(-4, "decimals", n0.createoffer, {"asset": self.gold, "quantity": "0.001"}, {"coins": 1})
        assert_raises_rpc_error(-4, "Coins for coins", n0.createoffer, {"coins": 1}, {"coins": 2})
        assert_raises_rpc_error(-4, "same asset", n0.createoffer, {"asset": self.gold, "quantity": 1}, {"asset": self.gold, "quantity": 2})
        assert_raises_rpc_error(-4, "doesn't exist", n0.createoffer, {"asset": self.gold, "quantity": 1}, {"asset": "NOSUCH", "quantity": 2})
        assert_raises_rpc_error(-8, "either asset", n0.createoffer, {"asset": self.gold, "coins": 1}, {"coins": 2})

    def test_exact_utxo_and_minconf(self):
        self.log.info("An output that holds exactly the amount is offered without a setup")
        n0, n1, n2 = self.nodes
        address = n0.getnewaddress()
        n0.transfer(self.gold, 4, address)
        self.mine()
        made = n0.createoffer({"asset": self.gold, "quantity": 4}, {"coins": 8}, {"setup": False})
        assert "setup_txid" not in made
        assert_raises_rpc_error(-4, "Allow a setup", n0.createoffer, {"asset": self.gold, "quantity": "4.01"}, {"coins": 8}, {"setup": False})
        n0.canceloffer(made["outpoints"][0])
        self.mine()

        self.log.info("minconf 0 takes an offer whose setup is in the mempool")
        made = n0.createoffer({"asset": self.gold, "quantity": 1}, {"coins": 1})
        self.sync_all()
        n1.takeoffer(made["offer"], {"minconf": 0})
        self.mine()

    def test_double_take(self):
        self.log.info("Double take: the first transaction wins")
        n0, n1, n2 = self.nodes
        made = n0.createoffer({"asset": self.gold, "quantity": 5}, {"coins": 5})
        self.mine()
        first = n1.takeoffer(made["offer"])
        sync_mempools(self.nodes)
        assert_raises_rpc_error(-4, "spent", n2.takeoffer, made["offer"])
        # Without the first take in its mempool, the second node builds a conflicting transaction: the network refuses it
        self.mine()
        assert_equal(n2.decodeoffer(made["offer"])["state"], "spent")
        assert first["txid"] in n2.getblock(n2.getbestblockhash())["tx"]

    def test_cancel_and_expiry(self):
        self.log.info("Cancel: the input is spent back to the maker")
        n0, n1, n2 = self.nodes
        made = n0.createoffer({"asset": self.gold, "quantity": 6}, {"coins": 6})
        self.mine()
        gold = self.balance(n0, self.gold)
        dry = n0.canceloffer(made["offer"], {"dry_run": True})
        assert "txid" not in dry
        cancelled = n0.canceloffer(made["offer"])
        assert_equal(cancelled["cancelled"], made["outpoints"])
        self.mine()
        # listmyassets leaves out locked outputs: the offered 6 are back
        assert_equal(self.balance(n0, self.gold), gold + 6)
        assert_raises_rpc_error(-4, "spent", n1.takeoffer, made["offer"])
        entry = [o for o in n0.listoffers(True) if o["outpoint"] == made["outpoints"][0]][0]
        assert_equal(entry["state"], "cancelled")
        assert_equal(entry["spent_by"], cancelled["txid"])
        assert made["outpoints"][0] not in [{"txid": u["txid"], "vout": u["vout"]} for u in n0.listlockunspent()]
        assert_raises_rpc_error(-4, "spent already", n0.canceloffer, made["offer"])

        self.log.info("Expiry: takers refuse, the maker cancels all expired offers at once")
        a = n0.createoffer({"asset": self.gold, "quantity": 1}, {"coins": 3}, {"expiry_blocks": 3})
        b = n0.createoffer({"coins": 4}, {"asset": self.silver, "quantity": 1}, {"expiry_blocks": 3})
        c = n0.createoffer({"asset": self.gold, "quantity": 2}, {"coins": 3}, {"expiry_height": 0})
        self.mine(3)
        for o in (a, b):
            assert_equal(n1.decodeoffer(o["offer"])["state"], "expired")
            assert_raises_rpc_error(-4, "expired", n1.takeoffer, o["offer"])
        assert_equal(n1.decodeoffer(c["offer"])["expiry_height"], None)
        states = {o["outpoint"]: o["state"] for o in n0.listoffers()}
        assert_equal(states[a["outpoints"][0]], "expired")
        assert_equal(states[c["outpoints"][0]], "open")
        result = n0.canceloffer("expired")
        assert_equal(sorted(result["cancelled"]), sorted(a["outpoints"] + b["outpoints"]))
        self.mine()
        assert_raises_rpc_error(-8, "No expired offer", n0.canceloffer, "expired")
        n0.canceloffer("all")
        self.mine()
        assert_equal(n0.listoffers(), [])
        assert_raises_rpc_error(-8, "expiry_blocks", n0.createoffer, {"asset": self.gold, "quantity": 1}, {"coins": 3}, {"expiry_blocks": 1})

    def test_ladder(self):
        self.log.info("Ladder: four rungs of one setup transaction, taken one at a time")
        n0, n1, n2 = self.nodes
        made = n0.createoffer({"asset": self.gold, "quantity": 8}, {"coins": 20}, {"parts": 4})
        assert_equal(len(made["offers"]), 4)
        assert_equal([o[65:] for o in made["outpoints"]], ["0", "1", "2", "3"])
        self.mine()
        for i, offer in enumerate(made["offers"]):
            d = n1.decodeoffer(offer)
            assert_equal(d["rung"], {"index": i, "count": 4})
            assert_equal(d["give"]["quantity"], 2)
            assert_equal(d["want"], {"coins": 5})
        n1.takeoffer(made["offers"][1])
        self.mine()
        n2.takeoffer(made["offers"][3])
        self.mine()
        states = sorted(o["state"] for o in n0.listoffers(True) if o["outpoint"] in made["outpoints"])
        assert_equal(states, ["open", "open", "taken", "taken"])
        assert_raises_rpc_error(-4, "divide", n0.createoffer, {"asset": self.gold, "quantity": 1}, {"coins": 3}, {"parts": 3})
        n0.canceloffer("all")
        self.mine()

    def test_owner_tokens(self):
        self.log.info("Owner tokens: refused without allow_owner_token, warned with it")
        n0, n1, n2 = self.nodes
        token, owner = self.token, self.token + "!"
        n1.issue(token, 10)
        self.mine()
        rule = "X Coin wallets let the holder do that only when signed in with " + self.root1 + "'s X account (a wallet rule, not a network rule)"
        text = "whoever holds it can reissue " + token + "; creating " + token + "'s sub-assets and unique assets needs it too, and " + rule
        assert_raises_rpc_error(-4, owner + " is an owner token: " + text + ". Set allow_owner_token to offer it anyway",
                                n1.createoffer, {"asset": owner, "quantity": 1}, {"coins": 100})
        # The identity root's owner token: no reissue, and the root's X account can't create anything while it is away
        root_text = (self.root1 + " is an identity root and can't be reissued. Creating " + self.root1 + "'s sub-assets and unique assets needs this token, "
                     "so " + self.root1 + "'s X account can't create any while someone else holds it; " + rule)
        assert_raises_rpc_error(-4, self.root1 + "! is an owner token: " + root_text + ". Set allow_owner_token to offer it anyway",
                                n1.createoffer, {"asset": self.root1 + "!", "quantity": 1}, {"coins": 100})
        made = n1.createoffer({"asset": owner, "quantity": 1}, {"coins": 100}, {"allow_owner_token": True})
        assert any("owner token" in w for w in made["warnings"])
        self.mine()
        d = n0.decodeoffer(made["offer"])
        assert_equal(d["give"]["kind"], "owner token")
        assert "the offer gives away the owner token " + owner + ": " + text in d["warnings"], d["warnings"]
        # X Coin has no token-controlled addresses in this branch: the texts don't mention them
        assert not any("token-controlled" in w for w in made["warnings"] + d["warnings"])
        # Not a name's owner token (no names on this branch): no name text
        assert not any("owner token of the name" in w for w in made["warnings"] + d["warnings"])
        n1.canceloffer(made["offer"])
        # Asking for somebody's owner token: the taker has to allow it
        ask = n0.createoffer({"coins": 50}, {"asset": owner, "quantity": 1})
        self.mine()
        assert_raises_rpc_error(-4, "allow_owner_token", n1.takeoffer, ask["offer"])
        n1.takeoffer(ask["offer"], {"allow_owner_token": True})
        self.mine()
        assert_equal(self.balance(n0, owner), 1)
        # The new holder of the owner token can reissue the sub-asset
        n0.reissue(token, 5, n0.getnewaddress())
        self.mine()
        assert_equal(self.balance(n0, token), 5)
        # but its wallet (signed in as the other root's account) creates nothing under it, and the root's account can't
        # either without the token
        assert_raises_rpc_error(-8, "only be issued under your signed-in main asset (" + self.root0 + ")", n0.issue, token + "/DEEP", 1)
        assert_raises_rpc_error(-8, "only be issued under your signed-in main asset (" + self.root0 + ")", n0.issueunique, token, ["ONE"])
        assert_raises_rpc_error(-32600, "Wallet doesn't have asset: " + owner, n1.issue, token + "/DEEP", 1)

    def test_vote_tokens(self):
        self.log.info("Vote tokens can't be offered (VC-8)")
        n0, n1, n2 = self.nodes
        assert_raises_rpc_error(-4, "vote token", n0.createoffer, {"coins": 10}, {"asset": "POLL^YES", "quantity": 1})
        assert_raises_rpc_error(-4, "vote token", n0.createoffer, {"asset": "POLL^YES", "quantity": 1}, {"coins": 10})

    def test_unique(self):
        self.log.info("A unique asset of an identity root: offered with a warning and taken")
        n0, n1, n2 = self.nodes
        made = n0.createoffer({"asset": self.unique, "quantity": 1}, {"coins": 40})
        self.mine()
        d = n1.decodeoffer(made["offer"])
        assert_equal(d["give"], {"asset": self.unique, "kind": "unique", "quantity": 1})
        assert self.unique + " is a unique asset" in d["warnings"]
        assert_raises_rpc_error(-4, "decimals", n0.createoffer, {"asset": self.unique, "quantity": "0.5"}, {"coins": 1})
        n1.takeoffer(made["offer"])
        self.mine()
        assert_equal(self.balance(n1, self.unique), 1)
        assert_equal(self.balance(n0, self.unique), 0)

    def test_altered(self):
        self.log.info("Malformed and altered offers are refused")
        n0, n1, n2 = self.nodes
        made = n0.createoffer({"asset": self.gold, "quantity": 3}, {"coins": 9})
        self.mine()
        offer = made["offer"]

        # The asked output altered: lower price for the taker
        p = PSBT(offer)
        tx = bytearray(p.get(b"\x00"))
        # version (4) + 1 input (1 + 36 + 1 + 4) + 1 output count, then the value
        pos = 4 + 1 + 36 + 1 + 4 + 1
        value = struct.unpack("<q", tx[pos:pos + 8])[0]
        tx[pos:pos + 8] = struct.pack("<q", value - 100000000)
        p.set(b"\x00", bytes(tx))
        d = n1.decodeoffer(p.text())
        assert_equal(d["valid"], False)
        assert any("signature doesn't verify" in e for e in d["errors"])
        assert_raises_rpc_error(-4, "signature", n1.takeoffer, p.text())

        # Expiry moved
        p = PSBT(offer)
        env = bytearray(p.get(ENVELOPE_KEY))
        env[2] ^= 1
        p.set(ENVELOPE_KEY, bytes(env))
        assert any("envelope" in e for e in n1.decodeoffer(p.text())["errors"])
        assert_raises_rpc_error(-4, "envelope", n1.takeoffer, p.text())

        # Unknown envelope version or flags
        env = bytearray(PSBT(offer).get(ENVELOPE_KEY))
        for i, b in ((0, 2), (1, 0x81)):
            bad = bytearray(env)
            bad[i] = b
            p = PSBT(offer)
            p.set(ENVELOPE_KEY, bytes(bad))
            assert_raises_rpc_error(-22, "envelope", n1.decodeoffer, p.text())

        # Another chain
        p = PSBT(offer)
        p.set(CHAIN_KEY, b"\x11" * 32)
        assert any("another chain" in e for e in n1.decodeoffer(p.text())["errors"])
        assert_raises_rpc_error(-4, "another chain", n1.takeoffer, p.text())

        # Envelope stripped: a legacy offer without expiry, with a warning
        p = PSBT(offer)
        p.remove(ENVELOPE_KEY)
        d = n1.decodeoffer(p.text())
        assert_equal(d["legacy"], True)
        assert any("no expiry" in w for w in d["warnings"])

        # Truncated, garbage
        assert_raises_rpc_error(-22, None, n1.decodeoffer, offer[:-12])
        assert_raises_rpc_error(-22, None, n1.decodeoffer, "not an offer")
        assert_raises_rpc_error(-22, None, n1.decodeoffer, "0200")
        n0.canceloffer(offer)
        self.mine()

    def test_legacy(self):
        self.log.info("Legacy signed partial (RIP-15, Raven Trader Pro): decoded and taken")
        n0, n1, n2 = self.nodes
        address = n0.getnewaddress()
        n0.transfer(self.gold, 2, address)
        self.mine()
        utxo = [o for o in n0.listmyassets(self.gold, True)[self.gold]["outpoints"] if o["amount"] == 2][0]
        raw = n0.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"], "sequence": 0}], {n0.getnewaddress(): 4})
        signed = n0.signrawtransaction(raw, None, None, "SINGLE|ANYONECANPAY")["hex"]
        d = n1.decodeoffer(signed)
        assert_equal(d["valid"], True)
        assert_equal(d["legacy"], True)
        assert_equal(d["kind"], "sell")
        assert "chain" not in d
        n1.takeoffer(signed)
        self.mine()
        # Signed ALL: not an offer
        n0.transfer(self.gold, 2, address)
        self.mine()
        utxo = [o for o in n0.listmyassets(self.gold, True)[self.gold]["outpoints"] if o["amount"] == 2][0]
        raw = n0.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"]}], {n0.getnewaddress(): 4})
        signed = n0.signrawtransaction(raw)["hex"]
        assert any("hash type" in e for e in n1.decodeoffer(signed)["errors"])

    def test_reorg(self):
        self.log.info("Reorg: a take on the shorter branch, a cancel on the longer one")
        n0, n1, n2 = self.nodes
        made = n0.createoffer({"asset": self.gold, "quantity": 7}, {"coins": 7})
        self.mine()
        gold1 = self.balance(n1, self.gold)
        # n1 alone
        disconnect_nodes(n0, 1)
        disconnect_nodes(n1, 0)
        disconnect_nodes(n1, 2)
        disconnect_nodes(n2, 1)
        connect_nodes_bi(self.nodes, 0, 2)
        taken = n1.takeoffer(made["offer"])
        n1.generate(1)
        assert_equal(self.balance(n1, self.gold), gold1 + 7)
        # n0 and n2: cancel, two blocks
        cancelled = n0.canceloffer(made["offer"])
        sync_mempools([n0, n2])
        n0.generate(2)
        sync_blocks([n0, n2])
        connect_nodes_bi(self.nodes, 0, 1)
        connect_nodes_bi(self.nodes, 1, 2)
        sync_blocks(self.nodes)
        assert cancelled["txid"] in n1.getblock(n1.getblockhash(n1.getblockcount() - 1))["tx"]
        assert_equal(self.balance(n1, self.gold), gold1)
        assert n1.gettransaction(taken["txid"])["confirmations"] <= 0
        entry = [o for o in n0.listoffers(True) if o["outpoint"] == made["outpoints"][0]][0]
        assert_equal(entry["state"], "cancelled")

        self.log.info("Reorg: a confirmed take goes back to the mempool and confirms again")
        made = n0.createoffer({"asset": self.gold, "quantity": 1}, {"coins": 1})
        self.mine()
        taken = n1.takeoffer(made["offer"])
        self.mine()
        block = n0.getbestblockhash()
        for node in self.nodes:
            node.invalidateblock(block)
        assert taken["txid"] in n0.getrawmempool()
        entry = [o for o in n0.listoffers(True) if o["outpoint"] == made["outpoints"][0]][0]
        assert_equal(entry["state"], "taken")
        assert_equal(entry["spent_confirmations"], 0)
        for node in self.nodes:
            node.reconsiderblock(block)
        self.sync_all()
        entry = [o for o in n0.listoffers(True) if o["outpoint"] == made["outpoints"][0]][0]
        assert_equal(entry["spent_confirmations"], 1)

    # ---- HTLCs

    def pubkey(self, node):
        return node.validateaddress(node.getnewaddress())["pubkey"]

    def test_htlc_coins(self):
        n0, n1, n2 = self.nodes
        for template in ("evrlight", "sisyphus"):
            self.log.info("HTLC with coins (%s): fund, decode, claim, the secret is revealed" % template)
            made = n0.createhtlc({"recipient_pubkey": self.pubkey(n1), "template": template, "blocks": 50, "fund": {"coins": 12}})
            assert_equal(made["template"], template)
            assert_equal(len(made["secret"]), 64)
            assert_equal(made["locktime_type"], "height")
            assert_equal(made["locktime"], n0.getblockcount() + 50)
            self.mine()
            d = n1.decodehtlc(made["script"], made["txid"])
            assert_equal(d["state"], "funded")
            assert_equal(d["mine"], {"recipient": True, "refund": False})
            assert all(type(v) is bool for v in d["mine"].values())
            assert_equal(d["outputs"][0]["coins"], 12)
            assert "secret" not in d
            assert_equal(n0.decodehtlc(made["address"])["secret"], made["secret"])
            assert_equal(n0.decodescript(made["script"])["p2sh"], made["address"])

            assert_raises_rpc_error(-4, "doesn't match", n1.claimhtlc, made["script"], "00" * 31 + "01", made["txid"])
            assert_raises_rpc_error(-4, "not in this wallet", n2.claimhtlc, made["script"], made["secret"], made["txid"])
            dry = n1.claimhtlc(made["script"], made["secret"], made["txid"], {"dry_run": True})
            assert "txid" not in dry
            balance = n1.getbalance()
            claim = n1.claimhtlc(made["script"], made["secret"], made["txid"])
            self.mine()
            assert_equal(n1.getbalance(), balance + 12 - claim["fee"])
            # The maker learns the secret from the claim
            d = n0.decodehtlc(claim["txid"])
            assert_equal(d["secret"], made["secret"])
            assert_equal(d["claim_txid"], claim["txid"])
            assert_raises_rpc_error(-4, "spent", n1.claimhtlc, made["script"], made["secret"], made["txid"])

            self.log.info("HTLC refund (%s): refused before the locktime, then sent" % template)
            made = n0.createhtlc({"recipient_pubkey": self.pubkey(n1), "template": template, "blocks": 5, "fund": {"coins": 3}})
            self.mine()
            assert_raises_rpc_error(-4, "blocks left", n0.refundhtlc, made["address"])
            # nLockTime = locktime is final only in the block after the locktime
            self.mine(made["locktime"] - n0.getblockcount() - 2)
            assert_raises_rpc_error(-4, "(2 blocks left)", n0.refundhtlc, made["address"])
            self.mine()
            assert_raises_rpc_error(-4, "(1 blocks left)", n0.refundhtlc, made["address"])
            assert_equal(n0.decodehtlc(made["address"])["refund_opens_in"], 1)
            self.mine()
            assert_equal(n0.decodehtlc(made["address"])["refund_opens_in"], 0)
            assert_raises_rpc_error(-4, "refund key is not in this wallet", n1.refundhtlc, made["script"], made["txid"])
            refund = n0.refundhtlc(made["address"])
            self.mine()
            assert_equal(n0.decodehtlc(made["address"])["state"], "spent")
            assert n0.getrawtransaction(refund["txid"], 1)["locktime"] == made["locktime"]

    def test_htlc_swap(self):
        self.log.info("Swap with two HTLCs: n0 locks GOLD, n1 locks coins under n0's hash; n0 claims, n1 learns the secret")
        n0, n1, n2 = self.nodes
        if not self.p2sh_assets:
            self.log.info("Assets at script-hash addresses aren't allowed on this chain: an asset HTLC is refused, and so is a P2SH receiving address for an asset")
            assert_raises_rpc_error(-4, "Assets can't be sent to a script hash address on this chain",
                                    n0.createhtlc, {"recipient_pubkey": self.pubkey(n1), "blocks": 40, "fund": {"asset": self.gold, "quantity": 5, "coins": "0.5"}})
            p2sh = n1.addmultisigaddress(1, [self.pubkey(n1)])
            assert_raises_rpc_error(-4, "script hash address on this chain yet", n1.createoffer, {"coins": 10}, {"asset": self.gold, "quantity": 1}, {"address": p2sh})
            made = n0.createoffer({"asset": self.gold, "quantity": 1}, {"coins": 1})
            self.mine()
            assert_raises_rpc_error(-4, "script hash address on this chain yet", n1.takeoffer, made["offer"], {"address": p2sh})
            n0.canceloffer(made["offer"])
            self.mine()
            self.log.info("The same two-HTLC exchange with coins on both sides")
            a = n0.createhtlc({"recipient_pubkey": self.pubkey(n1), "blocks": 40, "fund": {"coins": 5}})
            self.mine()
            da = n1.decodehtlc(a["script"], a["txid"])
            b = n1.createhtlc({"recipient_pubkey": self.pubkey(n0), "hash": da["hash"], "blocks": 20, "fund": {"coins": 4}})
            assert "secret" not in b
            self.mine()
            claim_b = n0.claimhtlc(b["script"], "", b["txid"])  # n0 has the secret stored
            self.mine()
            secret = n1.decodehtlc(claim_b["txid"])["secret"]
            assert_equal(secret, a["secret"])
            balance = n1.getbalance()
            claim_a = n1.claimhtlc(a["script"], secret, a["txid"])
            self.mine()
            assert_equal(n1.getbalance(), balance + 5 - claim_a["fee"])
            return
        a = n0.createhtlc({"recipient_pubkey": self.pubkey(n1), "blocks": 40, "fund": {"asset": self.gold, "quantity": 5, "coins": "0.5"}})
        self.mine()
        da = n1.decodehtlc(a["script"], a["txid"])
        assert_equal(sorted(((o.get("asset", ""), o["coins"]) for o in da["outputs"])), [("", Decimal("0.5")), (self.gold, 0)])
        b = n1.createhtlc({"recipient_pubkey": self.pubkey(n0), "hash": da["hash"], "blocks": 20, "fund": {"coins": 40}})
        assert "secret" not in b
        self.mine()
        claim_b = n0.claimhtlc(b["script"], "", b["txid"])  # n0 has the secret stored
        self.mine()
        secret = n1.decodehtlc(claim_b["txid"])["secret"]
        assert_equal(secret, a["secret"])
        gold = self.balance(n1, self.gold)
        claim_a = n1.claimhtlc(a["script"], secret, a["txid"])
        assert_equal(sorted(r.get("asset", "coins") for r in claim_a["received"]), [self.gold, "coins"])
        self.mine()
        assert_equal(self.balance(n1, self.gold), gold + 5)

        self.log.info("Asset HTLC whose coins don't cover the fee: the wallet pays it")
        c = n0.createhtlc({"recipient_pubkey": self.pubkey(n1), "blocks": 5, "fund": {"asset": self.gold, "quantity": 1}})
        self.mine(6)
        refund = n0.refundhtlc(c["script"], c["txid"])
        self.mine()
        assert_equal(refund["received"], [{"asset": self.gold, "kind": "sub", "quantity": 1}])

    def test_htlc_timelock(self):
        self.log.info("HTLC with a time lock (as the Sisyphus wallet uses)")
        n0, n1, n2 = self.nodes
        now = n0.getblock(n0.getbestblockhash())["mediantime"]
        made = n0.createhtlc({"recipient_pubkey": self.pubkey(n1), "template": "sisyphus", "locktime": now + 3600, "fund": {"coins": 2}})
        assert_equal(made["locktime_type"], "time")
        self.mine()
        assert_raises_rpc_error(-4, "seconds left", n0.refundhtlc, made["address"])
        set_node_times(self.nodes, now + 7200)
        self.mine(12)
        n0.refundhtlc(made["address"])
        self.mine()
        set_node_times(self.nodes, 0)

    def test_htlc_errors(self):
        self.log.info("HTLC arguments that are refused")
        n0, n1, n2 = self.nodes
        pk = self.pubkey(n1)
        assert_raises_rpc_error(-8, "recipient_pubkey", n0.createhtlc, {})
        assert_raises_rpc_error(-5, "compressed", n0.createhtlc, {"recipient_pubkey": "02" + "00" * 32})
        assert_raises_rpc_error(-8, "template", n0.createhtlc, {"recipient_pubkey": pk, "template": "other"})
        assert_raises_rpc_error(-4, "same", n0.createhtlc, {"recipient_pubkey": pk, "refund_pubkey": pk})
        assert_raises_rpc_error(-4, "32 zero bytes", n0.createhtlc, {"recipient_pubkey": pk, "hash": "66687aadf862bd776c8fc18b8e9f8e20089714856ee233b3902a591d0d5f2925"})
        assert_raises_rpc_error(-8, "not both", n0.createhtlc, {"recipient_pubkey": pk, "locktime": 5, "blocks": 5})
        assert_raises_rpc_error(-4, "passed", n0.createhtlc, {"recipient_pubkey": pk, "locktime": 5})
        assert_raises_rpc_error(-8, None, n0.decodehtlc, "51")
        assert_raises_rpc_error(-8, None, n0.decodehtlc, n0.getnewaddress())
        # Unfunded: stored, decodes, nothing to claim
        made = n0.createhtlc({"recipient_pubkey": pk})
        assert_equal(n0.decodehtlc(made["address"])["state"], "unfunded")
        assert_raises_rpc_error(-4, "Give the funding", n0.refundhtlc, made["address"])

    def run_test(self):
        self.setup_chain_state()
        # X Coin: assets at P2SH come with assets_v2 (not on this branch)
        info = self.nodes[0].getblockchaininfo()
        assets_v2 = info["bip9_softforks"].get("assets_v2") or info.get("height_softforks", {}).get("assets_v2")
        self.p2sh_assets = assets_v2 is not None and assets_v2["status"] == "active"
        self.test_sell()
        self.test_buy_and_swap()
        self.test_exact_utxo_and_minconf()
        self.test_double_take()
        self.test_cancel_and_expiry()
        self.test_ladder()
        self.test_owner_tokens()
        self.test_vote_tokens()
        self.test_unique()
        self.test_altered()
        self.test_legacy()
        self.test_reorg()
        self.test_htlc_coins()
        self.test_htlc_swap()
        self.test_htlc_timelock()
        self.test_htlc_errors()


if __name__ == "__main__":
    OffersTest().main()
