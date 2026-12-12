#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Open-lottery activation, halving, burn, rollover, seat cap, and reorg."""

from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error

COIN = 100000000
XHB1 = "58484231"
XHB2 = "58484232"


def xferons(amount):
    return int(Decimal(str(amount)) * Decimal(COIN))


def subsidy_at(height):
    return (5000 * COIN) >> (height // 150)


def winner_count_at(height):
    return 1 + height // 150


class OpenLotteryTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def coinbase_value(self, blockhash):
        block = self.nodes[0].getblock(blockhash, 2)
        total = 0
        script = ""
        for tx in block["tx"]:
            if "coinbase" not in tx["vin"][0]:
                continue
            for vout in tx["vout"]:
                if vout["scriptPubKey"]["type"] == "nulldata":
                    script += vout["scriptPubKey"]["hex"]
                    continue
                total += xferons(vout["value"])
            return total, script, block["height"]
        raise AssertionError("no coinbase")

    def magic_of(self, blockhash):
        _total, script, _height = self.coinbase_value(blockhash)
        return script

    def run_test(self):
        node = self.nodes[0]
        info = node.getlotteryinfo()
        assert_equal(info["activation_height"], 120)
        assert_equal(info["open_lottery"], False)
        assert_raises_rpc_error(-8, "heartbeat rejected", node.mocklotteryseat, "una", node.getnewaddress(), False)

        node.generate(119)
        pre = node.getblockhash(119)
        assert XHB1 in self.magic_of(pre)
        assert XHB2 not in self.magic_of(pre)
        assert_equal(self.coinbase_value(pre)[0], subsidy_at(119))

        fork_a = node.generate(2)
        assert_equal(node.getblockcount(), 121)
        assert XHB2 in self.magic_of(fork_a[0])
        assert XHB1 not in self.magic_of(fork_a[0])
        assert_equal(node.getlotteryblock(fork_a[0])["pot"], 0)
        assert_equal(node.getlotteryblock(fork_a[0])["open_lottery"], True)

        node.invalidateblock(fork_a[0])
        assert_equal(node.getblockcount(), 119)
        assert_equal(node.getblock(fork_a[0])["confirmations"], -1)
        fork_b = node.generate(3)
        assert_equal(node.getblockcount(), 122)
        assert_equal(node.getblockhash(120), fork_b[0])
        assert fork_b[0] != fork_a[0]
        assert XHB1 in self.magic_of(node.getblockhash(119))
        assert_equal(node.getlotteryblock(fork_b[0])["pot"], 0)
        assert_equal(node.getlotteryblock(node.getblockhash(119))["open_lottery"], False)

        addresses = {
            "verb": node.getnewaddress(),
            "verc": node.getnewaddress(),
            "una": node.getnewaddress(),
            "unb": node.getnewaddress(),
        }
        node.mocklotteryseat("verb", addresses["verb"], True)
        node.mocklotteryseat("verc", addresses["verc"], True)
        node.mocklotteryseat("una", addresses["una"], False)
        node.mocklotteryseat("unb", addresses["unb"], False)
        capped = node.generate(1)[0]
        state = node.getlotteryblock(capped)
        verified = [s for s in state["seats"] if s["verified"]]
        unverified = [s for s in state["seats"] if not s["verified"]]
        assert_equal(len(verified), 3)
        assert_equal(len(unverified), 1)
        assert_equal(len(state["line"]), 1)
        assert unverified[0]["seated_at"] == state["height"] or unverified[0]["seated_at"] > 0
        seated_at = unverified[0]["seated_at"]
        seated_id = unverified[0]["id"]
        waiting_id = state["line"][0]["id"]
        assert_equal(node.getlotteryinfo()["winner_count"], winner_count_at(node.getblockcount() + 1))
        assert_equal(node.getlotteryinfo()["subsidy"], subsidy_at(node.getblockcount() + 1))

        rolled = False
        paid_back = False
        for _ in range(25):
            if node.getblockcount() >= 149:
                break
            pot_before = node.getlotteryinfo()["tip_pot"]
            block = node.generate(1)[0]
            height = node.getblock(block)["height"]
            paid = self.coinbase_value(block)[0]
            pot_after = node.getlotteryblock(block)["pot"]
            prize = subsidy_at(height)
            if pot_after == pot_before + prize // 10 and paid == prize // 4:
                burned = prize - prize // 4 - prize // 10
                assert_equal(paid + burned + pot_after, prize + pot_before)
                rolled = True
                carry = pot_after
                for _j in range(20):
                    if node.getblockcount() >= 149:
                        break
                    nxt = node.generate(1)[0]
                    h2 = node.getblock(nxt)["height"]
                    paid2 = self.coinbase_value(nxt)[0]
                    pot2 = node.getlotteryblock(nxt)["pot"]
                    prize2 = subsidy_at(h2)
                    if pot2 == 0 and paid2 == prize2 + carry:
                        paid_back = True
                        break
                    if pot2 > carry:
                        carry = pot2
                break
        assert rolled
        assert paid_back

        while node.getblockcount() < seated_at + 60:
            nxt = node.getblockcount() + 1
            if nxt in (150, 300):
                assert_equal(node.getlotteryinfo()["subsidy"], subsidy_at(nxt))
                assert_equal(node.getlotteryinfo()["winner_count"], winner_count_at(nxt))
                assert_equal(node.getlotteryinfo()["halving_interval"], 150)
            node.generate(1)
        replaced = node.getlotteryblock(node.getbestblockhash())
        unverified = [s for s in replaced["seats"] if not s["verified"]]
        assert_equal(len(unverified), 1)
        assert_equal(unverified[0]["id"], waiting_id)
        assert seated_id not in [s["id"] for s in replaced["seats"]]
        assert_equal(replaced["line"][-1]["id"], seated_id)

        while node.getblockcount() < 299:
            nxt = node.getblockcount() + 1
            if nxt == 300:
                assert_equal(node.getlotteryinfo()["subsidy"], subsidy_at(300))
                assert_equal(node.getlotteryinfo()["winner_count"], winner_count_at(300))
            node.generate(1)
        assert_equal(subsidy_at(150), 2500 * COIN)
        assert_equal(subsidy_at(300), (5000 * COIN) >> 2)
        assert_equal(winner_count_at(300), 3)
        assert_equal(winner_count_at(149), 1)


if __name__ == "__main__":
    OpenLotteryTest().main()
