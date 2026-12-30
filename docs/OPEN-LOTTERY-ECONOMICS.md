# Opening the X Coin lottery

Design note only. It does not change consensus, chain parameters, validation,
the lottery producer, or peer-to-peer code. Figures are from the code,
cited as `file:line`, or from applying that code’s subsidy formula to the
interval below. The live tip was not read. The height and the halving date
are the slot clock in the chain settings: genesis time plus one block per
minute.

The community vote on this two-year halving passed: **92% yes, 8% no**.
These are the rules that passed.

## The rules that passed

The block prize stays **5,000 XFER**. It never goes up.

It is cut in half every **1,051,200** blocks. That is two years of
one-minute blocks (`730 × 1,440`). The cut is by block height. The first
cut is height **1,051,200**. On the slot clock that height is
**2028-09-11 07:16 UTC**.

Using the same right-shift the code uses today, that clock mints
**10,511,994,999.863344 XFER** in total, about **10.512 billion**,
including coins already created. The interval in the code today is
2,100,000 blocks and mints **20,999,994,999.727 XFER**
(`src/amount.h:22`).

Each halving adds one winner. The block prize is split evenly across
them. One account can win at most one seat in a block.

Any X account that is at least 30 days old and has at least 10 followers
can sit. One seat per account. Every seated account has the same chance
to win.

A verified account that qualifies always gets a seat. There is no limit
on how many verified accounts sit. Unverified accounts fill at most one
quarter of the seats. When those seats are full, the unverified account
who has held a seat the longest is replaced, but only after they have
held it for at least one hour (60 blocks). The replaced account goes to
the back of the line.

A verified winner is paid their whole share. An unverified winner is paid
**25%**. **65%** is burned (never created). **10%** goes to a verified
winner in that block. If the block has no verified winner, the 10% rolls
forward, accumulating, until a block in which a verified account wins.
That winner, or those winners if there are several, receive the whole
amount that has rolled.

When the unverified quarter is full, unverified accounts win **25%** of
the seats and **16.25%** of each block is burned.

Rollout: testnet first. Then one mainnet activation height, announced at
least two weeks (20,160 blocks) ahead, and that height must be **before
1,051,200**.

## Numbers from the chain settings

| Fact | Value | Where |
| --- | --- | --- |
| Unit | 1 XFER = 100,000,000 xferons | `src/amount.h:15` |
| Starting subsidy | `(5000 * COIN) >> halvings`. Height below 1 pays 0. Shift of 64 or more pays 0 | `src/validation.cpp:1354` |
| `halvings` today | `height / nSubsidyHalvingInterval` | `src/validation.cpp:1363` |
| Interval today, main and test | **2,100,000** | `src/chainparams.cpp:138`, `src/chainparams.cpp:305` |
| Interval today, regtest | 150 | `src/chainparams.cpp:526` |
| Voted interval | **1,051,200**. Not in the code yet | this vote |
| Winner count today | `1 + floor(height / interval)`, clamped at 1,024 | `src/lottery.cpp:1350` |
| Lifetime on today’s interval | 20,999,994,999.727 XFER | `src/amount.h:22` |
| `MAX_MONEY` | 21,000,000,000 XFER. A validity cap, not the minted total | `src/amount.h:25` |
| Genesis | `1789197360` = 2026-09-12 07:16:00 UTC. Height `h` is that minute plus `h` | `src/chainparams.cpp:208`, `src/lottery.cpp:1300` |
| Slot length | 60 seconds | `src/lottery.h:58` |
| Genesis coins | Not added to the spendable set | `src/validation.cpp:2462` |
| Seat list today | Parser rejects more than **1,024** ids | `src/lottery.cpp:1498` |
| One live handle | A second live heartbeat for the same handle is refused | `src/lottery.cpp:1104` |
| Even split | Leftover xferons go to the first winners | `src/lottery.cpp:1421` |
| Full-subsidy check | Paying less than the subsidy is rejected today | `src/lottery.cpp:1652` |

