#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""registeractivenode before and after open-lottery activation.

Regtest activation is block 120. Before that, an unverified session is
refused. From that height, a session at least 30 days old with at least
10 followers is accepted and lands on the line. A session that is too
new, or has fewer than 10 followers, is refused. Age and followers come
from the mock users/me payload.
"""

import json
from datetime import datetime, timezone

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error

ACTIVATION = 120
NOT_VERIFIED = "not X Verified"
INELIGIBLE = "under 30 days"


def users_me(username, created_at, followers, user_id):
    stamp = datetime.fromtimestamp(created_at, timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    return json.dumps({
        "data": {
            "id": user_id,
            "username": username,
            "verified": False,
            "created_at": stamp,
            "public_metrics": {"followers_count": followers},
        }
    })


class OpenLotteryRegisterTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def run_test(self):
        node = self.nodes[0]
        now = int(datetime.now(timezone.utc).timestamp())
        old = now - 31 * 24 * 60 * 60
        fresh = now - 24 * 60 * 60

        assert_equal(node.getlotteryinfo()["open_lottery"], False)
        node.mockxsignin(users_me("elder", old, 10, "42"))
        assert_raises_rpc_error(-8, NOT_VERIFIED, node.registeractivenode)

        node.generate(ACTIVATION - 1)
        assert_equal(node.getblockcount(), ACTIVATION - 1)
        assert_equal(node.getlotteryinfo()["open_lottery"], True)

        node.mocklotteryseat("verb", node.getnewaddress(), True)
        joined = node.registeractivenode(node.getnewaddress())
        assert_equal(joined["xaccount"], "elder")
        block = node.generate(1)[0]
        assert_equal(node.getblockcount(), ACTIVATION)
        state = node.getlotteryblock(block)
        assert "elder" in [row["handle"] for row in state["line"]]
        assert "elder" not in [row["handle"] for row in state["seats"]]

        node.mockxsignin(users_me("fresh", fresh, 10, "43"))
        assert_raises_rpc_error(-8, INELIGIBLE, node.registeractivenode, node.getnewaddress())
        node.mockxsignin("ghost:unverified")
        assert_raises_rpc_error(-8, "sign in again", node.registeractivenode, node.getnewaddress())
        node.mockxsignin(users_me("quiet", old, 9, "44"))
        assert_raises_rpc_error(-8, INELIGIBLE, node.registeractivenode)


if __name__ == "__main__":
    OpenLotteryRegisterTest().main()
