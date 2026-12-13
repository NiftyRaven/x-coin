#!/usr/bin/env python3
# Copyright (c) 2026 The X Coin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Force an unverified seat to win after activation and check the split.

The draw seed is the previous block hash. Replacing the tip with a later
timestamp changes that hash without changing who the tip itself pays, so
the next winner can be selected on purpose. Regtest activation is 120 and
the halving interval is 150, so heights 120 and 121 each have one winner
and a 5,000 XFER subsidy.
"""

from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal

COIN = 100000000
ACTIVATION = 120


def xferons(amount):
    return int(Decimal(str(amount)) * Decimal(COIN))


def as_int(value):
    return int(value)


def subsidy_at(height):
    if height < 1:
        return 0
    return (5000 * COIN) >> (height // 150)


class OpenLotteryUnverifiedWinTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1

    def coinbase_paid(self, blockhash):
        block = self.nodes[0].getblock(blockhash, 2)
        total = 0
        outputs = []
        for tx in block["tx"]:
            if "coinbase" not in tx["vin"][0]:
                continue
            for vout in tx["vout"]:
                if vout["scriptPubKey"]["type"] == "nulldata":
                    continue
                paid = xferons(vout["value"])
                total += paid
                outputs.append((paid, vout["scriptPubKey"].get("addresses", [])))
            return total, outputs
        raise AssertionError("no coinbase")

    def refresh_seats(self, una, verb, verc):
        node = self.nodes[0]
        node.mocklotteryseat("verb", verb, True)
        node.mocklotteryseat("verc", verc, True)
        return node.mocklotteryseat("una", una, False)

    def mine(self):
        return self.nodes[0].generatetoaddress(1, self.miner)[0]

    def retip(self, clock):
        """Replace the tip so the next block's draw seed changes. The miner address stays fixed."""
        node = self.nodes[0]
        previous = node.getbestblockhash()
        node.invalidateblock(previous)
        for _ in range(5):
            clock += 1
            node.setmocktime(clock)
            if node.getblockcount() + 1 >= ACTIVATION:
                self.refresh_seats(self.una_addr, self.verb_addr, self.verc_addr)
            self.mine()
            if node.getbestblockhash() != previous:
                return clock
            node.invalidateblock(node.getbestblockhash())
        raise AssertionError("tip hash did not change")

    def unverified_win(self, blockhash, subsidy):
        paid, outputs = self.coinbase_paid(blockhash)
        if paid != subsidy // 4 or len(outputs) != 1:
            return False
        if self.una_addr not in outputs[0][1] or outputs[0][0] != subsidy // 4:
            return False
        return as_int(self.nodes[0].getlotteryblock(blockhash)["pot"]) == subsidy // 10

    def assert_supply(self):
        """Minted coins equal the subsidy schedule minus burns and any pot not yet paid."""
        node = self.nodes[0]
        height = node.getblockcount()
        minted = 0
        burned = 0
        pot = 0
        for h in range(1, height + 1):
            paid, _outputs = self.coinbase_paid(node.getblockhash(h))
            subsidy = subsidy_at(h)
            if h < ACTIVATION:
                assert_equal(paid, subsidy)
            else:
                pot_after = as_int(node.getlotteryblock(node.getblockhash(h))["pot"])
                if pot_after > pot:
                    quarter = subsidy // 4
                    tenth = subsidy // 10
                    left = subsidy - quarter - tenth
                    assert_equal(paid, quarter)
                    assert_equal(pot_after, pot + tenth)
                    assert_equal(left, (65 * subsidy) // 100)
                    assert_equal(paid + left + tenth, subsidy)
                    burned += left
                else:
                    assert_equal(pot_after, 0)
                    assert_equal(paid, subsidy + pot)
                pot = pot_after
            minted += paid
        scheduled = sum(subsidy_at(h) for h in range(1, height + 1))
        assert_equal(minted, scheduled - burned - pot)
        assert_equal(minted, xferons(node.gettxoutsetinfo()["total_amount"]))
        if height >= ACTIVATION:
            assert_equal(as_int(node.getlotteryinfo()["tip_pot"]), pot)
        return burned, pot

    def run_test(self):
        node = self.nodes[0]
        assert "mocklotteryseat" in node.help()

        node.generate(ACTIVATION - 1)
        assert_equal(node.getblockcount(), ACTIVATION - 1)
        self.assert_supply()

        self.miner = node.getnewaddress()
        self.una_addr = node.getnewaddress()
        self.verb_addr = node.getnewaddress()
        self.verc_addr = node.getnewaddress()
        una = self.refresh_seats(self.una_addr, self.verb_addr, self.verc_addr)
        sub120 = subsidy_at(ACTIVATION)
        clock = int(node.getblock(node.getbestblockhash())["time"])
        block120 = None
        for _ in range(80):
            if node.getblockcount() != ACTIVATION - 1:
                raise AssertionError("expected height %d, got %d" % (ACTIVATION - 1, node.getblockcount()))
            candidate = self.mine()
            if self.unverified_win(candidate, sub120):
                block120 = candidate
                break
            node.invalidateblock(candidate)
            clock = self.retip(clock)
            una = self.refresh_seats(self.una_addr, self.verb_addr, self.verc_addr)
        assert block120, "unverified seat was not the only winner"

        before = xferons(node.gettxoutsetinfo()["total_amount"])
        # before was taken after the win block. Recompute the delta from the parent supply.
        paid, outputs = self.coinbase_paid(block120)
        assert_equal(paid, sub120 // 4)
        assert_equal(len(outputs), 1)
        assert self.una_addr in outputs[0][1]
        assert_equal(outputs[0][0], sub120 // 4)
        carry = as_int(node.getlotteryblock(block120)["pot"])
        assert_equal(carry, sub120 // 10)
        parent_supply = before - paid
        assert_equal(before - parent_supply, sub120 // 4)
        _burned, pot = self.assert_supply()
        assert_equal(pot, carry)

        sub121 = subsidy_at(ACTIVATION + 1)
        verified = False
        for _ in range(80):
            info = node.getlotteryinfo()
            rewards = info["rewards"]
            if (info["winner_count"] == 1 and info["winners"]
                    and info["winners"][0] != una["id"]
                    and rewards and as_int(rewards[0]) == sub121 + carry):
                verified = True
                break
            node.invalidateblock(block120)
            clock += 1
            node.setmocktime(clock)
            self.refresh_seats(self.una_addr, self.verb_addr, self.verc_addr)
            block120 = self.mine()
            assert self.unverified_win(block120, sub120)
        assert verified, "verified seat did not win the carried pot"

        before = xferons(node.gettxoutsetinfo()["total_amount"])
        block121 = self.mine()
        paid, outputs = self.coinbase_paid(block121)
        assert_equal(paid, sub121 + carry)
        assert_equal(len(outputs), 1)
        assert self.una_addr not in outputs[0][1]
        assert_equal(as_int(node.getlotteryblock(block121)["pot"]), 0)
        assert_equal(xferons(node.gettxoutsetinfo()["total_amount"]) - before, sub121 + carry)
        burned, pot = self.assert_supply()
        assert_equal(pot, 0)
        assert_equal(burned, sub120 - (sub120 // 4) - (sub120 // 10))


if __name__ == "__main__":
    OpenLotteryUnverifiedWinTest().main()
