# Opening the X Coin lottery

Design note only. It does not change consensus, chain parameters, validation,
the lottery producer, or peer-to-peer code. Figures taken from the code are
cited as `file:line`. Tables apply that code’s subsidy formula
(`(5000 * COIN) >> halvings`, `src/validation.cpp:1368`) to a new interval.
Anything that could not be checked against a live chain or against X’s API
is marked **Unverified**.

**This is a consensus change.** It needs the owner’s explicit go before any
code is written. Agreeing this note is not that go.

This revision is the 8 December decision. It replaces the one-year clock
(interval 525,600, about 5.26 billion XFER) in the previous draft of this
file. The block prize stays **5,000 XFER**. It is not raised.

## The plan, in plain language

Cut the block prize in half every **two years of blocks**: every
**1,051,200** blocks, by height, not by the wall clock. 1,051,200 minutes
is 730 days. The first cut is block **1,051,200**, **2028-09-11 07:16 UTC**
if no minute was missed. Until that block the prize stays 5,000 XFER, which
is what it is today.

That clock mints **10,511,994,999.863344 XFER** over the life of the chain,
including coins already created (about **10.512 billion**). The code as
written, left alone, mints **20,999,994,999.727 XFER**
(`src/amount.h:22`).

Each halving adds one winner. The prize is split evenly.
`winners = min(1 + halvings, 8, eligible accounts)`. The cap is **8**,
explained below. One account wins at most one seat in a block.

Every seated account has the **same** chance to win. Verified and
unverified are not weighted. The difference is who may sit, and what a
win pays.

A verified winner is paid their whole share. An unverified winner is paid
**25%** of their share. **65%** of that share is destroyed by never creating
it. **10%** goes to the verified winners in the same block if there are
any. If there are none, that 10% is added to a pot and carried to the next
block, and the next, until a block has a verified winner. That block’s
verified winners receive the **whole** pot, split evenly if there are
several.

Every online verified account gets a seat. Verified accounts are not
capped. Unverified seats are at most one quarter of the seats in the
block. The block’s list of 1,024 (`src/lottery.cpp:1498`) is too small for
that and has to be replaced in this same upgrade. The mechanism is a
Merkle root in the coinbase plus the leaf list in the coinbase witness,
and a higher block-weight ceiling, described below.

When the unverified seats are full, a new eligible account takes the seat
of the one who has sat the longest, and that person goes to the back of
the line. A seat cannot be taken until it has been held for **60 blocks**
(about an hour). The seed still requires an unverified account to be at
least 30 days old and to have at least 10 followers. One account, one seat.

Rollout stays: testnet first, then a mainnet switch-on block announced at
least 14 days (20,160 blocks) ahead. That block has to be **before
1,051,200**. After that height the first cut has already been missed and
those blocks have been minted at 5,000 XFER.

**Unverified:** nobody read a live tip for this note.

## Facts the numbers are built on

The interval in the code is not 1,051,200. Lottery code receives whatever
`nSubsidyHalvingInterval` the chain parameters pass in.

