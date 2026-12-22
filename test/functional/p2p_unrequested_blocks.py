#!/usr/bin/env python3
# Copyright (c) 2015-2016 The Bitcoin Core developers
# Copyright (c) 2017-2020 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""
Test processing of unrequested blocks.

Whitelisted peers get no special treatment here (since Bitcoin 0.16), so a
whitelisted and a non-whitelisted peer have to see the same behavior
(effectively two separate tests running in parallel).

Setup: three nodes, node0+node1+node2, not connected to each other.  Node0 does not
whitelist localhost, but node1 does. They will each be on their own chain for
this test.  Node2 will have nMinimumChainWork set to 0x10, so it won't process
low-work unrequested blocks.

We have one NodeConn connection to each, test_node, white_node, and min_work_node,
respectively.

The test:
1. Generate one block on each node, to leave IBD.

2. Mine a new block on each tip, and deliver to each node from node's peer.
   The tip should advance for node0 and node1, but node2 should skip processing
   due to nMinimumChainWork.

Node2 is unused in tests 3-7:

3. Mine a block that forks the previous block, and deliver to each node from
   corresponding peer.
   Neither should process this block (just accept the header), because it is
   unrequested and doesn't have more work than the tip.

4. Send another block that builds on the forking block.
   Both should process this block but be stuck on the shorter chain, because
   they're missing an intermediate block.

4b.Send 288 more blocks on the longer chain.
   Both should process all but the last block (too far ahead in height).

5. Send a duplicate of the block in #3 to Node0.
   Node0 should not process the block because it is unrequested, and stay on
   the shorter chain.

6. Send Node0 an inv for the height 3 block produced in #4 above.
   Node0 should figure out that Node0 has the missing height 2 block and send a
   getdata.

7. Send Node0 the missing block again.
   Node0 should process and the tip should advance.

8. Test Node2 is able to sync when connected to node0 (which should have sufficient
work on its chain).

