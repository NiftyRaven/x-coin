#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Test getblockstats against values worked out from the blocks themselves."""

from decimal import Decimal

from test_framework.test_framework import RavenTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error

COIN = 100000000


def median(values):
    values = sorted(values)
    if not values:
        return 0
    middle = len(values) // 2
    return values[middle] if len(values) % 2 else (values[middle - 1] + values[middle]) // 2


def truncated_div(a, b):
    return a // b if b else 0


class GetBlockStatsTest(RavenTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-txindex"]]

    def expected(self, height):
        node = self.nodes[0]
        blockhash = node.getblockhash(height)
        block = node.getblock(blockhash, 2)

        def satoshis(amount):
            return int(Decimal(amount) * COIN)

        def coin_size(out):
            script = len(out["scriptPubKey"]["hex"]) // 2
            assert script < 253
            return 8 + 1 + script + 41

        def spendable(out):
            return out["scriptPubKey"]["type"] not in ("nulldata", "nullassetdata") and height > 0

        utxos = utxo_size = 0
        fees, rates, sizes, total_out, ins = [], [], [], 0, 0
        for i, tx in enumerate(block["tx"]):
            for out in tx["vout"]:
                if spendable(out):
                    utxos += 1
                    utxo_size += coin_size(out)
            if i == 0:
                continue
            spent = [node.getrawtransaction(vin["txid"], True)["vout"][vin["vout"]] for vin in tx["vin"]]
            utxos -= len(spent)
            utxo_size -= sum(coin_size(out) for out in spent)
            out_sum = sum(satoshis(out["value"]) for out in tx["vout"])
            fee = sum(satoshis(out["value"]) for out in spent) - out_sum
            ins += len(spent)
            total_out += out_sum
            fees.append(fee)
            sizes.append(tx["size"])
            rates.append((fee // tx["size"], tx["size"]))  # no segwit: weight is 4 * size

        percentiles, total, done = [], sum(sizes), 0
        for rate, size in sorted(rates):
            done += size
            while len(percentiles) < 5 and done >= total * [0.1, 0.25, 0.5, 0.75, 0.9][len(percentiles)]:
                percentiles.append(rate)
        if not rates:
            percentiles = [0] * 5
        count = len(fees)
        return {
            "avgfee": truncated_div(sum(fees), count),
            "avgfeerate": truncated_div(sum(fees), total),
            "avgtxsize": truncated_div(total, count),
            "blockhash": blockhash,
            "feerate_percentiles": percentiles,
            "height": height,
            "ins": ins,
            "maxfee": max(fees, default=0),
            "maxfeerate": max((r for r, _ in rates), default=0),
            "maxtxsize": max(sizes, default=0),
            "medianfee": median(fees),
            "mediantime": block["mediantime"],
            "mediantxsize": median(sizes),
            "minfee": min(fees, default=0),
            "minfeerate": min((r for r, _ in rates), default=0),
            "mintxsize": min(sizes, default=0),
            "outs": sum(len(tx["vout"]) for tx in block["tx"]),
            "subsidy": sum(satoshis(out["value"]) for out in block["tx"][0]["vout"]) - sum(fees),
            "swtotal_size": 0,
            "swtotal_weight": 0,
            "swtxs": 0,
            "time": block["time"],
            "total_out": total_out,
            "total_size": total,
            "total_weight": 4 * total,
            "totalfee": sum(fees),
            "txs": len(block["tx"]),
            "utxo_increase": utxos,
            "utxo_size_inc": utxo_size,
        }

    def run_test(self):
        node = self.nodes[0]
        node.generate(440)  # assets are active

        self.log.info("Blocks with different numbers of transactions, inputs and fees")
        heights = [0, 1, 200, 440]
        for amounts, fee in [([1], 0.02), ([5, 6000], 0.05), ([7000, 8, 9], 0.03)]:
            node.settxfee(fee)
            for amount in amounts:
                node.sendtoaddress(node.getnewaddress(), amount)
                node.settxfee(round(fee + 0.01, 2))
            node.generate(1)
            heights.append(node.getblockcount())

        self.log.info("Blocks with asset transactions")
        node.settxfee(0)
        node.issue("STATS", 100)
        node.generate(1)
        heights.append(node.getblockcount())
        node.transfer("STATS", 5, node.getnewaddress())
        node.issuequalifierasset("#STATS")
        node.generate(1)
        heights.append(node.getblockcount())
        tagged = node.getnewaddress()
        node.addtagtoaddress("#STATS", tagged)
        node.generate(1)
        heights.append(node.getblockcount())

        for height in heights:
            expected = self.expected(height)
            if height == 0:
                # the genesis block may pay out more than the subsidy
                expected["subsidy"] = node.getblockstats(0)["subsidy"]
            assert_equal(node.getblockstats(height), expected)
            assert_equal(node.getblockstats(expected["blockhash"]), expected)
            assert_equal(node.getblockstats(str(height)), expected)
        assert_equal(node.getblockstats(heights[-4])["txs"], 4)

        self.log.info("The change of the UTXO set adds up")
        before = node.gettxoutsetinfo()
        node.sendtoaddress(node.getnewaddress(), 3)
        node.generate(1)
        after = node.gettxoutsetinfo()
        assert_equal(node.getblockstats(node.getblockcount())["utxo_increase"], after["txouts"] - before["txouts"])

        self.log.info("Selected statistics and raven-cli")
        assert_equal(node.getblockstats(441, ["height", "txs"]), {"height": 441, "txs": 2})
        assert_equal(node.getblockstats(hash_or_height=441, stats=["txs"]), {"txs": 2})
        assert_equal(node.cli.getblockstats(441, '["txs"]'), {"txs": 2})
        assert_equal(node.cli.getblockstats(node.getblockhash(441), '["txs"]'), {"txs": 2})

        self.log.info("Errors")
        tip = node.getblockcount()
        assert_raises_rpc_error(-8, "Target block height %d after current tip %d" % (tip + 1, tip), node.getblockstats, tip + 1)
        assert_raises_rpc_error(-8, "Target block height -1 is negative", node.getblockstats, -1)
        assert_raises_rpc_error(-8, "must be hexadecimal string", node.getblockstats, "nonsense")
        assert_raises_rpc_error(-5, "Block not found", node.getblockstats, "00" * 32)
        assert_raises_rpc_error(-8, "Invalid selected statistic aaa", node.getblockstats, 1, ["height", "aaa"])
        stale = node.getbestblockhash()
        node.invalidateblock(stale)
        assert_raises_rpc_error(-8, "Block is not in chain regtest", node.getblockstats, stale)


if __name__ == '__main__':
    GetBlockStatsTest().main()