| Fact | Value | Where |
| --- | --- | --- |
| Unit | 1 XFER = 100,000,000 xferons | `src/amount.h:15` |
| Block subsidy | 0 below height 1. Else `(5000 * COIN) >> halvings`, and 0 if `halvings >= 64` | `src/validation.cpp:1354` |
| `halvings` today | `height / nSubsidyHalvingInterval` | `src/validation.cpp:1363` |
| Interval today, main and test | **2,100,000** | `src/chainparams.cpp:138`, `src/chainparams.cpp:305` |
| Interval today, regtest | 150 | `src/chainparams.cpp:526` |
| Proposed interval | **1,051,200**. Not in the code | this note |
| Winner count today | `1 + floor(height / interval)`, clamped so the count stops at 1,024 | `src/lottery.cpp:1350` |
| Spendable lifetime, code as written | 20,999,994,999.727 XFER | `src/amount.h:22` |
| Sanity cap `MAX_MONEY` | 21,000,000,000 XFER. Not the minted total | `src/amount.h:25` |
| Genesis, mainnet | `1789197360` = 2026-09-12 07:16:00 UTC. Height `h` is that minute plus `h` | `src/chainparams.cpp:208`, `src/lottery.cpp:1300` |
| Genesis coins | Not added to the spendable set | `src/validation.cpp:2462` |
| Seat list in a block | Parser rejects more than **1,024** ids | `src/lottery.cpp:1498` (also `src/lottery.cpp:843`, `src/lottery.cpp:879`, `src/lottery.cpp:919`) |
| Block weight ceiling | 8,000,000 after RIP2 | `src/consensus/consensus.h:19` |
| Largest script push | 520 bytes | `src/script/script.h:26` |
| Who writes main/test blocks | The seed only | `src/lottery.cpp:672` |
| One live handle in memory | A second live heartbeat for the same handle is refused | `src/lottery.cpp:1104` |
| Full-subsidy check | A coinbase that pays less than the subsidy is rejected | `src/lottery.cpp:1652` |

`5000 * COIN` is 500,000,000,000 xferons. Shift 39 is the first shift that
yields 0. There are 39 paid eras (shifts 0 through 38) on any interval.
A shorter interval does not add cuts. It makes each cut come sooner.
Recomputing the code’s own sum (interval 2,100,000, height 0 unpaid)
matches `src/amount.h:22`. The same sum with interval 1,051,200 is
**10,511,994,999.863344 XFER**. A clean `1,051,200 × 5,000 × 2` would be
10,512,000,000. The gap is the unpaid genesis block (5,000 XFER) plus
**0.136656 XFER** of right-shift dust.

## The two-year clock

A chain year is 525,600 blocks (365 days of one block a minute). A halving
era is two chain years, **1,051,200** blocks. Era `e` is
`floor(height / 1,051,200) = e`. Year 1 starts at height 1. Era 0 therefore
has 1,051,199 paid blocks, and every later era has 1,051,200.

`winners = min(1 + e, 8, number of eligible seated accounts)`.
The block subsidy is split evenly across that many winners. Leftover
xferons go to the first winners in draw order, which is what
`SplitReward` already does (`src/lottery.cpp:1421`).

| Era | First height | Subsidy (XFER) | Winners before the eligible-account min | Each, before the 25/10/65 cut | UTC of that height if no minute was missed |
| --- | ---: | ---: | ---: | ---: | --- |
| 0 | 1 | 5,000 | 1 | 5,000 | 2026-09-12 07:16 |
| 1 | 1,051,200 | 2,500 | 2 | 1,250 | **2028-09-11 07:16** |
| 2 | 2,102,400 | 1,250 | 3 | 416.66666666 (2 xferons left over) | 2030-09-11 07:16 |
| 3 | 3,153,600 | 625 | 4 | 156.25 | 2032-09-10 07:16 |
| 4 | 4,204,800 | 312.5 | 5 | 62.5 | 2034-09-10 07:16 |
| 5 | 5,256,000 | 156.25 | 6 | 26.04166666 (4 xferons left over) | 2036-09-09 07:16 |
| 6 | 6,307,200 | 78.125 | 7 | 11.16071428 (4 xferons left over) | 2038-09-09 07:16 |
| 7 | 7,358,400 | 39.0625 | 8 | 4.8828125 | 2040-09-08 07:16 |
| 8 and after | 8,409,600 | keeps halving | stays 8 | share keeps halving | 2042-09-08 07:16 is era 8 |
| 38 | 39,945,600 | 0.00000001 | 8 | 1 xferon to one winner, 0 to the others | — |
| 39 | 40,996,800 | **0.00000000** | — | — | **2104-08-24 07:16** |

The dates drift off the 12 September anniversary because 730 days is not
two calendar years once a leap day is in between. The height does not
drift.