`5000 * COIN` is 500,000,000,000 xferons. The 39th shift is the first that
is 0. There are 39 paid eras (shifts 0 through 38). Shortening the
interval does not add cuts. It brings each cut forward. The sum with
interval 1,051,200, height 0 unpaid, is **10,511,994,999.863344 XFER**.
`1,051,200 × 5,000 × 2` would be 10,512,000,000. The difference is the
unpaid genesis block (5,000 XFER) and **0.136656 XFER** of shift dust.

## First halving, from the slot height

As of **2026-12-12 06:28:00 UTC**, the slot clock says:

```
height = floor((1,797,056,880 − 1,789,197,360) / 60) = 130,992
```

`1,797,056,880` is that UTC time. `1,789,197,360` is genesis
(`src/chainparams.cpp:208`). Division by 60 is the slot length
(`src/lottery.h:58`).

That height is still before the first cut, so every paid block so far is
5,000 XFER:

```
130,992 × 5,000 = 654,960,000 XFER
```

That is **6.23%** of the 10,511,994,999.863344 lifetime. About **3.1%** of
the 21 billion lifetime in the code today.

Blocks left until the first halving:

```
1,051,200 − 130,992 = 920,208 blocks
920,208 / 1,440 = 639.03 days
```

Adding those minutes to 2026-12-12 06:28 UTC lands on
**2028-09-11 07:16 UTC**, which is also genesis plus 1,051,200 minutes.
That is the approximate date. It assumes the chain has produced one block
per minute since genesis. **Unverified:** a live tip was not read. If the
chain is behind that slot, fewer coins exist today, and the wall clock
when height 1,051,200 is produced is later. The block’s own time is still
that slot (`src/lottery.cpp:1300`).

The prize on the blocks between here and 1,051,200 stays 5,000 XFER. The
activation height has to fall in that range. After 1,051,200 the code, if
it has not switched, still pays 5,000, and those extra 2,500 XFER per
block cannot be clawed back.

The code’s own first halving stays at height **2,100,000**
(about 2030-09-09 15:16 UTC on this clock): 2,500 XFER and 2 winners.
`2 × 1,051,200 = 2,102,400`, so 2,400 blocks later this vote pays
**1,250 XFER** to **3** winners while the unforked code is still on
2,500 and 2 winners.

| Height | Code today | Voted rules, after activation |
| --- | --- | --- |
| 130,992 | 5,000 XFER, 1 winner | same. The prize is not raised |
| 1,051,200 | 5,000 XFER, 1 winner | **2,500 XFER, 2 winners** |
| 2,100,000 | 2,500 XFER, 2 winners | 2,500 XFER, 2 winners |
| 2,102,400 | 2,500 XFER, 2 winners | **1,250 XFER, 3 winners** |
| 40,996,800 | subsidy 0.00953674 XFER (19 halvings) | **0.00000000** |

## Winners

`winners = 1 + floor(height / 1,051,200)`.

If fewer accounts are seated than that, the prize is split across the
accounts that are seated. One account, one share. Leftover xferons follow
`SplitReward` (`src/lottery.cpp:1421`).

| Halving | First height | Subsidy (XFER) | Winners | Each, before the 25/65/10 cut | Slot time if no minute was missed |
| --- | ---: | ---: | ---: | ---: | --- |
| 0 | 1 | 5,000 | 1 | 5,000 | 2026-09-12 07:16 |
| 1 | 1,051,200 | 2,500 | 2 | 1,250 | 2028-09-11 07:16 |
| 2 | 2,102,400 | 1,250 | 3 | 416.66666666 | 2030-09-11 07:16 |
| 3 | 3,153,600 | 625 | 4 | 156.25 | 2032-09-10 07:16 |
| 4 | 4,204,800 | 312.5 | 5 | 62.5 | 2034-09-10 07:16 |
| 5 | 5,256,000 | 156.25 | 6 | 26.04166666 | 2036-09-09 07:16 |

The dates move off 12 September because 730 days is not two calendar years
once a leap day falls in between. The height does not move.

