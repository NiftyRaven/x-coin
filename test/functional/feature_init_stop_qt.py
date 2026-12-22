#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""xcoin-qt exits with 0 when it is asked to stop during start-up.

The node is held in its start-up by the scan for message channels (-messagescandelay, regtest only, on a new message
database). xcoin-qt is stopped there by a stop call and by SIGTERM; both times it must exit with 0, like xcoind.

Runs the GUI with the offscreen platform (or the one QT_QPA_PLATFORM names). Skipped when xcoin-qt wasn't built.
"""

import errno
import os
import shutil
import signal
import subprocess
import time

from test_framework.authproxy import JSONRPCException
from test_framework.test_framework import RavenTestFramework, SkipTest
from test_framework.util import assert_equal, get_rpc_proxy, rpc_url, wait_until

GUI = "xcoin-qt"


class InitStopQtTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-assetindex"]]

    def proxy(self):
        node = self.nodes[0]
        return get_rpc_proxy(rpc_url(node.datadir, node.index, node.rpchost), node.index, timeout=60)

    def wait_for_scan(self, process):
        """Until the node answers -28 with the scan as status"""
        deadline = time.time() + 120
        while time.time() < deadline:
            assert process.poll() is None, "%s exited with %s during start-up" % (GUI, process.returncode)
            try:
                self.proxy().getblockcount()
                raise AssertionError("the node answered during start-up")
            except JSONRPCException as e:
                if e.error["code"] == -28 and "Message Channels" in e.error["message"]:
                    return
                assert_equal(e.error["code"], -28)
            except IOError as e:
                if e.errno != errno.ECONNREFUSED:
                    raise
            except ValueError as e:  # no cookie yet
                if "No RPC credentials" not in str(e):
                    raise
            time.sleep(0.1)
        raise AssertionError("the scan never started")

    def start_gui_in_scan(self):
        node = self.nodes[0]
        shutil.rmtree(os.path.join(node.datadir, "regtest", "messages"))
        cookie = os.path.join(node.datadir, "regtest", ".cookie")
        if os.path.isfile(cookie):
            os.remove(cookie)
        env = dict(os.environ)
        env.setdefault("QT_QPA_PLATFORM", "offscreen")  # the static depends Qt has only xcb (run it under Xvfb)
        args = [self.gui] + node.args[1:] + ["-assetindex", "-messagescandelay=300000"]
        process = subprocess.Popen(args, env=env, stdout=open(os.devnull, "w"), stderr=node.stderr)
        self.wait_for_scan(process)
        return process

    def wait_exit(self, process):
        wait_until(lambda: process.poll() is not None, timeout=120, err_msg="%s didn't exit" % GUI)
        return process.returncode

    def run_test(self):
        self.gui = shutil.which(GUI, path=os.path.join(self.options.srcdir, "qt"))
        if not self.gui:
            raise SkipTest("%s wasn't built" % GUI)
        node = self.nodes[0]
        node.generate(432)
        # X Coin: a user's only root is the identity root of its signed-in X account (-xoauthmock on regtest).
        root = node.linkxaccount()["asset"]
        node.generate(1)
        channels = sorted(node.viewallmessagechannels())
        assert root + "!" in channels
        self.stop_node(0)

        self.log.info("A stop call during the scan: %s exits with 0" % GUI)
        process = self.start_gui_in_scan()
        try:
            self.proxy().stop()
        except Exception as e:  # the reply may be lost while the node goes down
            self.log.info("stop: %r" % e)
        assert_equal(self.wait_exit(process), 0)

        self.log.info("SIGTERM during the scan: %s exits with 0" % GUI)
        process = self.start_gui_in_scan()
        process.send_signal(signal.SIGTERM)
        assert_equal(self.wait_exit(process), 0)

        self.log.info("The scan runs again at the next start")
        self.start_node(0)
        assert_equal(sorted(node.viewallmessagechannels()), channels)


if __name__ == '__main__':
    InitStopQtTest().main()
