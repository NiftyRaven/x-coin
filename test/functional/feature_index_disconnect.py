#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Disconnecting a block undoes its rows in the spent and address indexes.

1. Spent index, with an asset transfer: the transaction comes back to the
   mempool, so getspentinfo reports height -1 for each input (the asset coin
   and the coin paying the fee). Once it has left the mempool, no chain row
   may be left behind; reconnecting the block writes the rows again.
2. Address index, with a P2PK spend (a mined coinbase): the spent output is
   unspent again in getaddressutxos and the spending delta is gone from
   getaddressdeltas.

Based on Tylerlhess's Ravencoin@a41f5a0b1 (feature_spentindex_reorg.py) and
the DisconnectBlock part of Ravencoin@49f4f1527.
"""

from io import BytesIO

from test_framework.mininode import CTransaction, CTxOut
from test_framework.script import CScript, OP_CHECKSIG
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, bytes_to_hex_str, hex_str_to_bytes


class IndexDisconnectTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.node_args = ["-fallbackfee=0.0001", "-addressindex", "-spentindex", "-assetindex", "-txindex"]
        self.extra_args = [self.node_args]

    def spent_inputs(self, txid):
        raw = self.nodes[0].getrawtransaction(txid, True)
        return [(vin["txid"], vin["vout"]) for vin in raw["vin"]]

    def assert_spent_at(self, inputs, txid, height):
        for prev_txid, vout in inputs:
            info = self.nodes[0].getspentinfo({"txid": prev_txid, "index": vout})
            assert_equal(info["txid"], txid)
            assert_equal(info["height"], height)

    def run_test(self):
        node = self.nodes[0]
        # X Coin: assets are active from genesis. Stay below the regtest open-lottery height (120): above it this
        # node brings an invalidated block back on restart, which would hide what the restart below checks.
        node.generate(110)
        self.test_spent_index_asset_transfer()
        self.test_address_index_p2pk()

    def test_spent_index_asset_transfer(self):
        self.log.info("Spent index rows of an asset transfer are erased on disconnect")
        node = self.nodes[0]
        # X Coin: users can't issue roots; use a sub-asset of the node's identity root (-xoauthmock on regtest)
        root = node.linkxaccount()["asset"]
        node.generate(1)
        asset = root + "/RIPKEY"
        node.issue(asset, 1000)
        node.generate(1)

        txid = node.transfer(asset, 7, node.getnewaddress())[0]
        block = node.generate(1)[0]
        height = node.getblockcount()
        inputs = self.spent_inputs(txid)
        assert len(inputs) >= 2, inputs  # the asset coin and a coin for the fee
        self.assert_spent_at(inputs, txid, height)

        # Disconnect: the spend is back in the mempool, reported at height -1
        node.invalidateblock(block)
        assert txid in node.getrawmempool()
        self.assert_spent_at(inputs, txid, -1)

        # Empty the mempool (restart without it, and without the wallet resending it): no chain row may remain
        self.restart_node(0, self.node_args + ["-persistmempool=0", "-walletbroadcast=0"])
        assert_equal(node.getrawmempool(), [])
        for prev_txid, vout in inputs:
            assert_raises_rpc_error(-5, "Unable to get spent info",
                                    node.getspentinfo, {"txid": prev_txid, "index": vout})

        # Back on the old branch the rows return at the block's height
        node.reconsiderblock(block)
        assert_equal(node.getblockcount(), height)
        self.assert_spent_at(inputs, txid, height)
        self.restart_node(0, self.node_args)

    def test_address_index_p2pk(self):
        self.log.info("Address index rows of a P2PK spend are undone on disconnect")
        node = self.nodes[0]
        address = node.getnewaddress()
        pubkey = hex_str_to_bytes(node.validateaddress(address)["pubkey"])
        tx = CTransaction()
        tx.vout.append(CTxOut(5 * 10**8, CScript([pubkey, OP_CHECKSIG])))
        funded = node.fundrawtransaction(bytes_to_hex_str(tx.serialize()))["hex"]
        fund_txid = node.sendrawtransaction(node.signrawtransaction(funded)["hex"])
        node.generate(1)
        decoded = CTransaction()
        decoded.deserialize(BytesIO(hex_str_to_bytes(node.getrawtransaction(fund_txid))))
        vout = next(n for n, out in enumerate(decoded.vout) if out.scriptPubKey == CScript([pubkey, OP_CHECKSIG]))
        coin = {"txid": fund_txid, "vout": vout, "amount": 5}
        outpoint = (fund_txid, vout)

        def utxos():
            return {(u["txid"], u["outputIndex"]): u["satoshis"] for u in node.getaddressutxos({"addresses": [address]})}

        def spend_deltas(txid):
            return [d for d in node.getaddressdeltas({"addresses": [address]}) if d["txid"] == txid]

        before = utxos()
        assert outpoint in before

        raw = node.createrawtransaction([{"txid": coin["txid"], "vout": coin["vout"]}],
                                        {node.getnewaddress(): coin["amount"] - 1})
        txid = node.sendrawtransaction(node.signrawtransaction(raw)["hex"])
        block = node.generate(1)[0]
        assert outpoint not in utxos()
        assert_equal([d["satoshis"] for d in spend_deltas(txid)], [-before[outpoint]])

        node.invalidateblock(block)
        assert_equal(utxos(), before)
        assert_equal(spend_deltas(txid), [])

        node.reconsiderblock(block)
        assert outpoint not in utxos()
        assert_equal([d["satoshis"] for d in spend_deltas(txid)], [-before[outpoint]])


if __name__ == "__main__":
    IndexDisconnectTest().main()
