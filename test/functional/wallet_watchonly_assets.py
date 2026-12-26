#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Assets at addresses that a wallet only watches: balances, listing, spends, rescan and PSBT funding.

node 0 issues, node 1 holds the keys, node 2 watches.
"""

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes_bi

BURN_REISSUE = "n1ReissueAssetXXXXXXXXXXXXXXWG9NLd"


class WatchOnlyAssetsTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.extra_args = [["-assetindex", "-fallbackfee=0.01"] for _ in range(3)]

    def mine(self):
        self.sync_all()
        self.nodes[0].generate(1)
        self.sync_all()

    def watched(self, name="*"):
        return self.nodes[2].listmyassets(name, False, 1000, 0, 0, True)

    def run_test(self):
        n0, n1, n2 = self.nodes
        n0.generate(1)
        self.sync_all()
        for _ in range(18):
            n0.generate(25)
        self.sync_all()
        for node in (n1, n2):
            n0.sendtoaddress(node.getnewaddress(), 1000)
        n0.issue("GOLD", 1000, "", "", 2)
        n0.issue("CORP", 5)
        n0.issue("OWN", 10)
        n0.issuequalifierasset("#KYC", 2)
        self.mine()

        self.log.info("Received before and after the import")
        key = n1.getnewaddress()       # watched with its public key
        bare = n1.getnewaddress()      # watched as an address only
        n0.transfer("GOLD", 100, key)
        self.mine()
        before = n2.listmyassets()
        n2.importpubkey(n1.validateaddress(key)["pubkey"], "", False)
        n2.importaddress(bare, "", False)
        assert_equal(self.watched(), {})
        n2.rescanblockchain()
        assert_equal(self.watched(), {"GOLD": 100})
        n0.transfer("GOLD", 30, bare)
        n0.transfer("OWN!", 1, key)
        self.sync_all()
        # unconfirmed and from somebody else: not counted, as for own addresses
        assert_equal(self.watched()["GOLD"], 100)
        self.mine()
        assert_equal(self.watched(), {"GOLD": 130, "OWN!": 1})

        self.log.info("Nothing changes for whoever doesn't ask")
        assert_equal(before, {})
        assert_equal(n2.listmyassets(), {})
        assert_equal(n2.listmyassets("GOLD", True), {})
        assert_equal(n2.listassetbalancesbyaddress(key), {"GOLD": 100, "OWN!": 1})
        assert_raises_rpc_error(None, "", n2.transfer, "GOLD", 1, n0.getnewaddress())
        assert_raises_rpc_error(-32600, "Wallet doesn't have asset: OWN!", n2.reissue, "OWN", 1, n0.getnewaddress())
        assert_equal(n2.viewallmessagechannels(), [])
        assert_equal(n2.listtransactions("*", 100, 0, False)[-1]["category"], "receive")
        assert all("asset_details" not in t or not t["asset_details"] for t in [n2.gettransaction(n2.listtransactions()[-1]["txid"])])
        assert_equal(n1.listmyassets()["GOLD"], 130)

        self.log.info("Listing")
        verbose = n2.listmyassets("GOLD", True, 10, 0, 0, True)["GOLD"]
        assert_equal(verbose["balance"], 130)
        assert_equal(sorted((o["amount"], o["spendable"]) for o in verbose["outpoints"]), [(30, False), (100, False)])
        assert_equal([o["spendable"] for o in n1.listmyassets("GOLD", True, 10, 0, 0, True)["GOLD"]["outpoints"]], [True, True])
        assert "spendable" not in n1.listmyassets("GOLD", True)["GOLD"]["outpoints"][0]
        assert_equal(n2.listmyassets(asset="OWN*", include_watchonly=True), {"OWN!": 1})
        # own and watched together
        n0.transfer("GOLD", 7, n2.getnewaddress())
        self.mine()
        assert_equal(n2.listmyassets("GOLD"), {"GOLD": 7})
        assert_equal(self.watched("GOLD"), {"GOLD": 137})
        assert_equal(sorted((o["amount"], o["spendable"]) for o in n2.listmyassets("GOLD", True, 10, 0, 0, True)["GOLD"]["outpoints"]), [(7, True), (30, False), (100, False)])

        self.log.info("PSBT: the watching wallet funds, the keys sign")
        dest = n0.getnewaddress()
        assert_raises_rpc_error(-4, "Insufficient asset funds: GOLD", n2.walletcreatefundedpsbt, [], [{dest: {"transfer": {"GOLD": 50}}}])
        # 30 units are at an address whose key isn't known, so the size of the input isn't either
        assert_raises_rpc_error(-4, "Insufficient asset funds: GOLD", n2.walletcreatefundedpsbt, [], [{dest: {"transfer": {"GOLD": 120}}}], 0, {"includeWatching": True})
        funded = n2.walletcreatefundedpsbt([], [{dest: {"transfer": {"GOLD": 100}}}], 0, {"includeWatching": True, "assetChangeAddress": key})
        summary = n2.decodepsbt(funded["psbt"])["summary"]
        assert_equal(summary["assets"][0]["in"], 100 if len(summary["assets"][0]["from"]) == 1 else 107)
        one = n2.walletprocesspsbt(funded["psbt"])
        assert_equal(one["complete"], False)
        two = n1.walletprocesspsbt(one["psbt"])
        assert_equal(two["complete"], True)
        n0.sendrawtransaction(n0.finalizepsbt(two["psbt"])["hex"])
        self.sync_all()
        # spent for the watching wallet, too
        assert_equal(self.watched("GOLD")["GOLD"], 37)
        self.mine()
        assert_equal(self.watched("GOLD")["GOLD"], 37)

        self.log.info("Owner token: a reissue of which the watching wallet pays the fee")
        n2.lockunspent(False, [{"txid": u["txid"], "vout": u["vout"]} for u in n2.listunspent() if not u["spendable"]])
        funded = n2.walletcreatefundedpsbt([], [{BURN_REISSUE: 100}, {dest: {"reissue": {"asset_name": "OWN", "asset_quantity": 5, "owner_change_address": key}}}], 0, {"includeWatching": True})
        two = n1.walletprocesspsbt(n2.walletprocesspsbt(funded["psbt"])["psbt"])
        assert "a signature spends the owner token OWN! of this wallet" in "".join(two["warnings"])
        assert_equal(two["complete"], True)
        n0.sendrawtransaction(n0.finalizepsbt(two["psbt"])["hex"])
        self.mine()
        assert_equal(self.watched("OWN*"), {"OWN!": 1})

        self.log.info("Sent by others: the asset is gone although the watching wallet has no output of it")
        n1.transfer("OWN!", 1, n0.getnewaddress())
        self.mine()
        assert_equal(self.watched("OWN*"), {})
        assert_equal(n2.listmyassets(asset="OWN*"), {})

        self.log.info("Restricted assets: a frozen address is left out, as for own ones")
        n0.addtagtoaddress("#KYC", key)
        n0.addtagtoaddress("#KYC", dest)
        self.mine()
        n0.issuerestrictedasset("$CORP", 50, "#KYC", dest)
        self.mine()
        n0.transfer("$CORP", 20, key)
        self.mine()
        assert_equal(self.watched("$CORP"), {"$CORP": 20})
        n0.freezeaddress("$CORP", key)
        self.mine()
        assert_equal(self.watched("$CORP"), {})
        n0.unfreezeaddress("$CORP", key)
        self.mine()
        assert_equal(self.watched("$CORP"), {"$CORP": 20})

        self.log.info("Reorganisation and restart")
        n1.transfer("GOLD", 10, bare)
        self.mine()
        held = self.watched()
        tip = n0.getbestblockhash()
        for node in self.nodes:
            node.invalidateblock(tip)
        for node in self.nodes:
            node.reconsiderblock(tip)
        self.sync_all()
        assert_equal(self.watched(), held)
        self.stop_node(2)
        self.start_node(2)
        for i in (0, 1):
            connect_nodes_bi(self.nodes, i, 2)
        self.sync_all()
        assert_equal(self.watched(), held)

        self.log.info("P2SH, where the chain has assets on it")
        pubkeys = [n.validateaddress(n.getnewaddress())["pubkey"] for n in (n0, n1)]
        multi = n2.createmultisig(1, pubkeys)
        script = n0.decodepsbt(n0.createpsbt([], {multi["address"]: {"transfer": {"GOLD": 1}}}))["tx"]["vout"][0]["scriptPubKey"]
        if script["type"] != "transfer_asset":
            self.log.info("not on this chain")
            return
        n1.addmultisigaddress(1, pubkeys)
        n2.importaddress(multi["redeemScript"], "", False, True)
        n0.transfer("GOLD", 50, multi["address"])
        self.mine()
        assert_equal(self.watched("GOLD")["GOLD"], held["GOLD"] + 50)
        n2.lockunspent(False, [{"txid": o["txid"], "vout": o["vout"]} for o in n2.listmyassets("GOLD", True, 10, 0, 0, True)["GOLD"]["outpoints"] if o["amount"] != 50])
        funded = n2.walletcreatefundedpsbt([], [{dest: {"transfer": {"GOLD": 50}}}], 0, {"includeWatching": True})
        done = n1.walletprocesspsbt(n2.walletprocesspsbt(funded["psbt"])["psbt"])
        assert_equal(done["complete"], True)
        n0.sendrawtransaction(n0.finalizepsbt(done["psbt"])["hex"])
        self.mine()
        assert_equal(self.watched("GOLD").get("GOLD", 0), 0)


if __name__ == "__main__":
    WatchOnlyAssetsTest().main()
