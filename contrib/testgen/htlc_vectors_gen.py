#!/usr/bin/env python3
"""htlc_vectors_gen.py out.json: the HTLC test vectors (src/test/data/htlc_vectors.json) of Ravencoin and Evrmore.

Everything is computed here, independently of the node and of any wallet (pure Python: secp256k1, RFC 6979 ECDSA,
SHA-256, RIPEMD-160, Base58Check, the legacy signature hash): for both templates and height and time locks, the
script, the P2SH script, the addresses per network, the asset locks, and a signed claim and refund of each contract
with their scriptSigs. offers_tests reads the file; other implementations (the Go sisyphus-wallet) can read it too."""
import hashlib, json, sys

P = 2**256 - 2**32 - 977
N = 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141
G = (0x79BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798, 0x483ADA7726A3C4655DA4FBFC0E1108A8FD17B448A68554199C47D08FFB10D4B8)


def add(a, b):
    if a is None: return b
    if b is None: return a
    if a[0] == b[0] and (a[1] + b[1]) % P == 0: return None
    lam = (3 * a[0] * a[0] * pow(2 * a[1], -1, P)) if a == b else ((b[1] - a[1]) * pow(b[0] - a[0], -1, P))
    x = (lam * lam - a[0] - b[0]) % P
    return (x, (lam * (a[0] - x) - a[1]) % P)


def mul(k, pt=G):
    r = None
    while k:
        if k & 1: r = add(r, pt)
        pt = add(pt, pt); k >>= 1
    return r


def pub(priv):
    x, y = mul(int.from_bytes(priv, 'big'))
    return bytes([2 + (y & 1)]) + x.to_bytes(32, 'big')


sha = lambda b: hashlib.sha256(b).digest()
h160 = lambda b: hashlib.new('ripemd160', sha(b)).digest()
B58 = '123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz'


def b58check(version, payload):
    raw = bytes([version]) + payload
    raw += sha(sha(raw))[:4]
    n = int.from_bytes(raw, 'big'); s = ''
    while n: n, r = divmod(n, 58); s = B58[r] + s
    return '1' * (len(raw) - len(raw.lstrip(b'\0'))) + s


def push(b):
    assert len(b) < 76
    return bytes([len(b)]) + b


def num(n):
    """A minimal script number push (BIP62): OP_1..OP_16 or the shortest little-endian encoding."""
    if 1 <= n <= 16: return bytes([0x50 + n])
    out = bytearray()
    while n: out.append(n & 0xff); n >>= 8
    if out[-1] & 0x80: out.append(0)
    return push(bytes(out))


def script(tmpl, h, r, f, lock):
    if tmpl == 'evrlight':  # Hans Schmidt's EvrLight
        return bytes([0x82]) + push(b'\x20') + b'\x88\xa8' + push(h) + b'\x87\x63' + push(r) + b'\x67' + num(lock) + b'\xb1\x75' + push(f) + b'\x68\xac'
    return b'\x63\x82' + push(b'\x20') + b'\x88\xa8' + push(h) + b'\x88' + push(r) + b'\x67' + num(lock) + b'\xb1\x75' + push(f) + b'\x68\xac'


def p2sh(s): return b'\xa9' + push(h160(s)) + b'\x87'


def p2pkh(k): return b'\x76\xa9' + push(h160(k)) + b'\x88\xac'


def asset_lock(base, marker, name, amount):
    payload = marker + b't' + bytes([len(name)]) + name + amount.to_bytes(8, 'little')
    return base + b'\xc0' + push(payload) + b'\x75'


def rfc6979_sign(priv, h):
    """Deterministic ECDSA (RFC 6979, SHA-256, no extra entropy) with low S, as libsecp256k1 signs; DER encoded."""
    import hmac as H
    x = priv
    V, K = b'\x01' * 32, b'\x00' * 32
    K = H.new(K, V + b'\x00' + x + h, 'sha256').digest(); V = H.new(K, V, 'sha256').digest()
    K = H.new(K, V + b'\x01' + x + h, 'sha256').digest(); V = H.new(K, V, 'sha256').digest()
    d, z = int.from_bytes(x, 'big'), int.from_bytes(h, 'big') % N
    while True:
        V = H.new(K, V, 'sha256').digest(); k = int.from_bytes(V, 'big')
        if 1 <= k < N:
            r = mul(k)[0] % N
            s = pow(k, -1, N) * (z + r * d) % N
            if r and s: break
        K = H.new(K, V + b'\x00', 'sha256').digest(); V = H.new(K, V, 'sha256').digest()
    if s > N // 2: s = N - s
    def der_int(v):
        b = v.to_bytes(32, 'big').lstrip(b'\x00')
        if b[0] & 0x80: b = b'\x00' + b
        return b'\x02' + bytes([len(b)]) + b
    body = der_int(r) + der_int(s)
    return b'\x30' + bytes([len(body)]) + body


def data_push(b):
    """CScript << vector: a direct push, or OP_PUSHDATA1 from 76 bytes"""
    return push(b) if len(b) < 76 else b'\x4c' + bytes([len(b)]) + b