**The reward reaches 0.00000000 XFER** (eight decimal places, which is one
xferon) at height **40,996,800**, the first block of chain year 79, on
**2104-08-24 07:16 UTC**. The block before it, height 40,996,799, the last
block of chain year 78, still pays **0.00000001 XFER** (1 xferon). That is
`5000 * COIN >> 38`. Shift 39 is 0 (`src/validation.cpp:1365` forces 0 only
at 64; this value is already 0 at 39).

### Cap of 8

`winners = min(1 + halvings, 8, eligible)`.

Eight is the last winner count at which an unverified seat’s 25% is still
at least 1 XFER. In era 7 the block pays 39.0625 XFER, eight ways is
4.8828125, and 25% of that is **1.220703125 XFER**. A ninth winner would
be era 8’s 19.53125 split nine ways, and 25% of that is about 0.54 XFER.
The code’s clamp at 1,024 (`src/lottery.cpp:1357`) is the encoding limit
on the old counter, not a prize floor. Eight is also far below any seat
list, so the economic cap binds first. Eligible accounts bind whenever
fewer people are seated than the era wants: the whole subsidy is then
split across those fewer winners, which is what the `min` says.

The cap does not stop later halvings. From era 8 the count stays 8 and
the share keeps falling. In era 9 it is 1.220703125 XFER. In era 10 it is
0.6103515625 XFER, under 1 XFER. The 1 xferon dust floor is the integer
split. Once the block subsidy itself is under 8 xferons, some of the eight
seats pay 0. That is era 36, near the end, not a reason to pick a smaller
cap now.

### Where this collides with the halving already in the code

Until the fork, the interval stays **2,100,000**. The code’s first cut is
height **2,100,000**: subsidy **2,500 XFER**, **2** winners.

`2 × 1,051,200 = 2,102,400`, which is 2,400 blocks after 2,100,000.
At height 2,100,000 the new clock is still era 1
(`floor(2,100,000 / 1,051,200) = 1`): also **2,500 XFER** and **2**
winners. The amounts match on that one block. They do not match before it,
and they stop matching at 2,102,400, where this plan pays **1,250** to
**3** winners and the code is still paying 2,500 to 2.

| Height | Code today, if no fork | This plan, if the fork is already active |
| --- | --- | --- |
| 124,880 (schedule estimate, 2026-12-08 00:36 UTC) | 5,000 XFER, 1 winner | same. The prize is not increased |
| 1,051,200 | 5,000 XFER, 1 winner | **2,500 XFER, 2 winners** |
| 2,100,000 | 2,500 XFER, 2 winners | 2,500 XFER, 2 winners |
| 2,102,400 | 2,500 XFER, 2 winners | **1,250 XFER, 3 winners** |
| 40,996,800 | 19 halvings in, subsidy 0.00953674 XFER, not zero | **0.00000000** |

**Conflict if the switch-on block is after 1,051,200.** Every missed block
from 1,051,200 through 2,102,399 is minted at 5,000 instead of 2,500, which
is **2,500 XFER too many** per block, and it cannot be clawed back.
Waiting all the way to the code’s own halving at 2,100,000 means
**2,622,000,000 XFER** already exist that this plan does not include
(1,048,800 missed blocks × 2,500). The 10.512 billion figure is then wrong.

A switch-on block at or before height 1,051,200 does not have this
problem. Both clocks pay 5,000 on every earlier block.

## Coins already created (estimate)

**Unverified.** Schedule height if every slot from genesis through
2026-12-08 00:36:00 UTC was filled:

```
height = floor((1,796,690,160 − 1,789,197,360) / 60) = 124,880
124,880 × 5,000 = 624,400,000 XFER
```

That is **5.94%** of the new 10,511,994,999.863344 lifetime, and about
3.0% of the code’s 21 billion lifetime. About **926,320** blocks remain
before height 1,051,200 (about 643 days). Those blocks are still 5,000
XFER. If the producer started late, the live height is lower. This note
did not read a tip.

## How much of the supply is out

Supply is coins created from height 1 through the last block of that
chain year (`year × 525,600 − 1`). The percent is that supply divided by
**10,511,994,999.863344**. This column is before the burn. The burn scales
it; it does not change which year the pile mostly finishes.

