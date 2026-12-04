Imported upstream stub. **Not** the current X Coin 1.0.9 notes.

Current private package: [docs/RELEASE-1.0.md](../docs/RELEASE-1.0.md).
Do not publish this repository.

---

(note: this is a temporary file, to be added-to by anybody, and moved to
release-notes at release time)

X Coin version *version* is now available from:

  (private pack only — see docs/RELEASE-1.0.md)

This is a new major version release, including new features, various bugfixes
and performance improvements, as well as updated translations.

Please report bugs using the issue tracker at GitHub:

  <https://github.com/NiftyRaven/x-coin/issues>

To receive security and update notifications, please subscribe to:

  <https://github.com/NiftyRaven/x-coin/en/list/announcements/join/>

How to Upgrade
==============

If you are running an older version, shut it down. Wait until it has completely
shut down (which might take a few minutes for older versions), then run the
installer (on Windows) or just copy over `/Applications/XCoin-Qt` (on Mac)
or `xcoind`/`xcoin-qt` (on Linux).

The first time you run version 0.15.0, your chainstate database will be converted to a
new format, which will take anywhere from a few minutes to half an hour,
depending on the speed of your machine.

Note that the block database format also changed in version 0.8.0 and there is no
automatic upgrade code from before version 0.8 to version 0.15.0. Upgrading
directly from 0.7.x and earlier without redownloading the blockchain is not supported.
However, as usual, old wallet versions are still supported.

Downgrading warning
-------------------

The chainstate database for this release is not compatible with previous
releases, so if you run 0.15 and then decide to switch back to any
older version, you will need to run the old release with the `-reindex-chainstate`
option to rebuild the chainstate data structures in the old format.

If your node has pruning enabled, this will entail re-downloading and
processing the entire blockchain.

Compatibility
==============

X Coin is extensively tested on multiple operating systems using
the Linux kernel, macOS 10.8+, and Windows Vista and later. Windows XP is not supported.

X Coin should also work on most other Unix-like systems but is not
frequently tested on them.

Notable changes
===============

Opt-in fee bumping (BIP 125 replace-by-fee)
-------------------------------------------

A transaction can now be marked as replaceable, so that it can later be replaced by a version paying a higher fee
while it is unconfirmed (BIP 125). This is policy only: no consensus change and no activation. Nodes that keep the
first transaction they saw (older releases, or `-mempoolreplacement=0`) accept the same blocks.

- The wallet does **not** mark its transactions as replaceable unless asked: `-walletrbf` stays `0` by default. Per
  transaction, a new last argument `replaceable` on `sendtoaddress`, `sendfromaddress`, `sendmany`, `transfer`,
  `transferfromaddress`, `transferfromaddresses` and `createrawtransaction`, and the option `replaceable` of
  `fundrawtransaction`, mark one transaction. Every other wallet call (issue, reissue, tags, freezes, messages and so
  on) follows `-walletrbf`.
- Mempools accept replacements of transactions that signal (`-mempoolreplacement`, default now `1`; `0` keeps the
  first transaction seen, as before). A replacement
  pays a higher absolute fee than everything it evicts, a higher fee rate, and its own relay on top.
- A transaction that doesn't signal itself is replaceable when an unconfirmed ancestor of it signals (BIP 125's
  inheritance). Earlier releases with `-mempoolreplacement=1` checked only the transaction itself, as Bitcoin Core
  did (CVE-2021-31876).
- Assets: the mempool holds one transaction per asset name being issued, per asset being reissued, per (qualifier,
  address) tag change and per global freeze of a restricted asset. A replacement may take such a place only with the
  same operation on the same asset, name or address (otherwise `replacement-changes-asset-operation`); it may also
  drop the operation (cancel it).
- `bumpfee "txid" ( options )` is back. It pays the higher fee from the transaction's RVN change only; asset outputs
  (asset change included), burns, tags, freezes and messages stay exactly as they are. A transaction without RVN change
  is refused ("Transaction has no RVN change output to pay the higher fee from").
- `gettransaction`, `listtransactions` and `listsinceblock` report `bip125-replaceable` (`yes`, `no`, `unknown`).
- Raven-Qt: an "Allow fee increase" check box on the Send and Transfer Assets screens (default from `-walletrbf`) and
  "Increase fee" in the transaction list's context menu for unconfirmed replaceable transactions, which shows the old
  and the new fee and asks for confirmation.
- Fixed: `sendtoaddress`, `sendmany` and `sendfromaddress` read `conf_target` and `estimate_mode` from the wrong
  argument positions.
- A mempool refusal of a duplicate tag change or global freeze no longer happens after the transaction was added (it
  could leave the transaction half-recorded); it is checked before anything is evicted.

Miner block size limiting deprecated
------------------------------------

Though blockmaxweight has been preferred for limiting the size of blocks returned by
getblocktemplate since 0.13.0, blockmaxsize remained as an option for those who wished
to limit their block size directly. Using this option resulted in a few UI issues as
well as non-optimal fee selection and ever-so-slightly worse performance, and has thus
now been deprecated. Further, the blockmaxsize option is now used only to calculate an
implied blockmaxweight, instead of limiting block size directly. Any miners who wish
to limit their blocks by size, instead of by weight, will have to do so manually by
removing transactions from their block template directly.

HD-wallets by default
---------------------
Due to a backward-incompatible change in the wallet database, wallets created
with version 0.16.0 will be rejected by previous versions. Also, version 0.16.0
will only create hierarchical deterministic (HD) wallets.

Low-level RPC changes
----------------------
- The "currentblocksize" value in getmininginfo has been removed.
- The deprecated RPC `getinfo` was removed. It is recommended that the more specific RPCs are used:
  * `getblockchaininfo`
  * `getnetworkinfo`
  * `getwalletinfo`
  * `getmininginfo`

- `dumpwallet` no longer allows overwriting files. This is a security measure
  as well as prevents dangerous user mistakes.

Credits
=======

Thanks to everyone who directly contributed to this release:


As well as everyone that helped translating on [Transifex](https://www.transifex.com/projects/p/raven/).
