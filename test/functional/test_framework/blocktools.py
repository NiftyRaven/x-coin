#!/usr/bin/env python3
# Copyright (c) 2015-2016 The Bitcoin Core developers
# Copyright (c) 2017-2020 The Raven Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

"""Utilities for manipulating blocks and transactions."""

from .mininode import (CBlock, uint256_from_str, ser_uint256, hash256, CTxInWitness, CTxOut, CTxIn,
                       CTransaction, COutPoint, ser_string, COIN)
from .script import CScript, OP_TRUE, OP_CHECKSIG, OP_RETURN, CScriptOp, CScriptNum, OP_1

# Create a block (with regtest difficulty)
# The lowest block version once assets are active (VERSIONBITS_TOP_BITS_ASSETS)
BLOCK_VERSION = 0x30000000

def create_block(hash_prev, coinbase, n_time=None):
    block = CBlock()
    block.nVersion = BLOCK_VERSION
    if n_time is None:
        import time
        block.nTime = int(time.time()+600)
    else:
        block.nTime = n_time
    block.hashPrevBlock = hash_prev
    block.nBits = 0x207fffff # Will break after a difficulty adjustment...
    block.vtx.append(coinbase)
    block.hashMerkleRoot = block.calc_merkle_root()
    block.calc_x16r()
    return block

def add_lottery_coinbase(node, block, parents=(), height=None, nonce=0):
    """X Coin: give a block built here the coinbase the lottery rules ask for.

    The node (regtest, getlotterycoinbase) pays the draw for the block: winner outputs and the seat (open lottery)
    or XHB1 active-set commitment, with the fees of the block's other transactions. The block goes on the node's
    tip, or on the last of `parents`: blocks built here (with this helper) that the node hasn't connected yet,
    oldest first, the first one on the tip or on another block the node has stored (a fork). Fees are priced from
    the tip's coins and the parents' outputs. With `height` (the height of the first of `parents`, or of the block), the first may
    build on a block built here that the node doesn't have: pass the last few blocks of a long chain, enough for
    the draw (the parent's seat list, the blocks the seats were last heard in). Call it after the block's transactions are in; it adds the witness
    commitment when the coinbase carries a witness (the open-lottery seat list), and re-solves the block."""
    from io import BytesIO
    block.hashMerkleRoot = block.calc_merkle_root()
    args = [block.serialize(False).hex()]
    if parents or height is not None:
        args.append([p.serialize(True).hex() for p in parents])
    if height is not None:
        args.append(height)
    coinbase = CTransaction()
    coinbase.deserialize(BytesIO(bytes.fromhex(node.getlotterycoinbase(*args))))
    coinbase.rehash()
    block.vtx[0] = coinbase
    if (coinbase.wit.vtxinwit and coinbase.wit.vtxinwit[0].scriptWitness.stack) or \
            any(not tx.wit.is_null() for tx in block.vtx[1:]):
        # The seat list rides in the coinbase witness (and witness transactions need it too): add the commitment.
        add_witness_commitment(block, nonce)
    block.hashMerkleRoot = block.calc_merkle_root()
    block.rehash()
    block.solve()


def sign_coinbase_spend(nodes, tx, coinbase, n):
    """X Coin: the lottery pays a block's coinbase to the seats' scripts, not to a script the test picks. Sign the
    input of `tx` that spends output `n` of `coinbase` with whichever of `nodes` holds the seat's key (an OP_TRUE
    output, the producer's own seat, needs no signature). Returns the signed transaction."""
    from decimal import Decimal
    from io import BytesIO
    out = coinbase.vout[n]
    tx.rehash()
    if out.scriptPubKey == CScript([OP_TRUE]):
        return tx
    coinbase.calc_x16r()
    prevtx = [{"txid": "%064x" % coinbase.x16r, "vout": n, "scriptPubKey": out.scriptPubKey.hex(),
               "amount": Decimal(out.nValue) / COIN}]
    for node in nodes:
        result = node.signrawtransaction(tx.serialize().hex(), prevtx)
        if result["complete"]:
            signed = CTransaction()
            signed.deserialize(BytesIO(bytes.fromhex(result["hex"])))
            signed.rehash()
            return signed
    raise AssertionError("no node holds the key of coinbase output %d" % n)


def build_lottery_chain(node, count, tip=None, height=None, n_time=None, parents=(), parent_height=None):
    """X Coin: `count` empty blocks built here that pay the lottery draw, each on the one before.

    They start on `tip` (an int hash; default the node's tip) at `height`. `tip` is a block the node has stored
    (the tip or a fork), or ends `parents`: unconnected blocks built here, oldest first, the first at
    `parent_height` (default: on a stored block). Returns the blocks; none is sent. Only the last
    LOTTERY_PARENT_WINDOW blocks go to the node as parents, so long chains stay cheap."""
    if tip is None:
        tip = int(node.getbestblockhash(), 16)
        height = node.getblockcount() + 1
        n_time = node.getblockheader(node.getbestblockhash())['time'] + 1
    blocks = []
    chain = list(parents)
    for _ in range(count):
        block = create_block(tip, create_coinbase(height), n_time)
        window = chain[-LOTTERY_PARENT_WINDOW:]
        if len(window) < len(chain) or parent_height is not None:
            add_lottery_coinbase(node, block, window, height - len(window))
        else:
            add_lottery_coinbase(node, block, window)
        blocks.append(block)
        chain.append(block)
        tip = block.x16r
        height += 1
        n_time += 1
    return blocks