| Chain year | Last height | Block subsidy then | Winners | Supply (XFER) | % of lifetime |
| --- | ---: | ---: | ---: | ---: | ---: |
| 2 | 1,051,199 | 5,000 | 1 | 5,255,995,000 | 49.999976% |
| 4 | 2,102,399 | 2,500 | 2 | 7,883,995,000 | 74.999988% |
| 6 | 3,153,599 | 1,250 | 3 | 9,197,995,000 | 87.499994% |
| 8 | 4,204,799 | 625 | 4 | 9,854,995,000 | 93.749997% |
| 10 | 5,255,999 | 312.5 | 5 | 10,183,495,000 | 96.874999% |
| 20 | 10,511,999 | 9.765625 | 8 | 10,501,729,375 | 99.902344% |
| End (year 79 opens at 0) | 40,996,800 | 0.00000000 | — | 10,511,994,999.863344 | 100% |

By the end of year 4 three quarters of the new supply exists. By year 10
it is 96.87%. Year 20 is 99.90%. The first era alone, still at today’s
5,000 XFER, is half the lifetime.

```mermaid
xychart-beta
    title "Supply under the two-year clock, billion XFER, before burn"
    x-axis "chain year" [0, 2, 4, 6, 8, 10, 20]
    y-axis "billion XFER" 0 --> 11
    line "gross supply" [0, 5.256, 7.884, 9.198, 9.855, 10.183, 10.502]
```

## The 10% pot

Each winner’s share of the subsidy is `S` xferons. A verified winner is
paid `S`. For an unverified winner:

- paid now = `floor(S / 4)` (25%)
- snow = `floor(S / 10)` (10%, truncation toward zero)
- burned = `S − paid now − snow` (65%, plus any xferons the two floors dropped)

The burned amount is never created. It is not sent to an address.

**Same block.** If this block has one or more verified winners, the snow
from this block’s unverified winners is paid to those verified winners.
It does not wait.

**Roll.** If this block has no verified winner, that snow is not paid.
It is added to a pot. The next block reads the pot. If that block also
has no verified winner, its own snow is added too. This repeats, block
after block. The first later block that has a verified winner pays out
the **whole** accumulated pot (everything that was waiting, plus that
block’s own snow). The pot is then zero.

**Several verified winners.** They split that whole amount evenly, in
xferons. The remainder xferons go to the earliest verified winners in
draw order, the same remainder rule as `SplitReward`
(`src/lottery.cpp:1421`). One verified winner receives the whole amount.

**Where the balance lives, so every node agrees.** The coinbase of each
block commits `pot_out` as an integer count of xferons, inside the same
seed-signed commitment as the seat-list root (below). The parent block’s
`pot_out` is this block’s `pot_in`. There is no side file and no balance
kept only on the seed.

For the switch-on block, the parent has no pot field. `pot_in` is 0.

Let `snow_block` be the sum of `floor(S / 10)` over this block’s
unverified winners (0 if there are none).

```
pot_available = pot_in + snow_block
```

- If the block has at least one verified winner: those winners are paid
  `pot_available` on top of their own shares, split as above, and
  `pot_out = 0`.
- If the block has none: nobody is paid the pot, each unverified winner
  is still paid `floor(S / 4)`, and `pot_out = pot_available`.

A block whose committed `pot_out` or whose payouts disagree with this and
with the parent’s `pot_out` is invalid. Any node that has the parent block
can check it. An all-unverified block still pays 25% now, still burns 65%,
and still rolls each 10%. The pot does not pay an unverified winner.

If a minute produces no block, there is no new pot field. The next block
that does exist uses the last block’s `pot_out` as its `pot_in`.

Worked era-1 block, subsidy 2,500 XFER, two winners, one verified and one
unverified. Each share `S` = 1,250 XFER = 125,000,000,000 xferons.

| | XFER |
| --- | ---: |
| Verified winner, own share | 1,250 |
| Unverified winner, paid now | 312.5 |
| Snow, paid to the one verified winner in this block | 125 |
| Burned | 812.5 |
| Pot out | 0 |

