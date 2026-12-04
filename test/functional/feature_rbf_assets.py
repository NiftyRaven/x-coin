#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Opt-in replace-by-fee (BIP 125) with assets. docs/proposals/rbf.md

- the wallet signals only when asked (-walletrbf=0 by default; replaceable on sendtoaddress, sendfromaddress,
  sendmany, transfer, transferfromaddress(es), fundrawtransaction and createrawtransaction);
- the BIP 125 rules of the mempool: a higher fee and fee rate, its own relay paid, opt-out respected;
- bumpfee for coin and asset transactions (issue, sub, unique, reissue, transfer, message, qualifier, restricted
  asset, tag, address freeze, global freeze): only the RVN change pays, every asset output stays; no RVN change:
  refused;
- a replacement takes the slot (name, tag, global freeze) of a transaction it evicts only with the same operation;
- a replacement that would take a slot another transaction holds is refused before it evicts anything.

Nodes:
  node0  wallet (-walletrbf=0, the default, then 1)
  node1  relays
"""

from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_greater_than, assert_raises_rpc_error, connect_nodes_bi, sync_blocks, sync_mempools

CID0 = "QmTqu3Lk3gmTsQVtjU7rYYM37EAW4xNmbuEAp2Mjr4AV7E"
CID1 = "QmPZ9gcCEpqKTo6aq61g2nXGUhM4iCL3ewB6LDXZCtioEB"
RBF = 0xfffffffd


def first(result):
    return result[0] if isinstance(result, list) else result


class RbfAssetsTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        common = ["-assetindex", "-txindex", "-fallbackfee=0.0001", "-mempoolreplacement=1"]
        self.extra_args = [common, common]

    # ---- helpers

    def mine(self, n=1):
        self.nodes[0].generate(n)
        sync_blocks(self.nodes)

    def signals(self, txid):
        return any(i["sequence"] <= RBF for i in self.nodes[0].getrawtransaction(txid, True)["vin"])

    def replaceable(self, txid):
        return self.nodes[0].gettransaction(txid)["bip125-replaceable"]

    def bump(self, txid, options=None):
        """bumpfee, and check that the replacement took the original's place on both nodes, with the same inputs
        and every output but the RVN change unchanged"""
        n0 = self.nodes[0]
        sync_mempools(self.nodes)
        before = n0.getrawtransaction(txid, True)
        result = n0.bumpfee(txid, options or {})
        assert_equal(result["errors"], [])
        new = result["txid"]
        assert_greater_than(result["fee"], result["origfee"])
        sync_mempools(self.nodes)
        for node in self.nodes:
            pool = node.getrawmempool()
            assert txid not in pool
            assert new in pool
        after = n0.getrawtransaction(new, True)
        assert_equal(sorted((i["txid"], i["vout"]) for i in before["vin"]), sorted((i["txid"], i["vout"]) for i in after["vin"]))
        after_outs = [(o["scriptPubKey"]["hex"], o["value"]) for o in after["vout"]]
        changed = []
        for out in before["vout"]:
            key = (out["scriptPubKey"]["hex"], out["value"])
            if key in after_outs:
                after_outs.remove(key)
            else:
                changed.append(out)
        # at most the RVN change differs (lower, or gone if it would be dust)
        assert len(changed) <= 1, before
        for out in changed:
            assert_equal(out["scriptPubKey"]["type"], "pubkeyhash")
            assert n0.validateaddress(out["scriptPubKey"]["addresses"][0])["ismine"]
        for hexscript, value in after_outs:
            assert_equal(n0.decodescript(hexscript)["type"], "pubkeyhash")
            assert value < changed[0]["value"]
        assert_equal(n0.gettransaction(txid)["walletconflicts"], [new])
        return new, before, after

    def utxo(self, minimum):
        for u in self.nodes[0].listunspent():
            if u["amount"] >= minimum and u["spendable"]:
                return u
        raise AssertionError("no coin of %s" % minimum)

    def inputs_of(self, txid):
        decoded = self.nodes[0].getrawtransaction(txid, True)
        inputs = [{"txid": i["txid"], "vout": i["vout"]} for i in decoded["vin"]]
        total = sum(self.nodes[0].getrawtransaction(i["txid"], True)["vout"][i["vout"]]["value"] for i in decoded["vin"])
        return inputs, total

    def raw_replacement(self, txid, outputs_fn, extra_fee=Decimal("0.01")):
        """Signed transaction on the inputs of txid, paying the fee of txid plus extra_fee"""
        n0 = self.nodes[0]
        inputs, total = self.inputs_of(txid)
        fee = n0.getmempoolentry(txid)["fee"] + extra_fee
        signed = n0.signrawtransaction(n0.createrawtransaction(inputs, outputs_fn(total, fee), 0, True))
        assert signed["complete"], signed
        return signed["hex"]

    def asset_outpoints(self, name):
        return [(o["txid"], o["vout"]) for o in self.nodes[0].listmyassets(name, True)[name]["outpoints"]]

    # ---- tests

    def test_wallet_default_off(self):
        n0, n1 = self.nodes
        self.log.info("The wallet signals only when asked")
        txid = n0.sendtoaddress(n1.getnewaddress(), 1)
        assert not self.signals(txid)
        assert_equal(self.replaceable(txid), "no")
        assert_raises_rpc_error(-4, "Transaction is not BIP 125 replaceable", n0.bumpfee, txid)

        txid = n0.sendtoaddress(n1.getnewaddress(), 1, "", "", False, None, "UNSET", True)
        assert self.signals(txid)
        assert_equal(self.replaceable(txid), "yes")
        self.bump(txid)

        txid = n0.sendtoaddress(address=n1.getnewaddress(), amount=1, replaceable=True)
        assert self.signals(txid)
        # conf_target and estimate_mode are read from their own places again
        txid2 = n0.sendtoaddress(address=n1.getnewaddress(), amount=1, conf_target=3, estimate_mode="ECONOMICAL")
        assert not self.signals(txid2)
        assert_raises_rpc_error(-8, "Invalid estimate_mode parameter", n0.sendtoaddress, n1.getnewaddress(), 1, "", "", False, 3, "BAD")

        txid = n0.sendmany("", {n1.getnewaddress(): 1, n1.getnewaddress(): 2}, 1, "", [], None, "UNSET", True)
        assert self.signals(txid)
        old_fee = -n0.gettransaction(txid)["fee"]
        self.bump(txid, {"totalFee": int(old_fee * 100000000) + 100000})

        txid = n0.sendmany(fromaccount="", amounts={n1.getnewaddress(): 1}, replaceable=False)
        assert not self.signals(txid)

        src = n0.getnewaddress()
        n0.sendtoaddress(src, 20)
        self.mine()
        txid = n0.sendfromaddress(src, n1.getnewaddress(), 1, "", "", False, None, "UNSET", True)
        assert self.signals(txid)
        self.bump(txid)

        raw = n0.createrawtransaction([], {n1.getnewaddress(): 3})
        funded = n0.fundrawtransaction(raw, {"replaceable": True})
        txid = n0.sendrawtransaction(n0.signrawtransaction(funded["hex"])["hex"])
        assert self.signals(txid)
        self.bump(txid)

        coin = self.utxo(5)
        raw = n0.createrawtransaction([{"txid": coin["txid"], "vout": coin["vout"]}], {n1.getnewaddress(): coin["amount"] - Decimal("0.01")}, 0, True)
        assert_equal(n0.decoderawtransaction(raw)["vin"][0]["sequence"], RBF)
        assert_raises_rpc_error(-8, "Sequence number(s) contradict replaceable option", n0.createrawtransaction,
                                [{"txid": coin["txid"], "vout": coin["vout"], "sequence": 0xffffffff}], {n1.getnewaddress(): 1}, 0, True)

        self.log.info("bumpfee refuses a transaction without RVN change")
        txid = n0.sendrawtransaction(n0.signrawtransaction(raw)["hex"])
        assert_equal(self.replaceable(txid), "yes")
        assert_raises_rpc_error(-4, "no RVN change output", n0.bumpfee, txid)
        self.mine()

    def test_bip125_rules(self):
        n0, n1 = self.nodes
        self.log.info("BIP 125 in the mempool: opt-out kept, a higher fee, its own relay paid")
        coin = self.utxo(10)
        dest = n1.getnewaddress()

        def spend(value, sequence):
            raw = n0.createrawtransaction([{"txid": coin["txid"], "vout": coin["vout"], "sequence": sequence}], {dest: value})
            return n0.signrawtransaction(raw)["hex"]

        txid = n0.sendrawtransaction(spend(coin["amount"] - Decimal("0.01"), 0xfffffffe))
        assert_raises_rpc_error(-26, "txn-mempool-conflict", n0.sendrawtransaction, spend(coin["amount"] - Decimal("0.05"), RBF))
        self.mine()
        assert txid in n0.getblock(n0.getbestblockhash())["tx"]

        coin = self.utxo(10)
        original = n0.sendrawtransaction(spend(coin["amount"] - Decimal("0.01"), RBF))
        assert_raises_rpc_error(-26, "insufficient fee", n0.sendrawtransaction, spend(coin["amount"] - Decimal("0.01"), RBF - 1))
        # one satoshi more doesn't pay for its own relay
        assert_raises_rpc_error(-26, "insufficient fee", n0.sendrawtransaction, spend(coin["amount"] - Decimal("0.01000001"), RBF - 1))
        second = n0.sendrawtransaction(spend(coin["amount"] - Decimal("0.02"), RBF))
        sync_mempools(self.nodes)
        assert original not in n1.getrawmempool()
        assert second in n1.getrawmempool()
        self.mine()

    def test_asset_bumps(self):
        n0, n1 = self.nodes
        self.log.info("bumpfee of asset transactions: the operation stays, only the RVN change pays")
        self.restart_node(0, self.extra_args[0] + ["-walletrbf=1"])
        connect_nodes_bi(self.nodes, 0, 1)

        # issue: the burn stays, the name is issued once
        txid = n0.issue("ROYAL", 1000, "", "", 0, True, True, CID0)[0]
        assert self.signals(txid)
        new, before, after = self.bump(txid)
        assert_equal(len([o for o in after["vout"] if o["value"] == 500]), 1)
        self.mine()
        assert_equal(n0.getassetdata("ROYAL")["amount"], 1000)
        assert_equal(n0.listmyassets("ROYAL")["ROYAL"], 1000)
        assert new in n0.getblock(n0.getbestblockhash())["tx"]

        # a reissue (one per asset in the mempool: the replacement takes the original's place)
        txid = n0.reissue("ROYAL", 500, n0.getnewaddress(), "", True, -1, CID1)[0]
        self.bump(txid)
        self.mine()
        assert_equal(n0.getassetdata("ROYAL")["amount"], 1500)
        assert_equal(n0.getassetdata("ROYAL")["ipfs_hash"], CID1)

        # a transfer, asset change kept
        holder = n1.getnewaddress()
        txid = n0.transfer("ROYAL", 100, holder, "", 0, "", "", True)[0]
        self.bump(txid)
        self.mine()
        assert_equal(n1.listassetbalancesbyaddress(holder)["ROYAL"], 100)
        assert_equal(n0.listmyassets("ROYAL")["ROYAL"], 1400)

        # a transfer that doesn't signal can't be bumped, even with -walletrbf=1
        txid = n0.transfer("ROYAL", 1, holder, "", 0, "", "", False)[0]
        assert not self.signals(txid)
        assert_raises_rpc_error(-4, "Transaction is not BIP 125 replaceable", n0.bumpfee, txid)
        self.mine()

        # a sub asset and unique assets
        self.bump(n0.issue("ROYAL/SUB", 10)[0])
        self.mine()
        self.bump(n0.issueunique("ROYAL", ["ONE", "TWO"])[0])
        self.mine()
        assert_equal(n0.listmyassets("ROYAL#ONE")["ROYAL#ONE"], 1)
        assert_equal(n0.getassetdata("ROYAL/SUB")["amount"], 10)

        self.log.info("Messages: the message stays with the replacement")
        txid = first(n0.sendmessage("ROYAL!", CID0))
        assert self.signals(txid)
        new, before, after = self.bump(txid)
        assert any(o["scriptPubKey"].get("asset", {}).get("message") == CID0 for o in after["vout"])
        self.mine()

    def test_restricted(self):
        n0, n1 = self.nodes
        self.log.info("Qualifiers, restricted assets, tags and freezes: bumped as the same operation")
        forks = n0.getblockchaininfo().get('bip9_softforks', {})
        if 'messaging_restricted' in forks:  # Evrmore has restricted assets from genesis, no deployment
            assert_equal("active", forks['messaging_restricted']['status'])
        self.bump(first(n0.issuequalifierasset("#KYC", 3)))
        self.mine()
        holder = n1.getnewaddress()
        other = n1.getnewaddress()
        txid = first(n0.addtagtoaddress("#KYC", holder))
        assert self.signals(txid)
        self.bump(txid)
        self.mine()
        assert n0.checkaddresstag(holder, "#KYC")
        # node0's own address for the restricted asset and its change (the verifier needs #KYC there too)
        mine_r = n0.getnewaddress()
        tagged = self.bump(first(n0.addtagtoaddress("#KYC", mine_r)))[2]
        # the tag burn (0.1 per address), for the hand-made tag changes below
        tag_burn = [o["scriptPubKey"]["addresses"][0] for o in tagged["vout"] if o["value"] == Decimal("0.1")][0]
        self.mine()

        self.bump(first(n0.issuerestrictedasset("$ROYAL", 1000, "#KYC", mine_r)))
        self.mine()
        assert_equal(n0.getassetdata("$ROYAL")["amount"], 1000)

        self.bump(first(n0.transfer("$ROYAL", 10, holder, "", 0, "", mine_r, True)))
        self.mine()
        assert_equal(n1.listassetbalancesbyaddress(holder)["$ROYAL"], 10)
        # a restricted transfer to an address without the tag stays refused
        assert_raises_rpc_error(None, "", n0.transfer, "$ROYAL", 1, other, "", 0, "", mine_r)

        self.bump(first(n0.freezeaddress("$ROYAL", holder)))
        self.mine()
        assert n0.checkaddressrestriction(holder, "$ROYAL")
        self.bump(first(n0.unfreezeaddress("$ROYAL", holder)))
        self.mine()
        assert not n0.checkaddressrestriction(holder, "$ROYAL")

        txid = first(n0.freezerestrictedasset("$ROYAL"))
        bumped = self.bump(txid)[0]

        self.log.info("A global freeze is replaced only by a global freeze")
        unfreeze = self.raw_replacement(bumped, lambda total, fee: {
            n0.getnewaddress(): {"unfreeze_asset": {"asset_name": "$ROYAL"}},
            n0.getnewaddress(): total - fee})
        assert_raises_rpc_error(-26, "replacement-changes-asset-operation", n0.sendrawtransaction, unfreeze)
        assert bumped in n0.getrawmempool()
        self.mine()
        assert n0.checkglobalrestriction("$ROYAL")
        self.bump(first(n0.unfreezerestrictedasset("$ROYAL")))
        self.mine()
        assert not n0.checkglobalrestriction("$ROYAL")

        self.log.info("A tag change is replaced only by the same change of the same tag and address")
        txid = first(n0.removetagfromaddress("#KYC", holder))
        assert self.signals(txid)
        kyc_change = sum(o["scriptPubKey"]["asset"]["amount"] for o in n0.getrawtransaction(txid, True)["vout"]
                         if o["scriptPubKey"].get("asset", {}).get("name") == "#KYC")
        add = self.raw_replacement(txid, lambda total, fee: {
            n0.getnewaddress(): {"tag_addresses": {"qualifier": "#KYC", "addresses": [holder], "change_quantity": int(kyc_change)}},
            tag_burn: Decimal("0.1"), n0.getnewaddress(): total - fee - Decimal("0.1")})
        assert_raises_rpc_error(-26, "replacement-changes-asset-operation", n0.sendrawtransaction, add)
        assert txid in n0.getrawmempool()
        # the same removal with a higher fee replaces it
        remove = self.raw_replacement(txid, lambda total, fee: {
            n0.getnewaddress(): {"untag_addresses": {"qualifier": "#KYC", "addresses": [holder], "change_quantity": int(kyc_change)}},
            tag_burn: Decimal("0.1"), n0.getnewaddress(): total - fee - Decimal("0.1")})
        new = n0.sendrawtransaction(remove)
        assert txid not in n0.getrawmempool()
        self.mine()
        assert new in n0.getblock(n0.getbestblockhash())["tx"]
        assert not n0.checkaddresstag(holder, "#KYC")

        self.log.info("A replacement can't take a tag change another transaction holds, and evicts nothing trying")
        # two coins of #KYC: one for the wallet's tag, one for the raw transaction
        n0.transferqualifier("#KYC", 1, n0.getnewaddress())
        self.mine()
        coins = self.asset_outpoints("#KYC")
        assert_equal(len(coins), 2)
        holder_tx = first(n0.addtagtoaddress("#KYC", holder))
        used = [(i["txid"], i["vout"]) for i in n0.getrawtransaction(holder_tx, True)["vin"]]
        free = [c for c in coins if c not in used]
        assert_equal(len(free), 1)
        coin = self.utxo(5)
        victim = n0.sendrawtransaction(n0.signrawtransaction(n0.createrawtransaction(
            [{"txid": coin["txid"], "vout": coin["vout"]}], {n0.getnewaddress(): coin["amount"] - Decimal("0.01")}, 0, True))["hex"])
        kyc_left = n0.listmyassets("#KYC", True)["#KYC"]["outpoints"]
        qty = [o["amount"] for o in kyc_left if (o["txid"], o["vout"]) == free[0]][0]
        thief = n0.signrawtransaction(n0.createrawtransaction(
            [{"txid": coin["txid"], "vout": coin["vout"]}, {"txid": free[0][0], "vout": free[0][1]}],
            {n0.getnewaddress(): {"tag_addresses": {"qualifier": "#KYC", "addresses": [holder], "change_quantity": int(qty)}},
             tag_burn: Decimal("0.1"), n0.getnewaddress(): coin["amount"] - Decimal("0.2")}, 0, True))
        assert thief["complete"], thief
        assert_raises_rpc_error(-26, "bad-txns-adding-tag-already-in-mempool", n0.sendrawtransaction, thief["hex"])
        pool = n0.getrawmempool()
        assert victim in pool and holder_tx in pool
        self.mine()
        assert n0.checkaddresstag(holder, "#KYC")

    def test_names(self):
        n0 = self.nodes[0]
        self.log.info("A replacement can't double-issue a name, but takes the place of the issue it evicts")
        txid = n0.issue("NAMEX", 1)[0]
        burn = [o for o in n0.getrawtransaction(txid, True)["vout"] if o["value"] == 500][0]["scriptPubKey"]["addresses"][0]
        issue = {"issue": {"asset_name": "NAMEX", "asset_quantity": 1, "units": 0, "reissuable": 0, "has_ipfs": 0}}

        def issue_outputs(total, fee):
            return {burn: 500, n0.getnewaddress(): total - 500 - fee, n0.getnewaddress(): issue}

        # from other coins: the name is held by the first
        coin = self.utxo(600)
        other = n0.signrawtransaction(n0.createrawtransaction([{"txid": coin["txid"], "vout": coin["vout"]}],
                                                              issue_outputs(coin["amount"], Decimal("0.01")), 0, True))["hex"]
        assert_raises_rpc_error(-26, "Asset with this name is already in the mempool", n0.sendrawtransaction, other)

        # from the first one's coins, with a higher fee: it takes the first one's place
        replacement = n0.sendrawtransaction(self.raw_replacement(txid, issue_outputs))
        assert txid not in n0.getrawmempool()
        # the other one is still refused: now the replacement holds the name
        assert_raises_rpc_error(-26, "Asset with this name is already in the mempool", n0.sendrawtransaction, other)
        sync_mempools(self.nodes)
        self.mine()
        assert replacement in n0.getblock(n0.getbestblockhash())["tx"]
        assert_equal(n0.getassetdata("NAMEX")["amount"], 1)

        self.log.info("A replacement may issue another name, or none (a cancel); the first name is free again")
        txid = n0.issue("NAMEY", 1)[0]
        issue["issue"]["asset_name"] = "NAMEZ"
        n0.sendrawtransaction(self.raw_replacement(txid, issue_outputs))
        self.mine()
        assert_equal(n0.getassetdata("NAMEZ")["amount"], 1)
        n0.issue("NAMEY", 1)
        self.mine()
        assert_equal(n0.getassetdata("NAMEY")["amount"], 1)

        txid = n0.issue("NAMEW", 1)[0]
        n0.sendrawtransaction(self.raw_replacement(txid, lambda total, fee: {n0.getnewaddress(): total - fee}))
        self.mine()
        n0.issue("NAMEW", 1)
        self.mine()
        assert_equal(n0.getassetdata("NAMEW")["amount"], 1)

        self.log.info("A reissue dropped by its replacement (a cancel) frees the asset for the next reissue")
        txid = n0.reissue("ROYAL", 1, n0.getnewaddress())[0]
        owner = [o for o in n0.getrawtransaction(txid, True)["vout"] if o["scriptPubKey"].get("asset", {}).get("name") == "ROYAL!"][0]
        owner_addr = owner["scriptPubKey"]["addresses"][0]
        n0.sendrawtransaction(self.raw_replacement(txid, lambda total, fee: {
            owner_addr: {"transfer": {"ROYAL!": 1}}, n0.getnewaddress(): total - fee}))
        self.mine()
        assert_equal(n0.getassetdata("ROYAL")["amount"], 1500)
        n0.reissue("ROYAL", 1, n0.getnewaddress())
        self.mine()
        assert_equal(n0.getassetdata("ROYAL")["amount"], 1501)

    def run_test(self):
        n0, n1 = self.nodes
        n0.generate(432)
        n0.sendtoaddress(n1.getnewaddress(), 2500)
        self.mine()
        self.test_wallet_default_off()
        self.test_bip125_rules()
        self.test_asset_bumps()
        self.test_restricted()
        self.test_names()


if __name__ == '__main__':
    RbfAssetsTest().main()
