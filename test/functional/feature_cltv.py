#!/usr/bin/env python3
# Copyright (c) 2015-2016 The Bitcoin Core developers
# Copyright (c) 2017-2020 The Raven Core developers
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
Test BIP65 (CHECKLOCKTIMEVERIFY).

Bitcoin activated it at a height. Here it is active from the genesis block (nBIP65Enabled in chainparams.cpp), and
the lowest block version is that of the assets. X Coin: blocks go in by submitblock (one node that does not listen),
and each pays the lottery draw (blocktools.add_lottery_coinbase).
"""

from io import BytesIO
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, hex_str_to_bytes
from test_framework.mininode import to_hex, CTransaction
from test_framework.blocktools import create_coinbase, create_block, add_lottery_coinbase, BLOCK_VERSION
from test_framework.script import CScript, OP_1NEGATE, OP_CHECKLOCKTIMEVERIFY, OP_DROP, CScriptNum

# Assets are active after this height on regtest (three periods of 144 blocks)
ASSETS_HEIGHT = 432


def cltv_invalidate(tx):
    """Prepend -1 CLTV DROP to the scriptSig of vin 0: fails CLTV"""
    tx.vin[0].scriptSig = CScript([OP_1NEGATE, OP_CHECKLOCKTIMEVERIFY, OP_DROP] + list(CScript(tx.vin[0].scriptSig)))


def cltv_validate(node, tx, height):
    """Prepend <height> CLTV DROP to the scriptSig of vin 0 and set the locktime to height: passes CLTV"""
    tx.vin[0].nSequence = 0
    tx.nLockTime = height
    # Need to re-sign, since nSequence and nLockTime changed
    signed_result = node.signrawtransaction(to_hex(tx))
    new_tx = CTransaction()
    new_tx.deserialize(BytesIO(hex_str_to_bytes(signed_result['hex'])))
    new_tx.vin[0].scriptSig = CScript([CScriptNum(height), OP_CHECKLOCKTIMEVERIFY, OP_DROP] +
                                      list(CScript(new_tx.vin[0].scriptSig)))
    return new_tx


def create_transaction(node, coinbase, to_address, amount):
    from_txid = node.getblock(coinbase)['tx'][0]
    inputs = [{"txid": from_txid, "vout": 0}]
    outputs = {to_address: amount}
    rawtx = node.createrawtransaction(inputs, outputs)
    signresult = node.signrawtransaction(rawtx)
    tx = CTransaction()
    tx.deserialize(BytesIO(hex_str_to_bytes(signresult['hex'])))
    return tx


class BIP65Test(RavenTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.extra_args = [['-promiscuousmempoolflags=1']]
        self.setup_clean_chain = True

    def submit(self, block):
        """Pay the draw, send the block; the reject reason or None"""
        block.hashMerkleRoot = block.calc_merkle_root()
        add_lottery_coinbase(self.nodes[0], block)
        return self.nodes[0].submitblock(block.serialize(True).hex())

    def run_test(self):
        node = self.nodes[0]
        self.log.info("Mining %d blocks", ASSETS_HEIGHT)
        self.coinbase_blocks = node.generate(ASSETS_HEIGHT)
        self.nodeaddress = node.getnewaddress()

        self.log.info("Test that blocks must have at least the version of the assets")
        tip = int(node.getbestblockhash(), 16)
        block_time = node.getblockheader(node.getbestblockhash())['mediantime'] + 1
        block = create_block(tip, create_coinbase(ASSETS_HEIGHT + 1), block_time)
        block.nVersion = BLOCK_VERSION - 1
        assert_equal(self.submit(block), 'bad-version(0x2fffffff)')
        assert_equal(int(node.getbestblockhash(), 16), tip)

        self.log.info("Test that invalid-according-to-cltv transactions cannot appear in a block")
        block = create_block(tip, create_coinbase(ASSETS_HEIGHT + 1), block_time)
        spendtx = create_transaction(node, self.coinbase_blocks[1], self.nodeaddress, 1.0)
        cltv_invalidate(spendtx)
        spendtx.rehash()

        # The tx is valid except for CLTV: the mempool takes it (-promiscuousmempoolflags)
        node.sendrawtransaction(spendtx.serialize().hex(), True)
        assert spendtx.hash in node.getrawmempool()

        block.vtx.append(spendtx)
        # The scripts are checked in parallel: the block fails as a whole, the script check queue says why
        with node.assert_debug_log(expected_msgs=["ConnectBlock: CheckQueue failed"]):
            assert_equal(self.submit(block), 'block-validation-failed')
        assert_equal(int(node.getbestblockhash(), 16), tip)

        self.log.info("Test that a block with a valid-according-to-CLTV transaction is accepted")
        spendtx = cltv_validate(node, spendtx, ASSETS_HEIGHT)
        spendtx.rehash()
        block = create_block(tip, create_coinbase(ASSETS_HEIGHT + 1), block_time)
        block.vtx.append(spendtx)
        assert_equal(self.submit(block), None)
        assert_equal(node.getbestblockhash(), block.hash)


if __name__ == '__main__':
    BIP65Test().main()
