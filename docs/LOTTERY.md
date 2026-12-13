# X Coin lottery consensus

X Coin does **not** use Proof-of-Work. Every **minute** a lottery picks who
may produce the next block and who shares that minute’s subsidy. Before
the open-lottery activation height, only an **X Verified** account can
enter. From that height, any X account at least 30 days old with at least
10 followers can take one seat. Those two checks run when the seed stamps
the account. A verified account is always seated. Unverified seats are at
most one quarter of the seats. An unlinked node still syncs and relays.

**X Verified** is X’s blue check / X Premium (and business / government
org checks): a user X itself marks verified via `GET /2/users/me`
(`user.fields=verified,verified_type`). Official meaning:
[About the blue check](https://help.x.com/en/managing-your-account/about-x-bluecheck)
per [X’s verification policy](https://help.x.com/en/rules-and-policies/verification-policy).
It is **not** the operator invite list (`addxverified`).

This document is the source of truth for the algorithm.
Lottery pools (`XPL1`, create / join / leave) were removed.

## Units and schedule

| Item | Value |
| --- | --- |
| Ticker | **XFER** |
| Subunit | **xferon** — 1 XFER = 100,000,000 xferons |
| Slot length | 60 seconds (one lottery minute) |
| Height mapping | height `h` uses slot `floor(genesisTime / 60) + h`. Main `genesisTime` is **1789197360** (2026-09-12 03:16:00 ET, John 3:16). |
| Target spacing | 1 block per minute (no hashing) |
| Subsidy | 5000 XFER at height **1**. Halvings are `floor(height / interval)`, counted from block 0. Before open-lottery activation the interval is `nSubsidyHalvingInterval` (2,100,000 on main and test, 150 on regtest). From activation it is `nOpenLotteryHalvingInterval` (1,051,200 on main and test, 150 on regtest). Activation is mainnet 149,624, testnet 5,000,000, regtest 120. The first mainnet halving is block **1,051,200** (2,500 XFER). The subsidy is 1 xferon at block **40,996,799** and 0 from block 40,996,800. Height 0 pays **0**. |
| Max supply | **10,511,994,999.863344 XFER** on main, replacing 20,999,994,999.727. This is the sum of `GetBlockSubsidy` on the 1,051,200-block interval from height 1 through 40,996,799. An unverified win burns 65% of its share plus rounding leftovers, so the minted total can be lower. |

Genesis (height 0) is not a lottery block and is not a payday. The serialized genesis coinbase is never added to the UTXO set (`ConnectBlock` skips it).

## X Verified eligibility (anti-bot)

Consensus does **not** call X.com on every peer. Two layers:

1. **User wallet:** Sign in with X stores `verified` / `verified_type`
   from `GET /2/users/me` in `xsession.json` with the HMAC proof.
2. **Baked seed (main/test):** `GET /2/users/by/username` for that
   handle. Live blue check → `XVA1` stamp. No stamp → not in the hat.
   Height ≥ 1 coinbase must carry `XHB1` + `XVA1` + `XSD1`.

User-wallet eligibility:

1. A valid Sign in with X session (user id + username + proof).
2. That session is **X Verified** (`verified==true`, including `blue` /
   `business` / `government` check types X exposes).
3. This wallet is running (local payout script + heartbeat to the seed).
   An **encrypted** wallet that is **locked** does not heartbeat. Home
   **Unlock wallet** (duration, then passphrase) restores heartbeat.
   That is `walletpassphrase` with a timeout. Unencrypted wallets are
   always unlocked.
4. The seed stamped that payout (`getlotteryinfo.stamped_handles`).

Local GUI “eligible” is (1)–(3). The draw is (4). The operator invite
list is **not** a lottery gate. Before mainnet block 149,624 (testnet
5,000,000), a session that is **not** X Verified has **zero chance**. From
those heights, an unverified account at least 30 days old with at least 10
followers can take an unverified seat (see [After block 149,624](#after-block-149624)). A patched `verified=true` without a seed stamp has
zero chance on main and test, before those blocks and from them.

See [XSIGNIN.md](XSIGNIN.md).

### Operator invite list (optional pins / private mesh)

Operators may keep a closed **invite / payout-pin list** for this private
test. Confirming a public profile badge in a browser is how humans decide
whom to invite — it does **not** become X Verified inside the node, and
it cannot drop a blue-check wallet from the draw. Only `users/me` does.

1. Open the public profile `https://x.com/<handle>` in a browser
   (optional human check).
2. Write the handle (no `@`) into the shared invite file if you want
   optional payout pins.
3. Every honest node loads that same file (`-xallowlist=` or
   `~/.xcoin/verified-x-accounts.txt`) when using a closed mesh.
4. The operator **Signs in with X** on that node. Typed `-xaccount=`
   is ignored.

The owner handle for this private chain is **`NFTRVN`**. On `-regtest`
without live OAuth, `-xoauthmock=NFTRVN` mocks `verified=true`.

Before block 149,624, a node is lottery-eligible only when **session +
X Verified + a running wallet** are true. Before block 149,624, unverified
heartbeats from this node are **ignored** for the active set (zero chance).
Before block 149,624, the local producer refuses to produce if this node
is not X Verified — except the **baked seed**, which produces without
Sign-in (attestor key + X lookup + `XSD1`). From block 149,624, an unverified
account at least 30 days old with at least 10 followers can join, and
`registeractivenode` accepts that session. The invite list cannot
exclude a verified running wallet.

### Link an X account (every operator)

Sign in with X in `xcoin-qt` (or, on `-regtest` only, `-xoauthmock=` /
`mockxsignin`). Then:

```bash
src/xcoin-cli addxverified YourHandle   # optional operator invite list (not X Verified)
src/xcoin-cli linkxaccount              # uses the session username
src/xcoin-cli getxsession               # verified / verified_type / x_verified
src/xcoin-cli getlotteryinfo            # local_eligible must be true (session + blue check)
```

Typed `linkxaccount OtherHandle` is rejected unless that is the signed-in
username. Headless **user** wallets: sign in once on this datadir (GUI),
then run `xcoind` against the same `~/.xcoin`. The session file and the
claimed root both survive that daemon restart.

Headless **baked seed** (`172.191.195.221`): do **not** Sign in. The
seed is infrastructure — `~/.xcoin/xattestor.key`,
`-xlookupbearer=` / `XCOIN_X_BEARER`, and `xcoind -listen`. No
`xsession`. It stamps other users after X lookup. Those stamped users
are the lottery winners; the seed is not in the hat.

### Publish the invite list (seed / operator, optional pins)

This file is a private-mesh invite / payout-pin list, **not** X Verified
and **not** a lottery gate. Share the same file with every honest node
if you want matching pins.

```text
# verified-x-accounts.txt  (datadir or -xallowlist=)
# handle [userid] [payout-address-or-script-hex]
NFTRVN
YourHandle 123456789
alice
bob
# optional pin — only this payout may heartbeat as NFTRVN:
# NFTRVN 123456789 XyourPinnedAddressxxxxxxxxxxxxxxxxx
```

Ways to load the same list:

| Method | Example |
| --- | --- |
| Datadir file | `~/.xcoin/verified-x-accounts.txt` (loaded on start) |
| Flag | `-xallowlist=/shared/verified-x-accounts.txt` |
| Repeatable flag | `-xverified=alice -xverified=bob:99` (invite list, not X Verified) |
| RPC | `addxverified alice` / `listxverified` / `removexverified alice` |

Optional refresh later (no secrets): publish the text file at any HTTPS URL,
then each operator runs:

```bash
curl -fsSL https://example.com/verified-x-accounts.txt -o ~/.xcoin/verified-x-accounts.txt
src/xcoin-cli loadxverified
```

`contrib/xcoin/refresh-x-allowlist.sh` is a one-liner wrapper for that hook.

## Active node

Before block 149,624, a node is **active** if it has heartbeated an
**X Verified** local identity within the last **180 seconds**. Before
block 149,624, unverified gossip is dropped (zero chance). From block
149,624, an unverified account at least 30 days old with at least 10
followers can heartbeat.

- Node **id** = `Hash160(payout script)`. The script is what coinbase will pay.
- One verified X handle maps to one active node (a later heartbeat for the
  same handle replaces the payout script).
- On start, the node loads or creates a payout script in `lottery-payout.dat`
  under the data directory (`~/.xcoin` on Unix). When a wallet is present the
  producer adopts the wallet’s local payout script.
- Before block 149,624, the producer thread heartbeats that script every
  second only if the local node is linked and X Verified. From block
  149,624, that thread also heartbeats an unverified session.
  `registeractivenode` checks age and followers locally as a hint. The
  seed lookup is the real gate.
- `registeractivenode` records a heartbeat for the local script or a supplied
  **address / script hex**. The handle and user id must match the signed-in
  session. Before block 149,624, unlinked or unverified registrations are
  rejected. From block 149,624, `registeractivenode` accepts an unverified
  session that is at least 30 days old with at least 10 followers.
- Peers gossip `xhb` messages (`int64 timestamp` + `CScript` + X handle +
  user id **0** + compact payout signature) after `verack` and about every 30
  seconds. The numeric X user id is never put on the wire (login stays
  local). Unsigned, unlisted, userid-only, pinned-mismatch, or
  live-handle-rebind heartbeats are not added to the active set. Forged
  signatures cost banscore.

## After block 149,624

A verified account is seated at once. An unverified account waits on the
line until unverified seats are at most one quarter of the seats. When
that quarter is full, the unverified account at the front of the line can replace the
longest-held unverified seat once that seat has been held for 60 blocks.
If two seats have been held the same number of blocks, the smaller id is
replaced. The replaced account goes to the back of the line.

An account on the line, or in an unverified seat, becomes a verified seat
when a verified heartbeat arrives for the same id and the same handle.

The block is built from the parent seats plus accounts admitted in that
block. Each seat and line entry records the height it was last heard.
Heard at this height is the seed's word. The seed is the only block producer.
The producer moves that height forward when a heartbeat for the same id
and handle arrived in the last 180 seconds. A check-in counts from when
it arrives if it was signed within the last 180 s, so a clock more than
180 s slow loses its seat. The signed time only has to increase.
A seat or line entry may be left out when this block's time is at least
600 seconds after the block recorded in that height. The producer does not
leave entries out while it is catching up to the wall clock, or in the
first 180 seconds after the process starts. Every other removal is the
60-block unverified replacement or a promotion. If a silence drop would
put unverified seats over one quarter, the longest-held extra unverified
seat moves to the line. A new seat still needs a heartbeat in the last
180 seconds, and an id left out in a block is not admitted again in that
same block. From this height, when `-xclaimproofpubkey` is set,
a new handle also needs a site bind signed by those same keys before the
seed asks X. The digest tag is `xcoin-hpf-v1`, which is not the claim
digest. The coinbase `OP_RETURN` is magic `XHB2`, the merkle root of the
seats and the line, and the pot. The seat body is in the coinbase witness.
Whether a heartbeat arrived from a phone relay or a desktop node is a
label on that node. It is not part of the block.

## Deterministic seed

```
seed = SHA256( prevBlockHash || LE64(slot) )
```

`prevBlockHash` is the hash of the current tip. `slot` is the lottery minute
for the **next** height. Honest nodes that agree on the tip and the slot
therefore agree on `seed`.

## Winner count (halvings)

```
winnerCount(height) = 1 + floor(height / interval)
```

`interval` is the halving interval for that height. The count starts at block 0. After open-lottery activation on main and test, `interval` is 1,051,200, so the first extra winner is at block 1,051,200.

| Heights (mainnet interval 1,051,200) | Winners that minute |
| --- | --- |
| 1 … 1,051,199 | 1 |
| 1,051,200 … 2,102,399 | 2 |
| 2,102,400 … 3,153,599 | 3 |
| … | +1 per completed halving |

If the active set is smaller than `winnerCount`, every active node wins.

## Selection

1. Take the active ids, already sorted as unsigned 160-bit integers (std::map order).
2. Draw `k = min(winnerCount, n)` winners with a partial Fisher–Yates shuffle.
3. At step `i`, `r = SHA256(seed || LE32(i))` (first 8 bytes, little-endian) and
   swap index `i` with `i + (r % (n - i))`.
4. The **first** selected winner is the first coinbase payee (fees go
   here). On main/test the **baked seed** produces the block; it is not
   required to be in the winner list.

Same active set + same seed ⇒ same winner list on every honest node.

## Rewards and coinbase

`GetBlockSubsidy(h)` is 0 at `h < 1`, else `5000 XFER >> floor(h / interval)`.
The halving count starts at block 0, so on the 1,051,200-block interval the
first halving is block 1,051,200. The subsidy is 1 xferon at block 40,996,799
and 0 from block 40,996,800. That amount is split across the winners:

```
base = total / k
remainder = total % k   // extra xferons go to the first `remainder` winners
```

Fees (if any) are added to the **first** winner’s output. They are not part of the unverified split.

From the open-lottery activation height, an unverified winner is paid `share / 4` now. `share / 10` is paid to a verified winner in the same block when there is one, and is otherwise carried in the pot. The burn is `share - share/4 - share/10`: 65% of the share plus any rounding leftovers from those divisions. Those xferons are not minted. A verified winner is paid the full share.

The producer writes:

1. One `CTxOut` per winner, in selection order, paying `Hash160(script) == winner id`.
2. An `OP_RETURN` commitment: magic `XHB1` + uint32 LE count + concatenated
   20-byte ids (must be sorted unique). This is the active set used for the draw.

`ContextualCheckBlock` rejects a height ≥ 1 coinbase that is missing the
commitment, pays the wrong count/scripts, or splits the subsidy incorrectly.

## Block production

- **Main:** only the **baked seed** emits. It does not Sign in and is
  not a lottery winner. After X lookup it stamps live blue-check
  peers; those stamped ids are the hat. The seed writes at most
  **one block per wall-clock minute** (wall-minute latch) paying the
  drawn stamped users and signing `XSD1`. Catch-up may target an
  older lottery slot; the latch still holds. There is no slot+120
  abort. There is **no** nonce grind. `CheckProofOfWork` is a no-op.
  `fMiningRequiresPeers` is false. Other people seeing the same tip
  still need `addnode` / `seednode`.
- **Test:** waits until wall-clock slot ≥ height slot (plus a short
  settle), then the baked seed emits if the stamped set is non-empty.
- **Regtest:** the producer only heartbeats. Use `generatetoaddress` /
  `generate` to assemble blocks on demand (still no PoW). The
  destination script is heartbeated so it is in the active set.
- Removed / gutted: the legacy miner hash loop, `-gen` / `setgenerate`
  as a miner, KawPoW submit helpers (`pprpcsb`, `getkawpowhash`).
  Lottery pools (`XPL1`, `xpl`, create / join / leave) were removed.

## RPCs

| Command | Purpose |
| --- | --- |
| `getlotteryinfo` | Next-height draw: slot, seed, winners, split, local id / X handle / eligibility |
| `getactivenodes` | Current registry (id, script, lastseen, xaccount). P2P heartbeats do not carry X user id |
| `registeractivenode (payout xaccount xuserid)` | Heartbeat this node or an address / script hex. Before block 149,624, rejects unlinked or unverified. From block 149,624, accepts an unverified session at least 30 days old with at least 10 followers. User id must match the **local** session; it is not gossiped |
| `addxverified` / `listxverified` / `removexverified` | Mutate / read the operator invite list (not X Verified) |
| `loadxverified (path)` | Merge a published invite-list file (no API keys) |
| `generatetoaddress` | **Regtest only** on-demand assembly (not mining; rejected on main/test) |
| `sethostshare` / `setguestpercent` / `inviteguest` / `listguests` | Wallet-only: share a percent of this host’s mature lottery output with invited guests. **Light 1.0.14:** Home. **Heavy 1.0.15:** **Rewards → Lottery share**. Not consensus. Guests never enter the hat. |

## Share lottery wins

An **X Verified** host can send a percent of **their** mature lottery
output equally among invited guests. Guests sign in, claim a root, and
do **not** need a blue check. They never enter the hat. After a
halving, the percent is of this host’s slice (for example 20% of 1250
XFER), not of the whole subsidy.

On **Light 1.0.14** this is a Home control. On **Heavy 1.0.15** it is
**Rewards → Lottery share**. Same RPCs.

This is a wallet send after maturity. A recoded or offline host can
keep the win. Fake handles still cannot win the lottery.

First enable of sharing writes `assetindex=1` **in this wallet’s data
directory** and asks for a restart (reindex) so `listaddressesbyasset`
can find each guest’s current root address. That is opt-in. It is
**not** in the packaged zip. Do not add it to the seed. Existing roots
stay valid. Consensus is unchanged.

## Security notes

Honest write-up: [SECURITY.md](SECURITY.md). This is not hacker-proof.

- **Sybil / custom wallet:** Layer 1 is Sign in with X on the official
  app (`users/me.verified`). Layer 2 (main/test): the seed looks up the
  handle on X (`GET /2/users/by/username`). No live blue check → no
  stamp. Every height ≥ 1 coinbase must include `XVA1` stamps for the
  committed `XHB1` set; peers check the baked attestor key. A modified
  binary cannot invent eligibility. Only the **baked seed** may produce
  main/test blocks (`XSD1` signature). The seed has no Sign-in
  (`xattestor.key` + X bearer + listen). User Sign-in notifies that
  seed. Residual: a bot can wear a **real** verified handle. The invite
  list is still not a lottery gate. Regular send/receive still works
  without Sign-in; lottery XFER does not.
- **xhb:** gossip is compact-signed by the payout key. A live handle cannot
  be rebound to another script. A listed userid alone cannot authorize a
  different handle. Residual: first-seen after restart unless you pin a
  payout; eclipse of a node that only talks to attacker peers.
- **Unsigned-in wallets:** Send and receive work without Sign in with X
  (`sendrawtransaction` included). Claiming the free root needs a session.
  Before block 149,624, lottery additionally requires the session to be
  **X Verified** (blue check). Before block 149,624, unverified means
  zero chance. From block 149,624, an unverified account at least 30 days
  old with at least 10 followers can join, and `registeractivenode` accepts
  that session. The invite list is not a lottery gate.
- Clock skew can delay a slot; height still maps 1:1 (`slot = genesisSlot + h`).
  You cannot skip or double-pay a height on one chain. MAIN catch-up is
  latched to one block per wall-clock minute. `generatetoaddress` is
  regtest-only so RPC cannot burst-mint on main/test.
- **Host/guest share** is a wallet send after a mature lottery coinbase
  (Light: Home; Heavy: **Rewards → Lottery share**). It does not change
  the hat or coinbase. Guests never enter the active set. A recoded
  host can skip the send. Opt-in `assetindex=1` is this datadir only,
  not the zip.
- Empty committed set ⇒ invalid coinbase (no unpaid extra outputs).

Treat the lottery as specified here; do not reintroduce PoW as the production path.