# Parents passed per block by build_lottery_chain: the parent's seat list and the recent heard times are enough.
LOTTERY_PARENT_WINDOW = 8


# Genesis block time (regtest)
REGTEST_GENISIS_BLOCK_TIME = 1537466400

# From BIP141
WITNESS_COMMITMENT_HEADER = b"\xaa\x21\xa9\xed"


def get_witness_script(witness_root, witness_nonce):
    witness_commitment = uint256_from_str(hash256(ser_uint256(witness_root)+ser_uint256(witness_nonce)))
    output_data = WITNESS_COMMITMENT_HEADER + ser_uint256(witness_commitment)
    return CScript([OP_RETURN, output_data])


# According to BIP141, blocks with witness rules active must commit to the
# hash of all in-block transactions including witness.
def add_witness_commitment(block, nonce=0):
    # First calculate the merkle root of the block's
    # transactions, with witnesses.
    witness_nonce = nonce
    witness_root = block.calc_witness_merkle_root()
    # witness_nonce should go to coinbase witness. X Coin: an open-lottery coinbase carries its seat list after the
    # nonce in the same witness stack; keep it.
    cb = block.vtx[0]
    if cb.wit.vtxinwit and cb.wit.vtxinwit[0].scriptWitness.stack:
        cb.wit.vtxinwit[0].scriptWitness.stack[0] = ser_uint256(witness_nonce)
    else:
        cb.wit.vtxinwit = [CTxInWitness()]
        cb.wit.vtxinwit[0].scriptWitness.stack = [ser_uint256(witness_nonce)]

    # witness commitment is the last OP_RETURN output in coinbase (one only: drop an earlier one)
    cb.vout = [o for o in cb.vout if not (len(o.scriptPubKey) == 38 and o.scriptPubKey.startswith(b'\x6a\x24' + WITNESS_COMMITMENT_HEADER))]
    cb.vout.append(CTxOut(0, get_witness_script(witness_root, witness_nonce)))
    block.vtx[0].rehash()
    block.hashMerkleRoot = block.calc_merkle_root()
    block.rehash()


def serialize_script_num(value):
    r = bytearray(0)
    if value == 0:
        return r
    neg = value < 0
    abs_value = -value if neg else value
    while abs_value:
        r.append(int(abs_value & 0xff))
        abs_value >>= 8
    if r[-1] & 0x80:
        r.append(0x80 if neg else 0)
    elif neg:
        r[-1] |= 0x80
    return r

def script_BIP34_coinbase_height(height):
    if height <= 16:
        res = CScriptOp.encode_op_n(height)
        # Append dummy to increase scriptSig size above 2
        # (see bad-cb-length consensus rule)
        return CScript([res, OP_1])
    return CScript([CScriptNum(height)])


# Create a coinbase transaction, assuming no miner fees.
# If pubkey is passed in, the coinbase output will be a P2PK output;
# otherwise an anyone-can-spend output.
# Create a coinbase transaction, assuming no miner fees.
# If pubkey is passed in, the coinbase output will be a P2PK output;
# otherwise an anyone-can-spend output.
def create_coinbase(height, pubkey = None):
    coinbase = CTransaction()
    coinbase.vin.append(CTxIn(COutPoint(0, 0xffffffff), 
                script_BIP34_coinbase_height(height), 0xffffffff))
    coin_base_output = CTxOut()
    coin_base_output.nValue = 5000 * COIN
    halvings = int(height/150) # regtest
    coin_base_output.nValue >>= halvings
    if pubkey is not None:
        coin_base_output.scriptPubKey = CScript([pubkey, OP_CHECKSIG])
    else:
        coin_base_output.scriptPubKey = CScript([OP_TRUE])
    coinbase.vout = [ coin_base_output ]
    coinbase.calc_x16r()
    return coinbase

# Create a transaction.
# If the scriptPubKey is not specified, make it anyone-can-spend.
def create_transaction(prev_tx, n, sig, value, script_pub_key=CScript()):
    tx = CTransaction()
    assert(n < len(prev_tx.vout))
    tx.vin.append(CTxIn(COutPoint(prev_tx.x16r, n), sig, 0xffffffff))
    tx.vout.append(CTxOut(value, script_pub_key))
    tx.calc_x16r()
    return tx

def get_legacy_sigopcount_block(block, f_accurate=True):
    count = 0
    for tx in block.vtx:
        count += get_legacy_sigopcount_tx(tx, f_accurate)
    return count

def get_legacy_sigopcount_tx(tx, f_accurate=True):
    count = 0
    for i in tx.vout:
        count += i.scriptPubKey.get_sig_op_count(f_accurate)
    for j in tx.vin:
        # scriptSig might be of type bytes, so convert to CScript for the moment
        count += CScript(j.scriptSig).get_sig_op_count(f_accurate)
    return count