If both winners are unverified and the pot coming in was 0: each is paid
312.5, snow carried forward is 250, burned is 1,625, and `pot_out` is 250
XFER. The next block that has a verified winner adds that 250 to whatever
snow that block itself produces, and its verified winners split the total.

Fees stay on the first winner (`src/lottery.cpp:1543`). The 25/10/65 cut
applies to the subsidy share. Fees are not new supply and are not in the
tables. **Unverified:** fee volume was not measured.

A constant unverified win rate scales the pile. It does not change the
percents in the table above, because this year’s new coins and last year’s
pile shrink by the same factor. The two-year cut is what makes the percent
of supply already out climb so fast. The burn is the bot tax inside the
10.512 billion gross.

Created fraction = `1 − 0.65 × (unverified share of winner seats)`. The
rolled 10% is still created. It is paid to a verified winner later. Only
the 65% is gone.

The draw is uniform. A winner seat is unverified exactly as often as
unverified accounts are a share of the seated list. There is no 10×
weight. That idea is withdrawn.

Unverified seats are at most one quarter of the seats. So the unverified
**win** rate is at most **25%**, and it equals 25% whenever that quarter
is full. It is lower when fewer unverified accounts are seated. It cannot
be 50% while the quarter cap holds, because a uniform draw cannot pick
unverified winners more often than their share of the seats.

| Unverified share of seats (and of wins) | Lifetime created (XFER) | Lifetime burned (XFER) | Share of gross burned |
| --- | ---: | ---: | ---: |
| 0% (no unverified seated) | 10,511,994,999.863344 | 0 | 0% |
| 25% (quarter full — the maximum) | 8,803,795,812.385551 | 1,708,199,187.477793 | 16.25% |

At a full quarter, each block destroys `0.65 × 0.25 = 16.25%` of its
subsidy. On today’s 5,000 XFER block that is **812.5 XFER** expected burn,
**312.5 XFER** expected pay to an unverified winner, and **125 XFER**
expected to roll until a verified winner. Over the whole clock the burn
is **1.708 billion XFER** and the created supply is **8.804 billion**,
against 10.512 billion with no unverified wins.

While there is one winner (until height 1,051,200), a full quarter means
one block in four is won by an unverified account. That block has no
verified winner, so its 10% rolls. The other three blocks pay a verified
winner the full 5,000, plus any pot that has been waiting.

Coins already created (the 624,400,000 estimate) were paid at 100%. The
table pretends the burn applied to them too. It did not. The gap at a
full quarter is `0.65 × 0.25 × 624,400,000` = **101,465,000 XFER**.

## Seats

Verified accounts are not capped. Every online verified account is seated.
Unverified seated accounts are at most **one quarter of the seated total**:
`unverified_seated × 4 ≤ total_seated`. If no verified account is seated,
that inequality allows no unverified seat either.

The old wording that limited unverified seats to one third of the verified
count, and to 256 of a 1,024 list, is withdrawn. It capped verified
accounts along with everyone else.

### Why 1,024 cannot stay

`ParseActiveSetCommitment` rejects a list longer than 1,024
(`src/lottery.cpp:1498`). A full list at that cap is
`8 + 1,024 × 20 = 20,488` bytes of ids, before stamps. A script push is
limited to **520** bytes (`src/script/script.h:26`), which is about **25**
ids in one push. Consensus block checking does not call `HasValidOps`
today, so a large coinbase push is not rejected by that 520-byte check,
but one push cannot be the way a large verified set is carried. Block
weight is 8,000,000 (`src/consensus/consensus.h:19`). Non-witness bytes
count four times (`WITNESS_SCALE_FACTOR` is 4,
`src/consensus/consensus.h:29`), so the whole block is about 2 MB of
ordinary bytes, or up to 8 MB if the bulk is witness.

A fixed higher cap (4,096, 8,192, and so on) still blocks a verified
account the day the count passes it. That fails the rule.