The subsidy is **0.00000000 XFER** at height **40,996,800**
(2104-08-24 07:16 UTC). The block before it pays **0.00000001 XFER**
(1 xferon), which is `5000 * COIN >> 38`. The code forces 0 only when the
shift count reaches 64 (`src/validation.cpp:1365`). This amount is already
0 on the 39th shift. The code’s winner clamp at 1,024
(`src/lottery.cpp:1357`) is not reached while the subsidy is still above
zero: the 39th halving is winner 40, and the prize is already 0.

## Supply

Coins created from height 1 through the last block before each cut.
Percents use **10,511,994,999.863344**. This table is before the burn.

| After | Last height | Subsidy | Winners | Supply (XFER) | % of 10.512 billion |
| --- | ---: | ---: | ---: | ---: | ---: |
| 2 years (1st cut is next) | 1,051,199 | 5,000 | 1 | 5,255,995,000 | 49.999976% |
| 4 years | 2,102,399 | 2,500 | 2 | 7,883,995,000 | 74.999988% |
| 6 years | 3,153,599 | 1,250 | 3 | 9,197,995,000 | 87.499994% |
| 8 years | 4,204,799 | 625 | 4 | 9,854,995,000 | 93.749997% |
| 10 years | 5,255,999 | 312.5 | 5 | 10,183,495,000 | 96.874999% |
| 20 years | 10,511,999 | 9.765625 | 10 | 10,501,729,375 | 99.902344% |
| End | 40,996,800 | 0.00000000 | — | 10,511,994,999.863344 | 100% |

```mermaid
xychart-beta
    title "Supply before burn, billion XFER"
    x-axis "years" [0, 2, 4, 6, 8, 10, 20]
    y-axis "billion XFER" 0 --> 11
    line "two-year halving" [0, 5.256, 7.884, 9.198, 9.855, 10.183, 10.502]
```

## Burn when a quarter of the seats are unverified

The draw is uniform. Unverified seats are at most one quarter of the
seats, so they win at most **25%** of the time. They win exactly 25% when
that quarter is full. They win less when it is not full.

Burned fraction of the block = `0.65 × unverified share of seats`.

At a full quarter that is `0.65 × 0.25 = 0.1625`, so **16.25%** of each
block is burned. About 16%, as the vote described.

On a 5,000 XFER block, expected amounts when the quarter is full:

| | XFER per block |
| --- | ---: |
| Burned | 812.5 |
| Paid to unverified winners now (25% of their wins) | 312.5 |
| Rolled 10%, paid when a verified account wins | 125 |
| Paid to verified winners for their own wins | 3,750 |
| Created in total (paid now or rolled) | 4,187.5 |

Over the whole clock, if every block had a full quarter:

| | XFER |
| --- | ---: |
| Gross, no unverified wins | 10,511,994,999.863344 |
| Created | 8,803,795,812.385551 |
| Burned | 1,708,199,187.477793 |

The 654,960,000 XFER already created were paid in full. This burn does
not reach backward. If it had, the difference on that estimate would be
`0.65 × 0.25 × 654,960,000` = **106,181,000 XFER**.

## The 10%

For an unverified share of `S` xferons:

- paid now = `floor(S / 4)`
- rolled or paid to a verified winner = `floor(S / 10)`
- burned = the rest of `S` (65%, plus any xferon the floors drop)

If the block has a verified winner, that 10% is paid in the block. If it
has several verified winners, they split it evenly. Remainder xferons go
to the earliest of them in draw order.

If the block has no verified winner, the 10% is not paid. It is added to
a pot. The next block adds its own 10% if it also has no verified winner.
The first later block in which a verified account wins pays the **whole**
pot to that winner, or splits it evenly across the verified winners in
that block. The pot is then zero.

Every node agrees because `pot_out` is an integer in the coinbase, inside
the seed-signed commitment. This block’s `pot_in` is the parent block’s
`pot_out`. The activation block starts from 0. A block whose pot or whose
payouts disagree with the parent is invalid.

