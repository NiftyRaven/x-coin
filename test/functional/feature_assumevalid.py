#!/usr/bin/env python3
# Copyright (c) 2014-2016 The Bitcoin Core developers
# Copyright (c) 2017-2021 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
Test logic for skipping signature validation on old blocks.

Test logic for skipping signature validation on blocks which we've assumed
valid (https://github.com/bitcoin/bitcoin/pull/9484)

We build a chain that includes and invalid signature for one of the
transactions:

    0:        genesis block
    1:        block 1 with coinbase transaction output.
    2-101:    bury that block with 100 blocks so the coinbase transaction
              output can be spent
    102:      a block containing a transaction spending the coinbase
              transaction output. The transaction has an invalid signature.
    103-20302: bury the bad block with just over two weeks' worth of blocks
              (20200 blocks, the target spacing is one minute)

Start three nodes:

    - node0 has no -assumevalid parameter. Try to sync to block 20302. It will
      reject block 102 and only sync as far as block 101
    - node1 has -assumevalid set to the hash of block 102. Try to sync to
      block 20302. node1 will sync all the way to block 20302.
    - node2 has -assumevalid set to the hash of block 102. Try to sync to
      block 200. node2 will reject block 102 since it's assumed valid, but it
      isn't buried by at least two weeks' work.
"""

import time
from test_framework.blocktools import add_lottery_coinbase, build_lottery_chain, create_block, create_coinbase
from test_framework.key import ECKey
from test_framework.mininode import CBlockHeader, COutPoint, CTransaction, CTxIn, CTxOut, NetworkThread, NodeConn, NodeConnCB, MsgWitnessBlock, MsgHeaders
from test_framework.script import CScript, OP_TRUE
from test_framework.test_framework import RavenTestFramework
from test_framework.util import p2p_port, assert_equal


class BaseNode(NodeConnCB):
    def send_header_for_blocks(self, new_blocks):
        headers_message = MsgHeaders()
        headers_message.headers = [CBlockHeader(b) for b in new_blocks]
        self.send_message(headers_message)


class AssumeValidTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3

    def setup_network(self):
        self.add_nodes(3)
        # Start node0. We don't start the other nodes yet since
        # we need to pre-mine a block with an invalid transaction
        # signature so we can pass in the block hash as assumevalid.
        # The check of the whole block index for every block takes far too long with 20000 blocks
        self.start_node(0, extra_args=["-checkblockindex=0"])

    def send_blocks_until_disconnected(self, node):
        """Keep sending blocks to the node until we're disconnected."""
        for i in range(len(self.blocks)):
            if not node.connection:
                break
            try:
                node.send_message(MsgWitnessBlock(self.blocks[i]))
            except IOError as e:
                assert str(e) == 'Not connected, no pushbuf'
                break

    @staticmethod
    def assert_blockchain_height(node, height):
        """Wait until the blockchain is no longer advancing and verify it's reached the expected height."""
        last_height = node.getblock(node.getbestblockhash())['height']
        timeout = 10
        while True:
            time.sleep(0.25)
            current_height = node.getblock(node.getbestblockhash())['height']
            if current_height != last_height:
                last_height = current_height
                if timeout < 0:
                    assert False, "blockchain too short after timeout: %d" % current_height
                timeout = timeout - 0.25
                continue
            elif current_height > height:
                assert False, "blockchain too long: %d" % current_height
            elif current_height == height:
                break

    def run_test(self):

        # Connect to node0
        node0 = BaseNode()
        connections = [NodeConn('127.0.0.1', p2p_port(0), self.nodes[0], node0)]
        node0.add_connection(connections[0])

        NetworkThread().start()  # Start up network handling in another thread
        node0.wait_for_verack()

        # Build the blockchain
        self.tip = int(self.nodes[0].getbestblockhash(), 16)
        self.block_time = self.nodes[0].getblock(self.nodes[0].getbestblockhash())['time'] + 1

        self.blocks = []

        # Get a pubkey for the coinbase TXO
        coinbase_key = ECKey()
        coinbase_key.generate()
        coinbase_pubkey = coinbase_key.get_pubkey().get_bytes()

        # Create the first block with a coinbase output to our key
        height = 1
        block = create_block(self.tip, create_coinbase(height, coinbase_pubkey), self.block_time)
        add_lottery_coinbase(self.nodes[0], block)
        self.blocks.append(block)
        self.block_time += 1
        # Save the coinbase for later
        self.block1 = block
        self.tip = block.x16r
        height += 1

        # Bury the block 100 deep so the coinbase output is spendable
        # (X Coin: every block pays the lottery draw; the node prices each coinbase from the last few blocks)
        self.blocks.extend(build_lottery_chain(self.nodes[0], 100, self.tip, height, self.block_time,
                                               parents=self.blocks, parent_height=1))
        self.tip = self.blocks[-1].x16r
        self.block_time += 100
        height += 100

        # Create a transaction spending the coinbase output with an invalid (null) signature
        tx = CTransaction()
        tx.vin.append(CTxIn(COutPoint(self.block1.vtx[0].x16r, 0), script_sig=b""))
        tx.vout.append(CTxOut(self.block1.vtx[0].vout[0].nValue - 100000, CScript([OP_TRUE])))
        tx.calc_x16r()

        block102 = create_block(self.tip, create_coinbase(height), self.block_time)
        self.block_time += 1
        block102.vtx.extend([tx])
        # All 101 blocks before it go along: the node prices the fee from block 1's coinbase
        add_lottery_coinbase(self.nodes[0], block102, self.blocks)
        self.blocks.append(block102)
        self.tip = block102.x16r
        self.block_time += 1
        height += 1

        # Bury the assumed valid block 20200 deep
        self.blocks.extend(build_lottery_chain(self.nodes[0], 20200, self.tip, height, self.block_time,
                                               parents=self.blocks, parent_height=1))
        self.tip = self.blocks[-1].x16r
        self.block_time += 20200
        height += 20200

        # Start node1 and node2 with assumevalid so they accept a block with a bad signature.
        self.start_node(1, extra_args=["-checkblockindex=0", "-assumevalid=" + hex(block102.x16r)])
        node1 = BaseNode()  # connects to node1
        connections.append(NodeConn('127.0.0.1', p2p_port(1), self.nodes[1], node1))
        node1.add_connection(connections[1])
        node1.wait_for_verack()

        self.start_node(2, extra_args=["-checkblockindex=0", "-assumevalid=" + hex(block102.x16r)])
        node2 = BaseNode()  # connects to node2
        connections.append(NodeConn('127.0.0.1', p2p_port(2), self.nodes[2], node2))
        node2.add_connection(connections[2])
        node2.wait_for_verack()

        # send header lists to all three nodes
        node0.send_header_for_blocks(self.blocks[0:2000])
        for i in range(2000, len(self.blocks), 2000):
            node0.send_header_for_blocks(self.blocks[i:i + 2000])
        for i in range(0, len(self.blocks), 2000):
            node1.send_header_for_blocks(self.blocks[i:i + 2000])
        node2.send_header_for_blocks(self.blocks[0:200])

        # Send blocks to node0. Block 102 will be rejected.
        self.send_blocks_until_disconnected(node0)
        self.assert_blockchain_height(self.nodes[0], 101)

        # Send all blocks to node1. All blocks will be accepted.
        for i in range(20302):
            node1.send_message(MsgWitnessBlock(self.blocks[i]))
            # Syncing the blocks can take a while on slow systems. Give it plenty of time to sync.
            if i % 1000 == 999:
                node1.sync_with_ping(600)
        node1.sync_with_ping(600)
        assert_equal(self.nodes[1].getblock(self.nodes[1].getbestblockhash())['height'], 20302)

        # Send blocks to node2. Block 102 will be rejected.
        self.send_blocks_until_disconnected(node2)
        self.assert_blockchain_height(self.nodes[2], 101)


if __name__ == '__main__':
    AssumeValidTest().main()
