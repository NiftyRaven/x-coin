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

        tip_time = node.getblock(node.getbestblockhash())["time"]
        base = tip_time + 1
        node.setmocktime(base)
        held = node.getnewaddress()
        gone = node.getnewaddress()
        node.mocklotteryseat("held", held, True)
        node.mocklotteryseat("gone", gone, True)
        seated = node.generate(1)[0]
        names = [row["handle"] for row in node.getlotteryblock(seated)["seats"]]
        assert "held" in names
        assert "gone" in names

        node.setmocktime(base + 181)
        node.mocklotteryseat("held", held, True)
        still = node.generate(1)[0]
        names = [row["handle"] for row in node.getlotteryblock(still)["seats"]]
        assert "held" in names
        assert "gone" in names

        node.setmocktime(base + 601)
        dropped = None
        for _ in range(9):
            node.mocklotteryseat("held", held, True)
            dropped = node.generate(1)[0]
        names = [row["handle"] for row in node.getlotteryblock(dropped)["seats"]]
        assert "held" in names
        assert "gone" not in names
        line_names = [row["handle"] for row in node.getlotteryblock(dropped)["line"]]
        assert "gone" not in line_names

        node.mocklotteryseat("gone", gone, True)
        returned = node.generate(1)[0]
        back = {row["handle"]: row for row in node.getlotteryblock(returned)["seats"]}
        assert "gone" in back
        assert "source" not in back["gone"]
        live = {row["handle"]: row for row in node.getlotteryinfo()["tip_seats"]}
        assert live["gone"]["source"] == "desktop"

        phone = node.mockphoneheartbeat("phoebe", 99)
        phoned = node.generate(1)[0]
        seats = {row["handle"]: row for row in node.getlotteryblock(phoned)["seats"]}
        assert "phoebe" in seats
        assert "source" not in seats["phoebe"]
        assert_equal(seats["phoebe"]["id"], phone["id"])
        assert_equal(seats["phoebe"]["script"], phone["script"])
        live = {row["handle"]: row for row in node.getlotteryinfo()["tip_seats"]}
        assert live["phoebe"]["source"] == "phone"
        assert_raises_rpc_error(-8, "heartbeat rejected", node.relayphonehb,
                                 "phoebe", phone["address"], base + 601, "11" * 65, "22" * 83)


if __name__ == "__main__":
    OpenLotteryRegisterTest().main()
