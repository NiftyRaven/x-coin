#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Blocks built by the tests pay the lottery draw (getlotterycoinbase, blocktools.add_lottery_coinbase).

- A chain built ahead of the node, across the open-lottery activation (height 120 on regtest), connects when it is
  sent block by block afterwards: the XHB1 blocks, the first open block and the open blocks after it.
- A transaction in a block built ahead spends an output of an earlier unconnected block; its fee goes to the
  winner.
- Wrong parents are refused; a block without the helper's coinbase is refused.
"""

from io import BytesIO

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error
from test_framework.mininode import COutPoint, CTransaction, CTxIn, CTxOut, COIN
from test_framework.blocktools import create_block, create_coinbase, add_lottery_coinbase, build_lottery_chain
from test_framework.script import CScript, OP_TRUE


class LotteryBlocksTest(RavenTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True

    def run_test(self):
        node = self.nodes[0]
        node.generate(110)

        self.log.info("Twenty blocks built ahead, across the open-lottery activation at 120")
        blocks = build_lottery_chain(node, 20)
        assert len(blocks[12].vtx[0].wit.vtxinwit[0].scriptWitness.stack) > 1  # height 121: seat list in the witness
        for block in blocks:
            assert_equal(node.submitblock(block.serialize(True).hex()), None)
        assert_equal(node.getbestblockhash(), blocks[-1].hash)
        assert_equal(node.getblockcount(), 130)

        self.log.info("A block built ahead spends an output of an unconnected block before it")
        utxo = [u for u in node.listunspent() if u["amount"] > 10][0]
        fund = self.signed(node, [{"txid": utxo["txid"], "vout": utxo["vout"]}],
                           {node.getnewaddress(): utxo["amount"] - 1})
        block_a = create_block(int(node.getbestblockhash(), 16), create_coinbase(131),
                               node.getblockheader(node.getbestblockhash())['time'] + 1)
        block_a.vtx.append(fund)
        add_lottery_coinbase(node, block_a)
        paid_a = sum(o.nValue for o in block_a.vtx[0].vout)

        # fund is in no block the node has and not in its mempool: sign with the output given
        prev = [{"txid": fund.hash, "vout": 0, "scriptPubKey": fund.vout[0].scriptPubKey.hex(),
                 "amount": utxo["amount"] - 1}]
        child_tx = self.signed(node, [{"txid": fund.hash, "vout": 0}], {node.getnewaddress(): utxo["amount"] - 3}, prev)
        block_b = create_block(block_a.x16r, create_coinbase(132), block_a.nTime + 1)
        block_b.vtx.append(child_tx)
        add_lottery_coinbase(node, block_b, [block_a])
        paid_b = sum(o.nValue for o in block_b.vtx[0].vout)
        # the same draws without the transactions: the difference is the fee
        empty_a = build_lottery_chain(node, 1)[0]
        empty_b = build_lottery_chain(node, 1, block_a.x16r, 132, block_a.nTime + 1, [block_a])[0]
        assert_equal(paid_a - sum(o.nValue for o in empty_a.vtx[0].vout), 1 * COIN)  # the fee of fund
        assert_equal(paid_b - sum(o.nValue for o in empty_b.vtx[0].vout), 2 * COIN)  # child's fee; its input is in block_a
        empty = build_lottery_chain(node, 1, block_b.x16r, 133, block_b.nTime + 1, [block_a, block_b])[0]
        for block in (block_a, block_b, empty):
            assert_equal(node.submitblock(block.serialize(True).hex()), None)
        assert_equal(node.getbestblockhash(), empty.hash)

        self.log.info("Wrong parents and a coinbase that does not pay the draw are refused")
        ahead = build_lottery_chain(node, 2)
        tip_height = node.getblockcount()
        # ahead[1] builds on ahead[0], which the node doesn't have: it needs its parents or its height
        assert_raises_rpc_error(-8, "must build on a block the node has stored, or give its height",
                                node.getlotterycoinbase, ahead[1].serialize().hex(), [ahead[1].serialize().hex()])
        assert_raises_rpc_error(-8, "must build on a block the node has stored, or give its height",
                                node.getlotterycoinbase, ahead[1].serialize().hex())
        assert_raises_rpc_error(-8, "Parent 1 does not build on the parent before it", node.getlotterycoinbase,
                                ahead[1].serialize().hex(), [ahead[0].serialize().hex(), ahead[0].serialize().hex()])
        assert_raises_rpc_error(-8, "The block must build on the last parent", node.getlotterycoinbase,
                                ahead[0].serialize().hex(), [ahead[0].serialize().hex()])
        assert_raises_rpc_error(-8, "height does not match", node.getlotterycoinbase,
                                ahead[0].serialize().hex(), [], tip_height + 2)
        assert_raises_rpc_error(-8, "height must be at least 1", node.getlotterycoinbase,
                                ahead[1].serialize().hex(), [], 0)
        # with its height, ahead[1] is priced like the chain the helper built it on
        with_height = node.getlotterycoinbase(ahead[1].serialize().hex(), [], tip_height + 2)
        with_parent = node.getlotterycoinbase(ahead[1].serialize().hex(), [ahead[0].serialize().hex()])
        assert_equal(with_height, with_parent)
        # a fork: a block on the tip's parent (stored, not the tip) is priced too
        tip_header = node.getblockheader(node.getbestblockhash())
        build_lottery_chain(node, 1, int(tip_header['previousblockhash'], 16), tip_height, tip_header['time'] + 2)
        # a parent may hold a transaction spending a coin the node doesn't have (a fork, an invalid test transaction):
        # the block on it is still priced, and the node stays up
        stray = build_lottery_chain(node, 1)[0]
        bad = CTransaction()
        bad.vin = [CTxIn(COutPoint(0x1234, 0))]
        bad.vout = [CTxOut(1 * COIN, CScript([OP_TRUE]))]
        bad.rehash()
        stray.vtx.append(bad)
        stray.hashMerkleRoot = stray.calc_merkle_root()
        stray.solve()
        on_stray = create_block(stray.x16r, create_coinbase(tip_height + 2), stray.nTime + 1)
        add_lottery_coinbase(node, on_stray, [stray])
        assert_equal(node.getblockcount(), tip_height)
        plain = create_block(int(node.getbestblockhash(), 16), create_coinbase(node.getblockcount() + 1),
                             node.getblockheader(node.getbestblockhash())['time'] + 1)
        plain.vtx[0].vout = [CTxOut(50 * COIN, CScript([OP_TRUE]))]
        plain.vtx[0].rehash()
        plain.hashMerkleRoot = plain.calc_merkle_root()
        plain.solve()
        assert node.submitblock(plain.serialize(True).hex()) is not None
        assert_equal(node.getblockcount(), 133)


    @staticmethod
    def signed(node, inputs, outputs, prevtxs=None):
        raw = node.createrawtransaction(inputs, outputs)
        hexed = node.signrawtransaction(raw, prevtxs)["hex"] if prevtxs else node.signrawtransaction(raw)["hex"]
        tx = CTransaction()
        tx.deserialize(BytesIO(bytes.fromhex(hexed)))
        tx.rehash()
        return tx


if __name__ == '__main__':
    LotteryBlocksTest().main()
