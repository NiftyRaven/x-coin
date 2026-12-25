#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Calls and stops while the node scans for message channels at start-up.

Without a channel database the node scans the chain for the wallet's assets before it subscribes to their channels.
RPC used to leave its warm-up before that scan, so a call in that window was answered as if no channel were
subscribed, and a stop in it made the node exit with 1. The scan is held open with -messagescandelay (regtest only):

- until it is done every call but stop answers -28 (warm-up) with the scan as status, and the first answer is complete;
- a stop call during it ends the node with exit code 0, and so does SIGTERM;
- a scan cut short runs again at the next start.
"""

import errno
import os
import shutil
import signal
import time

from test_framework.authproxy import JSONRPCException
from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, get_rpc_proxy, rpc_url

SCAN_STATUS = "Message Channels"


class MessagingInitTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-assetindex"]]

    def proxy(self):
        node = self.nodes[0]
        return get_rpc_proxy(rpc_url(node.datadir, node.index, node.rpchost), node.index, timeout=60)

    def call(self, method):
        """The answer of a call, or the JSON-RPC error, or None while RPC isn't up yet"""
        try:
            return getattr(self.proxy(), method)()
        except JSONRPCException as e:
            return e.error
        except IOError as e:
            if e.errno != errno.ECONNREFUSED:
                raise
        except ValueError as e:  # no cookie yet
            if "No RPC credentials" not in str(e):
                raise
        return None

    def restart_without_messages(self, delay_ms):
        self.stop_node(0)
        shutil.rmtree(os.path.join(self.nodes[0].datadir, "regtest", "messages"))
        self.nodes[0].start(["-assetindex", "-messagescandelay=%d" % delay_ms])

    def wait_for_scan(self):
        """Until the node says that it scans. No call may be answered before."""
        deadline = time.time() + 60
        while time.time() < deadline:
            assert self.nodes[0].process.poll() is None, "the node exited during start-up"
            answer = self.call("getblockcount")
            if isinstance(answer, dict) and answer.get("code") == -28:
                if SCAN_STATUS in answer["message"]:
                    return
            elif answer is not None:
                raise AssertionError("the node answered during start-up: %s" % answer)
            time.sleep(0.05)
        raise AssertionError("the node never reported the channel scan")

    def debug_log_has(self, text):
        with open(os.path.join(self.nodes[0].datadir, "regtest", "debug.log"), encoding="utf-8") as f:
            return text in f.read()

    def run_test(self):
        node = self.nodes[0]
        node.generate(432)
        # X Coin: a user's only root is the identity root of its signed-in X account (-xoauthmock on regtest).
        root = node.linkxaccount()["asset"]
        node.generate(1)
        node.issue(root + "~CHANNEL")
        node.generate(1)
        before = sorted(node.viewallmessagechannels())
        self.log.info("Subscribed while connecting blocks: %s" % before)
        assert root + "!" in before
        assert root + "~CHANNEL" in before

        self.log.info("While the scan runs, calls get the warm-up error; the first answer has every channel")
        self.restart_without_messages(4000)
        self.wait_for_scan()
        warmups = 0
        deadline = time.time() + 60
        while True:
            assert time.time() < deadline, "the scan didn't end"
            answer = self.call("viewallmessagechannels")
            if isinstance(answer, dict):
                assert_equal(answer["code"], -28)
                warmups += 1
                time.sleep(0.05)
                continue
            assert_equal(sorted(answer), before)
            break
        assert warmups > 0
        node.wait_for_rpc_connection()
        assert_equal(sorted(node.viewallmessagechannels()), before)

        self.log.info("A stop call during the scan ends the node with exit code 0")
        self.restart_without_messages(120000)
        self.wait_for_scan()
        started = time.time()
        try:
            self.proxy().stop()
        except Exception as e:  # the reply may be lost while the node goes down
            self.log.info("stop: %r" % e)
        node.wait_until_stopped()  # asserts exit code 0
        assert time.time() - started < 60, "the scan wasn't interrupted"
        assert self.debug_log_has("Stopped during initialisation")

        self.log.info("The scan that was cut short runs again")
        self.start_node(0)
        assert_equal(sorted(node.viewallmessagechannels()), before)

        self.log.info("SIGTERM during the scan ends the node with exit code 0")
        self.restart_without_messages(120000)
        self.wait_for_scan()
        node.process.send_signal(signal.SIGTERM)
        node.wait_until_stopped()

        self.start_node(0)
        assert_equal(sorted(node.viewallmessagechannels()), before)


if __name__ == '__main__':
    MessagingInitTest().main()
