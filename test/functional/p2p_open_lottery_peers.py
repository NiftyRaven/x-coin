#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Peer version handling and repeated valid-block rejects after open-lottery activation."""

from test_framework.mininode import (
    CInv,
    MsgGetdata,
    MsgReject,
    MsgVersion,
    NetworkThread,
    NodeConn,
    NodeConnCB,
    mininode_lock,
)
from test_framework.messages import MY_VERSION
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, p2p_port, wait_until

MSG_BLOCK = 2
OLD_PROTO_VERSION = 70028


class TestNode(NodeConnCB):
    def wait_for_block_count(self, count, timeout=30):
        wait_until(lambda: self.message_count["block"] >= count,
                   timeout=timeout, lock=mininode_lock, err_msg="wait for block")


class OpenLotteryPeerTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def ensure_network_thread(self):
        if not getattr(self, "network_thread", None) or not self.network_thread.is_alive():
            self.network_thread = NetworkThread()
            self.network_thread.start()

    def connect_peer(self, n_version, subver, start_height):
        peer = TestNode()
        conn = NodeConn('127.0.0.1', p2p_port(0), self.nodes[0], peer, send_version=False)
        peer.add_connection(conn)
        self.ensure_network_thread()
        wait_until(lambda: peer.connected, timeout=10, err_msg="connect")
        version = MsgVersion()
        version.nVersion = n_version
        version.strSubVer = subver
        version.nStartingHeight = start_height
        version.addrTo.ip = "127.0.0.1"
        version.addrTo.port = p2p_port(0)
        conn.send_message(version)
        return peer

    def request_block(self, peer, blockhash):
        peer.send_message(MsgGetdata([CInv(MSG_BLOCK, int(blockhash, 16))]))

    def reject_block(self, peer, blockhash):
        reject = MsgReject()
        reject.message = b"block"
        reject.code = 16
        reject.reason = b"rejected"
        reject.data = int(blockhash, 16)
        peer.send_message(reject)

    def run_test(self):
        node = self.nodes[0]

        self.log.info("Outdated peers may connect before open-lottery activation")
        node.generate(110)
        assert_equal(node.getblockcount(), 110)
        old_peer = self.connect_peer(OLD_PROTO_VERSION, b"/XCoin:1.0.33/", 0)
        old_peer.wait_for_verack()
        old_peer.sync_with_ping()
        assert old_peer.connected

        self.log.info("Outdated peers are dropped after activation")
        node.generate(11)
        assert_equal(node.getblockcount(), 121)
        old_peer.wait_for_disconnect()
        assert_equal(len(node.getpeerinfo()), 0)

        old_peer = self.connect_peer(OLD_PROTO_VERSION, b"/XCoin:1.0.33/", 0)
        old_peer.wait_for_disconnect()
        assert_equal(len(node.getpeerinfo()), 0)

        self.log.info("A 1.0.34 peer that is far behind can still sync")
        behind = self.connect_peer(OLD_PROTO_VERSION, b"/XCoin:1.0.34/", 0)
        behind.wait_for_verack()
        for height in (1, 2, 3, 60, 120, 121):
            blockhash = node.getblockhash(height)
            before = behind.message_count["block"]
            self.request_block(behind, blockhash)
            behind.wait_for_block_count(before + 1)
        behind.sync_with_ping()
        assert behind.connected
        node.disconnectnode(nodeid=node.getpeerinfo()[0]['id'])
        behind.wait_for_disconnect()

        self.log.info("An up-to-date peer that is far behind can still sync")
        current = self.connect_peer(MY_VERSION, b"/XCoin:1.0.36/", 0)
        current.wait_for_verack()
        for height in (1, 50, 121):
            blockhash = node.getblockhash(height)
            before = current.message_count["block"]
            self.request_block(current, blockhash)
            current.wait_for_block_count(before + 1)
        current.sync_with_ping()
        assert current.connected

        self.log.info("A peer that keeps rejecting valid blocks is disconnected")
        tip = node.getbestblockhash()
        before = current.message_count["block"]
        self.request_block(current, tip)
        current.wait_for_block_count(before + 1)
        current.sync_with_ping()
        assert current.connected

        self.reject_block(current, tip)
        current.sync_with_ping()
        assert current.connected

        self.request_block(current, tip)
        current.sync_with_ping()
        # First reject plus one re-request is still below the disconnect threshold.
        if current.connected:
            self.reject_block(current, tip)
            self.request_block(current, tip)
        current.wait_for_disconnect()
        assert_equal(len(node.getpeerinfo()), 0)


if __name__ == '__main__':
    OpenLotteryPeerTest().main()