```
pot_available = pot_in + this block's floor(S / 10) amounts
```

- At least one verified winner: they are paid `pot_available`, and
  `pot_out = 0`.
- No verified winner: `pot_out = pot_available`, and unverified winners
  still receive only their 25%.

## Seats and the line

Eligible means an X account at least 30 days old with at least 10
followers, one seat. The seed checks age and followers before it stamps
the account. The lookup in the code today asks only for
`verified,verified_type` (`src/xlookup.cpp:236`). **Unverified:** whether
that API access can also read age and follower count was not checked.
Peers check the stamp, not X.

Among eligible accounts:

- Every verified account is seated. No cap.
- Unverified seated accounts satisfy `unverified_seated × 4 ≤ total_seated`.
- One id, one seat (`src/lottery.cpp:1104` already keeps one live handle).

When the unverified quarter is full, at most one unverified seat changes
hands in a block. It changes hands only if that account’s
`height − seated_at_height` is at least 60, and no other seated unverified
account has an earlier `seated_at_height` (a tie goes to the smaller id).
That is the longest hold. The account that takes the seat is the one at
the front of the line, or the new eligible account if the line is empty.
The account that was replaced is placed at the back of the line.

`seated_at_height` and the line position are fields in the seat record
committed in the block, under the seed signature. They are not a private
queue. Every node checks the new block against the parent block’s record.

The list in a block today cannot exceed 1,024 ids
(`src/lottery.cpp:1498`). A verified account past that count would be
blocked, which breaks the vote. This upgrade removes those 1,024 checks
(`src/lottery.cpp:843`, `src/lottery.cpp:879`, `src/lottery.cpp:919`,
`src/lottery.cpp:1498`). The coinbase commits a Merkle root of the ordered
seats (and the pot). The seats themselves ride in the coinbase witness, in
pushes of at most 520 bytes (`src/script/script.h:26`). Witness bytes weigh
1, not 4 (`src/consensus/consensus.h:29`). Block weight today is 8,000,000
(`src/consensus/consensus.h:19`). The same upgrade raises it to
**32,000,000** so a full stamp, about 120 bytes a seat, can cover on the
order of 200,000 seats and still leave room for ordinary transactions.
There is still no count cap on verified accounts. A block that drops a
verified account to stay small is not valid. Ten thousand seats is about
1.2 MB of witness per block. The cost that matters at the top of that
budget is download size, not the hash of the tree.

## Rollout

1. This note. No parameter changes.
2. Testnet first, with a low activation height, so a halving and a rolled
   10% payout can be watched. Regtest already halves every 150 blocks
   (`src/chainparams.cpp:526`). Testnet’s interval in the code is still
   2,100,000 (`src/chainparams.cpp:305`).
3. Ship wallets that enforce the new rules only at and after the
   activation height.
4. Announce the mainnet height at least **20,160** blocks (two weeks)
   ahead. It must be **before 1,051,200**. From the slot height 130,992
   on 2026-12-12, that window is open. It closes at the first halving.
5. Only at that height does the seed start seating ordinary accounts that
   pass the 30-day and 10-follower bar. Doing it earlier pays them the
   full 5,000, because peers accept a list the seed signed
   (`src/lottery.cpp:1611`).

Before the activation height, today’s checks stay, including “the coinbase
covers the full subsidy” (`src/lottery.cpp:1652`). The burn, the pot, the
new interval, the extra winner each halving, and the seat rules are one
consensus change. They turn on together.

## What was not read from a live chain

- The tip. **130,992** and **654,960,000 XFER** are the slot clock at
  2026-12-12 06:28:00 UTC, from genesis and the 60-second slot. They are
  not a node query.
- Whether the seed’s X API access returns account age and follower count.
- How full the unverified quarter will be. **25%** of wins and **16.25%**
  burned are what a full quarter does. A thinner quarter burns less.
- Fee volume. Fees stay on the first winner (`src/lottery.cpp:1543`) and
  are not part of the 25/65/10 split. They are not new supply.