### Mechanism: Merkle root in the coinbase, leaves in the witness

This upgrade replaces the 1,024 id blob. It does not replace it with a
bigger hard cap.

1. Delete the `n > 1024` rejects (`src/lottery.cpp:843`,
   `src/lottery.cpp:879`, `src/lottery.cpp:919`, `src/lottery.cpp:1498`).
2. Coinbase `OP_RETURN`, magic `XHB2`, small enough to stay in one push:
   the 32-byte Merkle root of the ordered leaf list, the counts (verified
   seated, unverified seated, queued), and `pot_out`. The seed signature
   covers that root, the counts, the pot, the height, and the previous
   block hash, the way `XSD1` covers the id list today.
3. The leaves themselves ride in the **coinbase witness**, in pushes of
   at most 520 bytes. A leaf is the payout id (20 bytes), the handle, a
   class byte, a status byte (seated or queued), `seated_at_height`
   (4 bytes), `line_pos` (4 bytes), and the 65-byte class stamp. About
   **120 bytes** a leaf.
4. In the same fork, raise max block weight from 8,000,000 to
   **32,000,000**. Witness bytes weigh 1, so a 120-byte leaf costs 120
   weight. After leaving about 1,000,000 weight for ordinary transactions,
   the witness holds on the order of **200,000** leaves (seated plus
   queued).

There is no count cap on verified accounts. A block that omits a verified
account in order to stay under a count is not a valid construction. The
weight ceiling is physical, not a turn-taking rule for verified accounts.
If a block cannot fit every verified leaf and still pay its transactions,
that block is invalid. It does not become valid by dropping verified
people. 200,000 leaves is far above any online set this design is aimed
at. If that ceiling is ever approached, the next change is another weight
increase, and that increase is its own explicit go. It is not a license
to drop verified accounts in the meantime.

**Cost.** Every node hashes the Merkle tree once, `O(n)`, and checks one
stamp signature per leaf. Ten thousand accounts is about 1.2 MB of witness
and a few thousand signatures a minute, which is cheap next to verifying
ordinary transactions. Two hundred thousand accounts is about 24 MB every
minute. Bandwidth, not CPU, is the cost that matters. The draw is
recomputed from the leaves, so a node does not have to have seen the
heartbeats. A Merkle root without the leaves would not allow that
recompute, and is not the proposal.

The producer’s rule, which the chain can check on the bytes it is given:
every leaf has a valid stamp, no id is repeated, no verified account is
marked queued, and `unverified_seated × 4 ≤ total_seated`. The chain
cannot see a verified account the seed never included. Inclusion of every
online verified account is mandatory for the producer. Removing the 1,024
cap is what makes a long verified list valid. Detecting a seed that hides
one still depends on the seed’s signature being the attestation peers
already trust.

## The unverified line

Unverified seats, and only those, rotate when they are full.

A leaf that is queued is not a seat. It is not drawn. It does not count
toward the quarter. It is in the witness so every node sees the order.
`line_pos` and `seated_at_height` are inside the leaf, under the Merkle
root and the seed signature. They are not a private queue on the seed.

Checks against the parent block’s leaves. All of them are consensus:

1. One id, one leaf.
2. A verified leaf is seated, never queued. A verified account is not
   rotated off to make room for an unverified one. `seated_at_height` for
   a verified id that was already seated stays the parent’s value.
3. `unverified_seated × 4 ≤ total_seated`.
4. While unverified seats are **not** full, free seats are filled from
   the front of the line (lowest `line_pos`), then by new arrivals. Nobody
   is displaced.
5. When unverified seats **are** full, at most one occupied unverified
   seat changes hands in the block. It changes hands only if that
   occupant’s `nHeight − seated_at_height` is at least **60**, and no
   other seated unverified account in the parent has an earlier
   `seated_at_height`. A tie on height is broken by the smaller id. That
   is the one seated longest. A seat younger than 60 blocks cannot be
   taken.