def tx_ser(prev_txid, vout, script_sig, sequence, value, spk, locktime):
    le = lambda n, k: n.to_bytes(k, 'little')
    return (le(2, 4) + b'\x01' + bytes.fromhex(prev_txid)[::-1] + le(vout, 4) + bytes([len(script_sig)]) + script_sig if len(script_sig) < 253 else None) + \
        le(sequence, 4) + b'\x01' + le(value, 8) + bytes([len(spk)]) + spk + le(locktime, 4)


def spend(tmpl, s, key, claim, lock, prev_txid, vout, value, spk):
    """A signed claim or refund of the contract: (tx hex, scriptSig hex, sighash hex)"""
    locktime, sequence = (0, 0xffffffff) if claim else (lock, 0xfffffffe)
    sighash = sha(sha(tx_ser(prev_txid, vout, s, sequence, value, spk, locktime) + (1).to_bytes(4, 'little')))
    sig = rfc6979_sign(key, sighash) + b'\x01'
    if claim:
        ss = data_push(sig) + data_push(secret) + (b'\x51' if tmpl == 'sisyphus' else b'') + data_push(s)
    else:
        ss = data_push(sig) + (b'\x00' if tmpl == 'sisyphus' else data_push(bytes(32))) + data_push(s)
    return tx_ser(prev_txid, vout, ss, sequence, value, spk, locktime).hex(), ss.hex(), sighash[::-1].hex()


secret = bytes(range(1, 33))
keys = {'recipient': sha(b'sisyphus htlc vectors: recipient key'), 'refund': sha(b'sisyphus htlc vectors: refund key')}
R, F = pub(keys['recipient']), pub(keys['refund'])
H = sha(secret)
PREFIX = {'rvn-main': 122, 'evr-main': 92, 'regtest': 196, 'xfer-main': 139, 'xfer-regtest': 200}
vectors = []
PREV, VOUT, VALUE, FEE = 'aa' * 32, 1, 100000000, 1000000
# optional: htlc_vectors_gen.py out.json wallet.json, to carry over a wallet's own signed spends
wallet = json.load(open(sys.argv[2])) if len(sys.argv) > 2 else None
wallet_source = 'sisyphus-wallet (Go, btcec)'
for tmpl, lock in (('sisyphus', 1800000000), ('sisyphus', 1100), ('evrlight', 1100), ('evrlight', 1800000000), ('sisyphus', 16), ('evrlight', 500000000)):
    s = script(tmpl, H, R, F, lock); ps = p2sh(s)
    v = {'template': tmpl, 'locktime': lock, 'lock_kind': 'time' if lock >= 500000000 else 'height',
         'script': s.hex(), 'p2sh_script': ps.hex(), 'addresses': {k: b58check(p, h160(s)) for k, p in PREFIX.items()},
         'asset_locks': {c: asset_lock(ps, c.encode(), b'GOLD', 500000000).hex() for c in ('rvn', 'evr')}}
    for kind, key, pubk in (('claim', keys['recipient'], R), ('refund', keys['refund'], F)):
        spk = p2pkh(pubk)
        tx, ss, sh = spend(tmpl, s, key, kind == 'claim', lock, PREV, VOUT, VALUE - FEE, spk)
        v[kind] = {'outpoint': f'{PREV}:{VOUT}', 'amount': VALUE, 'payout_script': spk.hex(), 'payout': VALUE - FEE,
                   'locktime': 0 if kind == 'claim' else lock, 'sequence': 0xffffffff if kind == 'claim' else 0xfffffffe,
                   'sighash': sh, 'script_sig': ss, 'tx': tx}
    if wallet:  # spends another implementation made of the same contract (tx only), checked by core the same way
        w = next((x for x in wallet['vectors'] if x['template'] == tmpl and x['locktime'] == lock and x.get('claim') and x['claim'].get('tx')), None)
        if w:
            v['wallet_spends'] = {'source': wallet_source, 'claim': w['claim']['tx'], 'refund': w['refund']['tx']}
    vectors.append(v)
out = {'comment': 'HTLC vectors of Ravencoin and Evrmore core (src/test/data/htlc_vectors.json, read by offers_tests). '
                  'Templates "evrlight" (EvrLight) and "sisyphus"; one secret, one recipient and one refund key. Per vector: the '
                  'redeem script, its P2SH script, addresses (rvn-main, evr-main, regtest = both of their testnets; xfer-main, xfer-regtest = X Coin main net and its test networks), asset locks (5 GOLD on '
                  'the P2SH script with the rvn and evr markers) and a signed claim and refund (version 2, one input, one P2PKH '
                  'output, SIGHASH_ALL, RFC 6979 low-S signatures; sighash shown in uint256 hex). Claim: nLockTime 0, sequence '
                  'final. Refund: nLockTime = locktime, sequence 0xfffffffe. wallet_spends: a claim and refund of the same '
                  'contract signed by the Go sisyphus-wallet (its own fee, sequence and payout), checked the same way. Generated by contrib/testgen/htlc_vectors_gen.py.',
       'secret': secret.hex(), 'hash': H.hex(), 'private_keys': {k: v.hex() for k, v in keys.items()},
       'recipient_pubkey': R.hex(), 'refund_pubkey': F.hex(), 'vectors': vectors}
json.dump(out, open(sys.argv[1], 'w'), indent=1)
open(sys.argv[1], 'a').write('\n')
print(len(vectors), 'vectors')
