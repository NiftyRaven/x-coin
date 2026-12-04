#!/usr/bin/env python3
# Copyright (c) 2026 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Writes src/test/data/payjoin_vectors.json: PayJoin (BIP 78) sender-check cases, URI and query cases.

Input: a JSON file with one real original and proposal from regtest (wallet_payjoin.py with PAYJOIN_VECTORS_OUT set):
  {"original": base64, "proposal": base64, "address": str, "payment_script": hex, "query": str}
Every other sender case is that proposal changed in one way, with the id of the check it must fail (the ids and their
order are in docs/proposals/payjoin.md). Standard library only.

  gen_payjoin_vectors.py dump.json > src/test/data/payjoin_vectors.json
"""

import base64
import copy
import json
import struct
import sys


def compact_size(n):
    if n < 253:
        return struct.pack("<B", n)
    if n < 0x10000:
        return b"\xfd" + struct.pack("<H", n)
    if n < 0x100000000:
        return b"\xfe" + struct.pack("<I", n)
    return b"\xff" + struct.pack("<Q", n)


class Reader:
    def __init__(self, data):
        self.data, self.pos = data, 0

    def read(self, n):
        assert self.pos + n <= len(self.data)
        self.pos += n
        return self.data[self.pos - n:self.pos]

    def size(self):
        n = self.read(1)[0]
        if n < 253:
            return n
        return int.from_bytes(self.read({253: 2, 254: 4, 255: 8}[n]), "little")

    def bytes(self):
        return self.read(self.size())

    def map(self):
        out = []
        while True:
            k = self.bytes()
            if not k:
                return out
            out.append([k, self.bytes()])


class Tx:
    def __init__(self, raw):
        r = Reader(raw)
        self.version = struct.unpack("<i", r.read(4))[0]
        self.vin = []
        for _ in range(r.size()):
            prev = r.read(36)
            script = r.bytes()
            seq = struct.unpack("<I", r.read(4))[0]
            self.vin.append([prev, script, seq])
        self.vout = []
        for _ in range(r.size()):
            value = struct.unpack("<q", r.read(8))[0]
            self.vout.append([value, r.bytes()])
        self.locktime = struct.unpack("<I", r.read(4))[0]
        assert r.pos == len(raw)

    def serialize(self):
        b = struct.pack("<i", self.version) + compact_size(len(self.vin))
        for prev, script, seq in self.vin:
            b += prev + compact_size(len(script)) + script + struct.pack("<I", seq)
        b += compact_size(len(self.vout))
        for value, script in self.vout:
            b += struct.pack("<q", value) + compact_size(len(script)) + script
        return b + struct.pack("<I", self.locktime)


class PSBT:
    def __init__(self, text):
        r = Reader(base64.b64decode(text))
        assert r.read(5) == b"psbt\xff"
        self.glob = r.map()
        self.tx = Tx([v for k, v in self.glob if k == b"\x00"][0])
        self.inputs = [r.map() for _ in self.tx.vin]
        self.outputs = [r.map() for _ in self.tx.vout]

    def text(self):
        glob = [[k, v] if k != b"\x00" else [k, self.tx.serialize()] for k, v in self.glob]
        b = b"psbt\xff"
        for m in [glob] + self.inputs + self.outputs:
            for k, v in m:
                b += compact_size(len(k)) + k + compact_size(len(v)) + v
            b += b"\x00"
        return base64.b64encode(b).decode()


def get(m, t):
    return [v for k, v in m if k[0] == t]


def drop(m, t):
    m[:] = [[k, v] for k, v in m if k[0] != t]


def utxo_value(psbt_input, prevout):
    tx = Tx(get(psbt_input, 0x00)[0])
    return tx.vout[struct.unpack("<I", prevout[32:])[0]][0]


def fee(p, original=None):
    total = 0
    for i, (prev, _, _) in enumerate(p.tx.vin):
        if get(p.inputs[i], 0x00):
            total += utxo_value(p.inputs[i], prev)
        else:
            j = [o[0] for o in original.tx.vin].index(prev)
            total += utxo_value(original.inputs[j], prev)
    return total - sum(v for v, _ in p.tx.vout)


def final_size(p):
    t = copy.deepcopy(p.tx)
    for i in range(len(t.vin)):
        sig = get(p.inputs[i], 0x07)
        t.vin[i][1] = sig[0] if sig else b""
    return len(t.serialize())


def main():
    dump = json.load(open(sys.argv[1], encoding="utf8"))
    orig = PSBT(dump["original"])
    base = PSBT(dump["proposal"])
    pay = bytes.fromhex(dump["payment_script"])
    query = dump["query"]
    params = dict(kv.split("=") for kv in query.split("&"))
    fee_index = int(params["additionalfeeoutputindex"])
    pay_index = [s for _, s in base.tx.vout].index(pay)
    sender_prevs = [i[0] for i in orig.tx.vin]
    s_idx = [i for i, vin in enumerate(base.tx.vin) if vin[0] in sender_prevs]
    r_idx = [i for i, vin in enumerate(base.tx.vin) if vin[0] not in sender_prevs][0]
    orig_fee = fee(orig)
    extra = fee(base, orig) - orig_fee
    share = orig_fee * 148 // final_size(orig)
    q_nofee = "v=1&disableoutputsubstitution=true"
    q_bigmax = "v=1&additionalfeeoutputindex=%d&maxadditionalfeecontribution=100000000&disableoutputsubstitution=true" % fee_index
    dummy_key = bytes.fromhex("0279BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798")

    cases = []

    def case(name, result, change=None, q=query):
        p = copy.deepcopy(base)
        if change:
            change(p)
        cases.append({"name": name, "original": dump["original"], "proposal": p.text(),
                      "payment_script": dump["payment_script"], "query": q, "result": result})

    case("valid proposal", "ok")
    case("valid without minfeerate", "ok", q=query.split("&minfeerate")[0] + "&disableoutputsubstitution=true")
    case("version changed", "version-changed", lambda p: setattr(p.tx, "version", p.tx.version + 1))
    case("lock time changed", "locktime-changed", lambda p: setattr(p.tx, "locktime", p.tx.locktime + 1))

    def seq_all(p):
        for v in p.tx.vin:
            v[2] = 0xfffffffd
    case("all sequences changed", "sender-sequence-changed", seq_all)
    case("receiver sequence differs", "mixed-sequence", lambda p: p.tx.vin[r_idx].__setitem__(2, 0xfffffffd))
    case("key path on a sender input", "input-keypaths", lambda p: p.inputs[s_idx[0]].append([b"\x06" + dummy_key, b"\x00" * 4]))
    case("partial signature on a sender input", "input-partial-sigs", lambda p: p.inputs[s_idx[0]].append([b"\x02" + dummy_key, bytes.fromhex("300602010102010101")]))
    case("sender input finalized", "sender-input-finalized", lambda p: p.inputs[s_idx[0]].append([b"\x07", get(orig.inputs[0], 0x07)[0]]))
    case("sender input carries its UTXO", "sender-input-utxo", lambda p: p.inputs[s_idx[0]].append([b"\x00", get(orig.inputs[0], 0x00)[0]]))
    case("receiver input not finalized", "receiver-input-not-final", lambda p: drop(p.inputs[r_idx], 0x07))
    case("receiver input without UTXO", "receiver-input-no-utxo", lambda p: drop(p.inputs[r_idx], 0x00))

    def drop_sender_input(p):
        del p.tx.vin[s_idx[0]]
        del p.inputs[s_idx[0]]
    case("a sender input removed", "missing-sender-input", drop_sender_input)

    def drop_receiver_input(p):
        del p.tx.vin[r_idx]
        del p.inputs[r_idx]
    case("no receiver input", "no-receiver-input", drop_receiver_input)
    case("key path on an output", "output-keypaths", lambda p: p.outputs[0].append([b"\x02" + dummy_key, b"\x00" * 4]))

    def drop_change(p):
        del p.tx.vout[fee_index]
        del p.outputs[fee_index]
    case("change output removed", "missing-sender-output", drop_change)
    case("change decreased without a fee output", "output-decreased",
         lambda p: p.tx.vout[fee_index].__setitem__(0, p.tx.vout[fee_index][0] - 1), q=q_nofee)
    case("payment decreased", "payment-substituted",
         lambda p: p.tx.vout[pay_index].__setitem__(0, orig.tx.vout[[s for _, s in orig.tx.vout].index(pay)][0] - 1))
    case("payment script replaced", "payment-substituted",
         lambda p: p.tx.vout[pay_index].__setitem__(1, b"\x76\xa9\x14" + b"\x11" * 20 + b"\x88\xac"))
    case("payment script replaced, substitution allowed", "ok",
         lambda p: p.tx.vout[pay_index].__setitem__(1, b"\x76\xa9\x14" + b"\x11" * 20 + b"\x88\xac"),
         q=query.replace("&disableoutputsubstitution=true", ""))
    maxc = int(params["maxadditionalfeecontribution"])
    case("fee output reduced beyond the maximum", "fee-contribution-too-high",
         lambda p: p.tx.vout[fee_index].__setitem__(0, orig.tx.vout[fee_index][0] - maxc - 1))

    def not_fee(p):
        c = extra + 1000
        p.tx.vout[fee_index][0] = orig.tx.vout[fee_index][0] - c
        p.tx.vout[pay_index][0] += c
    case("fee output pays the receiver", "fee-contribution-not-fee", not_fee, q=q_bigmax)
    case("fee output pays more than the input costs", "fee-contribution-over-input-cost",
         lambda p: p.tx.vout[fee_index].__setitem__(0, orig.tx.vout[fee_index][0] - (share + 1000)), q=q_bigmax)
    case("receiver keeps part of the fee", "fee-decreased",
         lambda p: p.tx.vout[pay_index].__setitem__(0, p.tx.vout[pay_index][0] + extra + 1))

    def add_data(p):
        p.tx.vout.append([0, b"\x6a\x04test"])
        p.outputs.append([])
    case("data output added", "asset-script", add_data)

    def add_asset_output(p):
        # P2PKH followed by an asset transfer (OP_RVN_ASSET 'rvnt' ...): not a plain coin output
        p.tx.vout.append([0, b"\x76\xa9\x14" + b"\x22" * 20 + b"\x88\xac" + b"\xc0\x15rvnt\x04TEST" + b"\x00\xe1\xf5\x05\x00\x00\x00\x00\x75"])
        p.outputs.append([])
    case("asset output added", "asset-script", add_asset_output)

    def add_receiver_output(p):
        p.tx.vout.insert(0, [1000, b"\x76\xa9\x14" + b"\x33" * 20 + b"\x88\xac"])
        p.outputs.insert(0, [])
        p.tx.vout[pay_index + 1][0] -= 1000
    case("receiver adds an output from its own increase", "ok", add_receiver_output,
         q=query.split("&minfeerate")[0] + "&disableoutputsubstitution=true")
    case("fee rate below the minimum", "fee-rate-below-min", q=query.split("&minfeerate")[0] + "&minfeerate=100000&disableoutputsubstitution=true")

    uris = [
        {"uri": "raven:RAddr?amount=1.5&pj=http%3A%2F%2F127.0.0.1%3A8770%2Fpj%2Fab&pjos=0", "scheme": "raven", "ok": True,
         "address": "RAddr", "amount": 150000000, "endpoint": "http://127.0.0.1:8770/pj/ab", "output_substitution": False},
        {"uri": "RAVEN:RAddr?pj=http://127.0.0.1/pj", "scheme": "raven", "ok": True, "address": "RAddr", "amount": 0,
         "endpoint": "http://127.0.0.1/pj", "output_substitution": True},
        {"uri": "evrmore:EAddr?amount=2&label=a%20b&pj=http%3A%2F%2Flocalhost%3A1%2Fpj%2Fx", "scheme": "evrmore", "ok": True,
         "address": "EAddr", "amount": 200000000, "endpoint": "http://localhost:1/pj/x", "output_substitution": True},
        {"uri": "raven:RAddr?amount=1", "scheme": "raven", "ok": False},
        {"uri": "raven:RAddr?amount=1&req-foo=1&pj=http://127.0.0.1/pj", "scheme": "raven", "ok": False},
        {"uri": "raven:RAddr?amount=-1&pj=http://127.0.0.1/pj", "scheme": "raven", "ok": False},
        {"uri": "raven:RAddr?amount=1&amount=2&pj=http://127.0.0.1/pj", "scheme": "raven", "ok": False},
        {"uri": "bitcoin:1Addr?pj=http://127.0.0.1/pj", "scheme": "raven", "ok": False},
        {"uri": "raven:?pj=http://127.0.0.1/pj", "scheme": "raven", "ok": False},
        {"uri": "raven:RAddr?pj=http%3G", "scheme": "raven", "ok": False},
    ]
    queries = [
        {"query": "v=1", "ok": True, "v": 1, "fee_output": -1, "max_fee_contribution": -1, "min_fee_rate_per_k": -1, "disable_output_substitution": False},
        {"query": "v=1&additionalfeeoutputindex=1&maxadditionalfeecontribution=1480&minfeerate=10.005&disableoutputsubstitution=true",
         "ok": True, "v": 1, "fee_output": 1, "max_fee_contribution": 1480, "min_fee_rate_per_k": 10005, "disable_output_substitution": True},
        {"query": "v=1&additionalfeeoutputindex=1", "ok": True, "v": 1, "fee_output": -1, "max_fee_contribution": -1, "min_fee_rate_per_k": -1, "disable_output_substitution": False},
        {"query": "v=1&additionalfeeoutputindex=0&maxadditionalfeecontribution=-5", "ok": True, "v": 1, "fee_output": -1, "max_fee_contribution": -1, "min_fee_rate_per_k": -1, "disable_output_substitution": False},
        {"query": "v=2&unknown=1", "ok": True, "v": 2, "fee_output": -1, "max_fee_contribution": -1, "min_fee_rate_per_k": -1, "disable_output_substitution": False},
        {"query": "v=x", "ok": False},
        {"query": "v=1&minfeerate=abc", "ok": False},
        {"query": "v=1&disableoutputsubstitution=maybe", "ok": False},
    ]
    endpoints = [
        {"url": "http://127.0.0.1:8770/pj/ab", "ok": True, "host": "127.0.0.1", "port": 8770, "path": "/pj/ab", "loopback": True},
        {"url": "http://[::1]:9/pj?x=1", "ok": True, "host": "::1", "port": 9, "path": "/pj?x=1", "loopback": True},
        {"url": "http://localhost/pj", "ok": True, "host": "localhost", "port": 80, "path": "/pj", "loopback": True},
        {"url": "http://10.0.0.1:1/pj", "ok": True, "host": "10.0.0.1", "port": 1, "path": "/pj", "loopback": False},
        {"url": "https://example.com/pj", "ok": False},
        {"url": "http://user@127.0.0.1/pj", "ok": False},
        {"url": "http://127.0.0.1:99999/pj", "ok": False},
    ]
    out = {"comment": "PayJoin (BIP 78) vectors, the same file on Ravencoin and Evrmore and in sisyphus-wallet. Written by contrib/payjoin/gen_payjoin_vectors.py from a regtest original and proposal.",
           "uri": uris, "query": queries, "endpoint": endpoints, "sender": cases}
    print(json.dumps(out, indent=1))


if __name__ == "__main__":
    main()