6. The account that receives the seat is the one at the front of the line.
   If the line is empty, it is the new eligible account. If several new
   accounts arrive in the same block and the line is empty, the smallest
   id is seated and the others join the line in id order. The displaced
   account is placed at the **back** of the line (`line_pos` = one more
   than the highest `line_pos` after those arrivals), not removed.
7. A new id that was in neither the parent seats nor the parent line is
   appended at the back. It does not jump the line.
8. An id that stays seated keeps the parent’s `seated_at_height`. An id
   that sits down this block has `seated_at_height = nHeight`.

Sixty blocks is about an hour only while blocks are one minute apart. The
rule is the block count, so a catch-up streak does not shorten it in
height terms.

The 30-day age and the 10-follower minimum stay on the seed, before it
will stamp an unverified account. The lookup the code performs today asks
only for `verified,verified_type` (`src/xlookup.cpp:236`). Those two
fields would be new. **Unverified:** whether the seed’s X API access
returns account age and follower count was not checked. The chain checks
the stamp, not X.

The draw gives every seated account the same chance. Verified and
unverified are not weighted. Sampling is without replacement, so one
account wins at most once. A block mixes verified and unverified winners
only because both kinds of seats are in the list, in proportion to how
many seats each kind holds.

## What has to be a fork, and the order

One switch-on height. The new rules apply to that block and every block
after it. None of this ships until the owner explicitly says to build it.

- Interval 1,051,200 instead of 2,100,000. The current 5,000 XFER is
  unchanged on every earlier block.
- `winners = min(1 + halvings, 8, eligible)`, even split.
- Coinbase may create less than the gross subsidy. The missing amount is
  the burn. The pot is carried, not burned.
- `XHB2` Merkle root, counts, and `pot_out`, seed-signed. Leaves in the
  witness. The 1,024 cap is removed. Block weight ceiling 32,000,000.
- Seat rules: every committed verified account is seated, unverified seats
  at most one quarter, the rotation and the 60-block minimum, one id once.
- Class byte in the leaf so peers can apply the seat cap and the
  25/10/65 amounts. It is not a draw weight. The draw is uniform.
- Before the switch-on height, today’s checks stay, including “outputs
  cover the full subsidy” (`src/lottery.cpp:1652`).

Age and follower minimums can be raised later without a fork. The pay
math, the interval, the winner cap, the seat rules, the pot, and the
block-weight ceiling cannot.

Order:

1. This note. No parameter changes.
2. The owner’s explicit go, separately, before implementation.
3. Testnet first, with a low switch-on height so a halving and a pot
   payout can be watched. Regtest’s interval is 150
   (`src/chainparams.cpp:526`), which is where the arithmetic is tested.
   Testnet’s interval in the code is still 2,100,000
   (`src/chainparams.cpp:305`).
4. Ship wallets that enforce the new rules only at and after the
   switch-on height.
5. Announce the mainnet height at least 20,160 blocks ahead. It has to
   be **before 1,051,200**. On the 8 December estimate the tip is
   124,880, so the window is open. It closes on the schedule date
   2028-09-11.
6. At that height, and not before, the seed stamps ordinary accounts that
   pass the age and follower bar. Stamping them earlier pays them the
   full subsidy, because peers accept a list the seed signed
   (`src/lottery.cpp:1611`).

## What could not be verified

- The live tip. **624,400,000 XFER at height 124,880** is the schedule at
  2026-12-08 00:36:00 UTC if no slot was missed.
- Whether the seed’s X API access can read account age and follower
  counts.
- How many verified accounts will be online. The 200,000-leaf weight
  budget is an engineering ceiling, not a forecast.
- How full the unverified quarter will actually be. The 25% win rate and
  the 16.25% burn are what a full quarter does under a uniform draw. A
  thinner quarter burns less. Neither figure was measured.
- Fee volume, and any price or hosting cost. This note does not claim
  farming is unprofitable in money. An unverified win today would pay
  1,250 XFER (25% of 5,000). After the first cut it pays 312.5 XFER (25%
  of a 1,250 share).
