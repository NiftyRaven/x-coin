# -reindex and the genesis block

## What was wrong

When the copy of the genesis block at the start of `blk00000.dat` could not be accepted during
`-reindex` (a damaged block file), the node never finished starting:

- block acceptance had already created the genesis index entry, without block data;
- after the last block file, `LoadGenesisBlock` found the entry and did nothing, so no block could
  ever connect;
- start-up waited for the genesis block without ever looking at a shutdown request. RPC stayed in
  warm-up ("Loading block index...") and refused `stop`; the process had to be ended from outside.

## What changed

1. `LoadGenesisBlock`: a genesis index entry that never had block data no longer counts as an
   initialised chain. The block is written from the chain parameters and the entry is repaired.
2. Start-up: the wait for the genesis block ends when shutdown is requested.

No validation rule changes. The version string does not change.

## Tests

- `src/test/reindex_genesis_tests.cpp`: the genesis block through the block-file import is accepted
  and connected; an index entry without data is repaired.
- `test/functional/feature_reindex_genesis.py`: `-reindex` over a block file whose genesis copy is
  damaged comes up at the right tip. That run sets `-checkblockindex=0`: the consistency check
  assumes that only the genesis block is in the index while no chain is active.

## Evrmore

Evrmore 1.1.0 main net hits this on every `-reindex`: EvrProgPow is on from the genesis block,
which was never mined, and the full proof-of-work check refuses the copy read from the block file.
Its fix adds one point: on the block-file import path the genesis block is taken without a
proof-of-work check, as on a first start. Ravencoin's genesis blocks (main, test, regtest) are X16R
blocks from 2018 with real proof of work and pass the check, so that point is not needed here.