"""

import time
from test_framework.mininode import NODE_NETWORK, NODE_WITNESS, NodeConn, NodeConnCB, NetworkThread, MsgWitnessBlock, mininode_lock, MsgInv, CInv
from test_framework.test_framework import RavenTestFramework
from test_framework.util import os, p2p_port, assert_equal, assert_raises_rpc_error, connect_nodes, sync_blocks
from test_framework.blocktools import LOTTERY_PARENT_WINDOW, add_lottery_coinbase, create_block, create_coinbase

class AcceptBlockTest(RavenTestFramework):
    def add_options(self, parser):
        parser.add_option("--testbinary", dest="testbinary",
                          default=os.getenv("XCOIND", "xcoind"),
                          help="xcoind binary to test")

    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.extra_args = [[], ["-whitelist=127.0.0.1"], ["-minimumchainwork=0x10"]]

    def setup_network(self):
        # Node0 will be used to test behavior of processing unrequested blocks
        # from peers which are not whitelisted, while Node1 will be used for
        # the whitelisted case.
        # Node2 will be used for non-whitelisted peers to test the interaction
        # with nMinimumChainWork.
        self.setup_nodes()

    def run_test(self):
        # Setup the p2p connections and start up the network thread.
        test_node = NodeConnCB()   # connects to node0 (not whitelisted)
        white_node = NodeConnCB()  # connects to node1 (whitelisted)
        min_work_node = NodeConnCB()  # connects to node2 (not whitelisted)

        connections = [NodeConn('127.0.0.1', p2p_port(0), self.nodes[0], test_node, services=NODE_NETWORK | NODE_WITNESS),
                       NodeConn('127.0.0.1', p2p_port(1), self.nodes[1], white_node, services=NODE_NETWORK | NODE_WITNESS),
                       NodeConn('127.0.0.1', p2p_port(2), self.nodes[2], min_work_node, services=NODE_NETWORK | NODE_WITNESS)]
        test_node.add_connection(connections[0])
        white_node.add_connection(connections[1])
        min_work_node.add_connection(connections[2])

        NetworkThread().start() # Start up network handling in another thread

        # Test logic begins here
        test_node.wait_for_verack()
        white_node.wait_for_verack()
        min_work_node.wait_for_verack()

        # 1. Have nodes mine a block (nodes1/2 leave IBD)
        [ n.generate(1) for n in self.nodes ]
        tips = [ int("0x" + n.getbestblockhash(), 0) for n in self.nodes ]

        # 2. Send one block that builds on each tip.
        # This should be accepted by nodes 1/2
        blocks_h2 = []  # the height 2 blocks on each node's chain
        block_time = int(time.time()) + 1
        for i in range(3):
            blocks_h2.append(create_block(tips[i], create_coinbase(2), block_time))
            add_lottery_coinbase(self.nodes[i], blocks_h2[i])
            block_time += 1
        test_node.send_message(MsgWitnessBlock(blocks_h2[0]))
        white_node.send_message(MsgWitnessBlock(blocks_h2[1]))
        min_work_node.send_message(MsgWitnessBlock(blocks_h2[2]))

        for x in [test_node, white_node, min_work_node]:
            x.sync_with_ping()
        assert_equal(self.nodes[0].getblockcount(), 2)
        assert_equal(self.nodes[1].getblockcount(), 2)
        assert_equal(self.nodes[2].getblockcount(), 1)
        self.log.info("First height 2 block accepted by node0/node1; correctly rejected by node2")

        # 3. Send another block that builds on the original tip.
        blocks_h2f = []  # Blocks at height 2 that fork off the main chain
        for i in range(2):
            blocks_h2f.append(create_block(tips[i], create_coinbase(2), blocks_h2[i].nTime+1))
            add_lottery_coinbase(self.nodes[i], blocks_h2f[i])
        test_node.send_message(MsgWitnessBlock(blocks_h2f[0]))
        white_node.send_message(MsgWitnessBlock(blocks_h2f[1]))

        for x in [test_node, white_node]:
            x.sync_with_ping()
        for x in self.nodes[0].getchaintips():
            if x['hash'] == blocks_h2f[0].hash:
                assert_equal(x['status'], "headers-only")

        for x in self.nodes[1].getchaintips():
            if x['hash'] == blocks_h2f[1].hash:
                assert_equal(x['status'], "headers-only")

        for i in range(2):
            assert_raises_rpc_error(-1, "Block not found on disk", self.nodes[i].getblock, blocks_h2f[i].hash)
        self.log.info("Second height 2 block not processed, whitelisted peer or not")

        # 4. Now send another block that builds on the forking chain.
        blocks_h3 = []
        for i in range(2):
            blocks_h3.append(create_block(blocks_h2f[i].x16r, create_coinbase(3), blocks_h2f[i].nTime+1))
            add_lottery_coinbase(self.nodes[i], blocks_h3[i], [blocks_h2f[i]])
        test_node.send_message(MsgWitnessBlock(blocks_h3[0]))
        white_node.send_message(MsgWitnessBlock(blocks_h3[1]))

        for x in [test_node, white_node]:
            x.sync_with_ping()
        # Since the earlier block was not processed by node0, the new block
        # can't be fully validated.
        for i in range(2):
            assert_equal([x['status'] for x in self.nodes[i].getchaintips() if x['hash'] == blocks_h3[i].hash], ["headers-only"])
            # But this block should be accepted since it has more work.
            self.nodes[i].getblock(blocks_h3[i].hash)
            assert_equal(self.nodes[i].getblockcount(), 2)
        self.log.info("Unrequested more-work block accepted, whitelisted peer or not")

        # 4b. Now mine 288 more blocks and deliver; all should be processed but
        # the last (height-too-high).
        tips = list(blocks_h3)
        for j, peer in enumerate([test_node, white_node]):
            all_blocks = []
            # X Coin: the node prices each coinbase from the last few blocks of the fork (its tip doesn't have them)
            chain = [blocks_h2f[j], blocks_h3[j]]
            for i in range(288):
                next_block = create_block(tips[j].x16r, create_coinbase(i + 4), tips[j].nTime+1)
                window = chain[-LOTTERY_PARENT_WINDOW:]
                add_lottery_coinbase(self.nodes[j], next_block, window, i + 4 - len(window))
                chain.append(next_block)
                peer.send_message(MsgWitnessBlock(next_block))
                all_blocks.append(next_block)
                tips[j] = next_block
            peer.sync_with_ping()

            # Blocks 1-287 should be accepted, block 288 should be ignored because it's too far ahead
            for x in all_blocks[:-1]:
                self.nodes[j].getblock(x.hash)
            assert_raises_rpc_error(-1, "Block not found on disk", self.nodes[j].getblock, all_blocks[-1].hash)
        self.log.info("Unrequested block far ahead of tip not accepted, whitelisted peer or not")

        # 5. Test handling of unrequested block on the node that didn't process
        # Should still not be processed (even though it has a child that has more
        # work).
        test_node.send_message(MsgWitnessBlock(blocks_h2f[0]))

        # Here, if the sleep is too short, the test could falsely succeed (if the
        # node hasn't processed the block by the time the sleep returns, and then
        # the node processes it and incorrectly advances the tip).
        # But this would be caught later on, when we verify that an inv triggers
        # a getdata request for this block.
        test_node.sync_with_ping()
        assert_equal(self.nodes[0].getblockcount(), 2)
        self.log.info("Unrequested block that would complete more-work chain was ignored")

        # 6. Try to get node to request the missing block.
        # Poke the node with an inv for block at height 3 and see if that
        # triggers a getdata on block 2 (it should if block 2 is missing).
        with mininode_lock:
            # Clear state so we can check the getdata request
            test_node.last_message.pop("getdata", None)
            test_node.send_message(MsgInv([CInv(2, blocks_h3[0].x16r)]))

        test_node.sync_with_ping()
        with mininode_lock:
            getdata = test_node.last_message["getdata"]

        # Check that the getdata includes the right block
        assert_equal(getdata.inv[0].hash, blocks_h2f[0].x16r)
        self.log.info("Inv at tip triggered getdata for unprocessed block")

        # 7. Send the missing block for the third time (now it is requested)
        test_node.send_message(MsgWitnessBlock(blocks_h2f[0]))

        test_node.sync_with_ping()
        assert_equal(self.nodes[0].getblockcount(), 290)
        self.log.info("Successfully reorged to longer chain from non-whitelisted peer")

        # 8. Connect node2 to node0 and ensure it is able to sync
        connect_nodes(self.nodes[0], 2)
        sync_blocks([self.nodes[0], self.nodes[2]])
        self.log.info("Successfully synced nodes 2 and 0")

        [ c.disconnect_node() for c in connections ]

if __name__ == '__main__':
    AcceptBlockTest().main()
