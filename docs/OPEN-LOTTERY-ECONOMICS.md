# Opening the X Coin lottery

Design note only. It does not change consensus, chain parameters, validation,
the lottery producer, or peer-to-peer code. Figures taken from the code are
cited as `file:line`. Tables apply that code’s subsidy formula to a new
interval. Anything that could not be checked against a live chain or against
X’s API is marked **Unverified**.

This revision is the 7 December decision. The goal is a **smaller supply**.
An earlier draft of this note used a two-year halving (interval 1,050,000,
about 10.50 billion XFER) and kept the winner count on the old four-year
clock. That draft is withdrawn. The schedule below replaces it.

## The plan, in plain language

Keep paying **5,000 XFER** a block through the first year. At block
**525,600**, and every 525,600 blocks after that, cut the block prize in
half. 525,600 blocks is one year of one block a minute, so the first cut
lands on the genesis anniversary if no minute was missed. The cut is by
**block height**, not by the wall clock. A leap day does not move it, and a
missed minute does not skip it.

That clock mints about **5.26 billion XFER** over the life of the chain,
including coins already created. The exact total from the same right-shift
the code uses today is **5,255,994,999.931672 XFER**. Today’s code, left
alone, mints **20,999,994,999.727 XFER**.

Year N of that clock has **N winners**. The block prize is split evenly.
One account can win at most one seat in a block. Year 5 pays **312.5 XFER**
a block, **62.5 XFER** to each of five winners, before the verified cut
below.

Each seat is drawn on its own, with a verified account counting ten times
an unverified one.

- A verified winner is paid their whole share.
- An unverified winner is paid **25%** of their share. **65%** of that
  share is destroyed by never creating it. **10%** is paid to the verified
  winners in the same block, split across them if there are several. If the
  block has no verified winner, that 10% waits and is paid to the next
  block that has one.
- If every winner in the block is unverified, each is paid 25% and each
  10% waits for a later block.

The same bot guards stay: 10× draw weight, one seat per X account,
unverified accounts at most a quarter of the seats in the block, and the
seed only admits an unverified account that is at least 30 days old and has
at least 10 followers.

**Activation has to land before height 525,600.** On the schedule estimate
below, that block is **2027-09-12 07:16 UTC**, and about **400,731** blocks
remain as of 2026-12-08. If the new rules turn on after 525,600, the
anniversary cut is already missed, those blocks have been minted at 5,000
XFER, and the 5.26 billion cap is no longer the cap. The code’s own first
halving is a different event: height **2,100,000**, still paying **2,500**
to **2** winners. On this new clock that same height is year 4 and pays
**625** to **4** winners. The fork has to replace the 2,100,000 rule before
the anniversary, or the chain follows the code through the cut this plan
is for.

Do not open ordinary X accounts into the drawing before that activation
block. Today the chain checks that the seed signed the winner list. It does
not itself look up the blue check. Stamping ordinary accounts while the
prize is still “pay the whole subsidy, equally” pays them in full.

Rollout: testnet first, then a mainnet activation height at least 14 days
of blocks (20,160) after the software ships, and strictly before 525,600.
From the 8 December estimate, 14 days of notice is about height 145,029,
which is still inside the window.

**Unverified:** nobody read a live tip for this note.

## Facts the new numbers are built on

The proposal does not invent a new prize unit. It changes how often the
existing right-shift runs, and it changes who is paid.

| Fact | Value | Where |
| --- | --- | --- |
| Unit | 1 XFER = 100,000,000 xferons | `src/amount.h:12`, `src/amount.h:15` |
| Block subsidy | 0 below height 1. Else `(5000 * COIN) >> halvings`, and 0 if `halvings >= 64` | `src/validation.cpp:1354` |
| What `halvings` is today | `height / nSubsidyHalvingInterval` (integer division) | `src/validation.cpp:1363` |
| Interval in the code, main and test | **2,100,000** blocks (comment: about 4 years) | `src/chainparams.cpp:138`, `src/chainparams.cpp:305` |
| Interval in the code, regtest | 150 blocks | `src/chainparams.cpp:526` |
| Proposed interval | **525,600** blocks. Not in the code. 2,100,000 / 525,600 is 3.996, not an integer | this note |
| Winner count today | `1 + floor(height / interval)`, using the **same** interval as the subsidy, clamped so the count stops at 1,024 | `src/lottery.cpp:1350`, `src/lottery.cpp:1357` |
| Spendable lifetime, code as written | 20,999,994,999.727 XFER | `src/amount.h:21` |
| Sanity cap `MAX_MONEY` | 21,000,000,000 XFER. A validity check, not the minted total | `src/amount.h:25` |
| Genesis time, mainnet | `1789197360` = 2026-09-12 07:16:00 UTC. Height `h` is that minute plus `h` | `src/chainparams.cpp:208`, `src/lottery.cpp:1300` |
| Genesis coins | Serialized as 5,000 XFER and not added to the spendable set | `src/chainparams.cpp:208`, `src/validation.cpp:2462` |
| Seat list in a block | At most **1,024** ids. The parser rejects a longer list | `src/lottery.cpp:1498` |
| In-memory heartbeats | Oldest dropped after **4,096** | `src/lottery.h:65` |
| Who writes main/test blocks | The seed only | `src/lottery.cpp:672` |
| One live handle | A second heartbeat for a handle that is still live is refused | `src/lottery.cpp:1104` |
| Draw today | One uniform sample, without putting an id back | `src/lottery.cpp:1394` |
| Full-subsidy check | Outputs must cover the subsidy and match an even split. A smaller payout is rejected | `src/lottery.cpp:1652` |

`5000 * COIN` is 500,000,000,000 xferons. Shift 39 is the first shift that
yields 0. There are 39 paid eras (shifts 0 through 38) on any interval.
Shortening the interval does not add eras. It makes each era 525,600 blocks
long instead of 2,100,000.

Recomputing the code’s own sum (interval 2,100,000, height 0 unpaid, eras 0
through 38) matches `src/amount.h:22`: **20,999,994,999.727 XFER**. The same
sum with interval 525,600 is **5,255,994,999.931672 XFER**. A clean
525,600 × 5,000 × 2 would be 5,256,000,000. The difference is the unpaid
genesis block (5,000 XFER) plus **0.068328 XFER** of right-shift dust.

## The one-year clock, against the clock in the code

Chain year N is heights `(N−1) × 525,600` through `N × 525,600 − 1`.
Year 1 starts at height 1, because height 0 pays nothing, so year 1 has
525,599 paid blocks and every later year has 525,600. The halving block
that opens year N+1 is height `N × 525,600`.

`halvings = floor(height / 525,600)` after activation.
Subsidy = `(5000 * COIN) >> halvings`.
Winners in year N = N, before the cap in the next section.

| Chain year | First height | Block subsidy (XFER) | Winners | Each winner, before the 25/10/65 cut | UTC of that first height, if no minute was missed |
| --- | ---: | ---: | ---: | ---: | --- |
| 1 | 1 | 5,000 | 1 | 5,000 | 2026-09-12 07:16 (genesis; height 1 is one minute later) |
| 2 | 525,600 | 2,500 | 2 | 1,250 | **2027-09-12 07:16** |
| 3 | 1,051,200 | 1,250 | 3 | 416.66666666 (2 xferons left over) | 2028-09-11 07:16 |
| 4 | 1,576,800 | 625 | 4 | 156.25 | 2029-09-11 07:16 |
| **5** | **2,102,400** | **312.5** | **5** | **62.5** | **2030-09-11 07:16** |
| 6 | 2,628,000 | 156.25 | 6 | 26.04166667 (4 xferons left over) | 2031-09-11 07:16 |
| 7 | 3,153,600 | 78.125 | 7 | 11.16071429 (4 xferons left over) | 2032-09-10 07:16 |
| 8 | 3,679,200 | 39.0625 | 8 | 4.8828125 | 2033-09-10 07:16 |
| 9 | 4,204,800 | 19.53125 | 9 | 2.17013889 (8 xferons left over) | 2034-09-10 07:16 |
| 10 | 4,730,400 | 9.765625 | 10 | 0.9765625 | 2035-09-10 07:16 |
| 39 | 19,972,800 | 0.00000001 (1 xferon) | 39 | 0 to most seats; 1 xferon to one seat | — |
| 40 | 20,498,400 | 0 | — | — | 2065-09-02 07:16 is height 20,498,400, the first zero block |

The year-3 and later dates drift off the 12 September anniversary because
525,600 minutes is 365 days and 2028 is a leap year. The height does not
drift. That is what “use block height, not wall-clock time” means.

**Year-five reward.** The first year-five block is height **2,102,400**.
The block pays **312.5 XFER**. Five winners get **62.5 XFER** each before
the verified cut. A verified winner keeps 62.5. An unverified winner is
paid **15.625** now, **6.25** goes to verified winners (this block, or the
next block that has one), and **40.625** is never created. Leftover
xferons on an even split are 0 in year 5, so this one divides exactly.

### Where that collides with the halving already in the code

Until the fork, `GetBlockSubsidy` still divides by **2,100,000**. The first
time the code cuts the prize is height **2,100,000** (about 2030-09-09
15:16 UTC on this schedule): subsidy **2,500 XFER**, **2** winners
(`src/chainparams.cpp:138`, `src/lottery.cpp:1350`).

Height 2,100,000 is **not** a multiple of 525,600.
`525,600 × 4 = 2,102,400`, which is 2,400 blocks (40 hours) later.
At height 2,100,000 the new clock is still year 4: `floor(2,100,000 / 525,600) = 3`,
subsidy **625 XFER**, **4** winners. Year 5, the 312.5 XFER block, starts
at 2,102,400.

| Height | Code today, if no fork | This plan, if the fork is already active |
| --- | --- | --- |
| 124,869 (schedule estimate, 2026-12-08) | 5,000 XFER, 1 winner | same, still year 1 |
| 525,600 | 5,000 XFER, 1 winner | **2,500 XFER, 2 winners** |
| 1,051,200 | 5,000 XFER, 1 winner | 1,250 XFER, 3 winners |
| 1,576,800 | 5,000 XFER, 1 winner | 625 XFER, 4 winners |
| 2,100,000 | **2,500 XFER, 2 winners** (the code’s first halving) | 625 XFER, 4 winners |
| 2,102,400 | 2,500 XFER, 2 winners | **312.5 XFER, 5 winners** (year 5) |
| 20,498,400 | still in an early era of the 2,100,000 clock (subsidy has halved 9 times by then, not 39) | 0 |

**Conflict if activation is after 525,600.** Blocks from 525,600 up to the
block before activation are already minted at the code’s amount. They
cannot be clawed back. Each missed block in the first missed year
(525,600 through 1,051,199) creates **2,500 XFER too many** (5,000 instead
of 2,500). Missing every anniversary all the way to the code’s halving at
2,100,000 creates about **5,574,000,000 XFER** that this plan does not
include: the code would have minted 10,499,995,000 XFER through height
2,099,999, and this plan would have minted 4,925,995,000. The 5.26 billion
figure is then already behind the chain.

Activation at or before height 525,600 does not have this problem. Both
clocks pay 5,000 XFER on every block before that height, so coins already
created sit inside the new total rather than on top of it.

## Coins already created (estimate)

**Unverified.** Schedule height if every slot from genesis through
2026-12-08 00:25:00 UTC was filled:

```
height = floor((1,796,689,500 − 1,789,197,360) / 60) = 124,869
```

That height is still in year 1 on both clocks, so:

```
124,869 × 5,000 = 624,345,000 XFER
```

That is **11.88%** of the new 5,255,994,999.931672 lifetime, and about
3.0% of the code’s 21 billion lifetime. About **400,731** blocks remain
before height 525,600 (about 278 days). The next 400,730 paid blocks are
still 5,000 XFER. Height 525,600 is the first 2,500 XFER block, and only
if the fork is active by then.

If the producer started late, the live height is lower and fewer coins
exist. This note did not read a tip.

## Winners, seats, and the dust floor

Year N asks for N winners. Three ceilings already exist, and a fourth is
proposed.

| Ceiling | What it is | Where |
| --- | --- | --- |
| Eligible accounts | The draw cannot return more winners than accounts in the list. Today, if the list is smaller than the winner count, **everyone wins and they split the whole subsidy** | `src/lottery.cpp:1394`, `src/lottery.cpp:1421` |
| Seats in the block | The committed list cannot exceed **1,024** accounts | `src/lottery.cpp:1498` |
| Winner-count clamp in the code | `halvings` is clamped at 1,023, so the count stops at **1,024** | `src/lottery.cpp:1357` |
| One account, one win | Today’s sample does not put an id back, so one payout script wins at most once. Keep that. “Each seat drawn on its own” means the verified/unverified mix can differ across seats. It does not mean one account is paid twice | `src/lottery.cpp:1394` |

The even split is integer xferons. `total / winners` each, and the remainder
xferons go to the first winners (`src/lottery.cpp:1421`). That remainder is
the dust floor in the code: **1 xferon**. It is not 1 XFER.

With one more winner every year and no other cap:

| Year | Block subsidy | Winners | Each, xferons | Each, XFER |
| --- | ---: | ---: | ---: | ---: |
| 5 | 312.5 XFER | 5 | 6,250,000,000 exactly | 62.5 |
| 8 | 39.0625 XFER | 8 | 488,281,250 exactly | 4.8828125 |
| 9 | 19.53125 XFER | 9 | 217,013,888, plus 8 xferons on the first seats | 2.17013888 |
| 10 | 9.765625 XFER | 10 | 97,656,250 exactly | **0.9765625, under 1 XFER** |
| 35 | 29 xferons | 35 | 0, remainder 29 | 29 seats get 1 xferon, 6 seats get nothing |

**Proposed cap: 8 winners in a block.**

`winnerCount = min(year number, 8, eligible accounts)`.

Year 8 is the last year where an unverified winner’s 25% is still at least
1 XFER: 4.8828125 × 0.25 = **1.220703125 XFER**. Year 9’s unverified 25%
is 0.54253472 XFER. Year 10’s full share is already under 1 XFER, so adding
a 9th and 10th winner is slicing dust. Eight is also far inside the 1,024
seat list, so the encoding cap is not what binds.

The cap does not change how many coins the block creates. It changes how
many ways the block prize is cut. After year 8 the prize keeps halving and
the count stays at 8, so a verified share in year 10 is 9.765625 / 8 =
**1.220703125 XFER**, and in year 11 it falls to **0.6103515625 XFER**.
That later drop is the halving doing its job. The cap’s job is to stop the
winner count from growing into it.

Two scarcity rules that the code does not do today, both proposed with the
fork:

- If fewer than `winnerCount` distinct accounts are eligible, the empty
  seats are not folded onto the accounts that showed up. Those shares are
  destroyed. Today’s code pays the whole subsidy to however many winners it
  found, so a one-account minute pays the whole block.
- A share that rounds to 0 xferons is destroyed. With the cap of 8 that
  does not happen until the block subsidy itself is under 8 xferons (year
  37, subsidy 7 xferons).

## How a mixed block is paid

The subsidy is split into `winnerCount` equal shares first. Then each share
is paid from the class of the account that won that seat.

Verified weight 10, unverified weight 1, drawn **without replacement** so
the “at most once” rule holds. The class of seat 2 does not have to match
seat 1.

| Unverified share of seats won | Created (paid now or held for a verified winner) | Paid to unverified now | Held for verified winners | Destroyed |
| --- | ---: | ---: | ---: | ---: |
| 0% | 100% | 0 | 0 (verified winners take their own shares) | 0 |
| 25% | 83.75% | 6.25% of the block | 10% of the unverified shares, i.e. 2.5% of the block | 16.25% |
| 50% | 67.5% | 12.5% of the block | 5% of the block | 32.5% |

Created fraction = `1 − 0.65 × (unverified win rate)`. The held 10% is
still created. It is paid to verified winners, so it stays in the supply.
Only the 65% is gone.

Same-block rule, as decided: if this block has one or more verified
winners, they split the 10% from this block’s unverified seats, evenly, in
xferons, remainder to the earliest verified seats in draw order. If it has
none, each unverified seat still pays 25% now, each 10% is added to a pot
written in the coinbase, and the next block that has verified winners
splits that pot across them. An all-unverified block does not pay the pot
to those unverified winners.

Fees stay on the first winner, which is the code today
(`src/lottery.cpp:1543`). The 25/10/65 cut applies to the subsidy share.
Fees are not new supply and are not in the tables. **Unverified:** fee
volume was not measured. If fees ever rival the subsidy, put the same cut
on the fee when the first winner is unverified. That would be part of the
same fork.

Worked year-5 block, subsidy 312.5, five seats, three verified and two
unverified:

| | XFER |
| --- | ---: |
| Each seat’s share | 62.5 |
| Each verified winner, own share | 62.5 |
| Each unverified winner, paid now | 15.625 |
| 10% of the two unverified shares, split across the three verified winners | 12.5 total, 4.1666… each |
| Destroyed | 81.25 |
| Created | 231.25 |

231.25 / 312.5 = 0.74, which is `1 − 0.65 × 2/5`.

If all five seats are unverified: each is paid 15.625 (78.125 total), 31.25
is held for a later verified winner, and 203.125 is destroyed.

A constant unverified rate does **not** change the inflation percentage.
It scales this year’s new coins and last year’s pile by the same factor.
The percentage falls because the block prize halves every year. The burn
decides how large the pile is inside the 5.26 billion gross. The annual
halving is what makes the pile stop growing quickly. That is the scarcity
decision. The burn is the bot tax on top of it.

If the quarter-seat cap is full and verified accounts fill the other three
quarters, a seat’s chance of being unverified is
`0.25 / (0.75×10 + 0.25) = 1/31`, about **3.23%**, not 25% or 50%. The
25% and 50% columns below are the cases where that cap does not bind
(unverified accounts are numerous, but not held to a quarter of the list).
With the cap binding, expected supply is about **97.9%** of gross, near
**5.15 billion** XFER (`1 − 0.65/31` times the lifetime). Scarcity in the
recommended operating case comes from the one-year clock.

## Supply by year

Supply is coins created from height 1 through the last block of that chain
year. Inflation is coins created during the year divided by coins that
existed at the start of the year. Year 1 has no percentage. The burn
columns assume that unverified win rate on every seat from the first paid
block. They are `gross × 0.8375` and `gross × 0.675`.

| Year | Last height | Subsidy | Winners | Each | Created this year | Supply, 0% unverified | Inflation | Supply, 25% unverified | Supply, 50% unverified |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 525,599 | 5,000 | 1 | 5,000 | 2,627,995,000 | 2,627,995,000 | — | 2,200,945,812.5 | 1,773,896,625 |
| 2 | 1,051,199 | 2,500 | 2 | 1,250 | 1,314,000,000 | 3,941,995,000 | 50.00% | 3,301,420,812.5 | 2,660,846,625 |
| 3 | 1,576,799 | 1,250 | 3 | 416.66666666 | 657,000,000 | 4,598,995,000 | 16.67% | 3,851,658,312.5 | 3,104,321,625 |
| 4 | 2,102,399 | 625 | 4 | 156.25 | 328,500,000 | 4,927,495,000 | 7.14% | 4,126,777,062.5 | 3,326,059,125 |
| 5 | 2,627,999 | 312.5 | 5 | 62.5 | 164,250,000 | 5,091,745,000 | 3.33% | 4,264,336,437.5 | 3,436,927,875 |
| 6 | 3,153,599 | 156.25 | 6 | 26.04166667 | 82,125,000 | 5,173,870,000 | 1.61% | 4,333,116,125 | 3,492,362,250 |
| 7 | 3,679,199 | 78.125 | 7 | 11.16071429 | 41,062,500 | 5,214,932,500 | 0.79% | 4,367,505,968.75 | 3,520,079,437.5 |
| 8 | 4,204,799 | 39.0625 | 8 | 4.8828125 | 20,531,250 | 5,235,463,750 | 0.39% | 4,384,700,890.625 | 3,533,938,031.25 |
| 9 | 4,730,399 | 19.53125 | 9 | 2.17013889 | 10,265,625 | 5,245,729,375 | 0.20% | 4,393,298,351.5625 | 3,540,867,328.125 |
| 10 | 5,255,999 | 9.765625 | 10 | 0.9765625 | 5,132,812.5 | 5,250,862,187.5 | 0.10% | 4,397,597,082.03125 | 3,544,331,976.5625 |
| End | 20,498,400 | 0 | — | — | — | 5,255,994,999.931672 | — | 4,401,895,812.442776 | 3,547,796,624.953879 |

By the end of year 5 the gross pile is **5.092 billion** of the **5.256
billion** lifetime. Almost all of the new supply is minted in the first
five years. That is the scarcity shape: a large first year, then a prize
that is already 312.5 XFER in year 5 and keeps halving.

The same heights on the code’s 2,100,000 clock, for scale:

| Through height | This plan, 0% unverified | Code today |
| ---: | ---: | ---: |
| 525,599 (end of year 1) | 2,627,995,000 | 2,627,995,000 |
| 2,102,399 (end of year 4) | 4,927,495,000 | 10,505,995,000 |
| 2,627,999 (end of year 5) | 5,091,745,000 | 11,819,995,000 |
| Lifetime | 5,255,994,999.931672 | 20,999,994,999.727 |

```mermaid
xychart-beta
    title "Supply under the one-year clock, billion XFER"
    x-axis "chain year" [0, 1, 2, 3, 4, 5, 8, 10, 20]
    y-axis "billion XFER" 0 --> 6
    line "0% unverified wins" [0, 2.628, 3.942, 4.599, 4.927, 5.092, 5.235, 5.251, 5.256]
    line "25% unverified wins" [0, 2.201, 3.301, 3.852, 4.127, 4.264, 4.385, 4.398, 4.402]
    line "50% unverified wins" [0, 1.774, 2.661, 3.104, 3.326, 3.437, 3.534, 3.544, 3.548]
```

```mermaid
xychart-beta
    title "Yearly inflation percent on the one-year clock"
    x-axis "chain year" [2, 3, 4, 5, 6, 7, 8, 10]
    y-axis "percent" 0 --> 50
    line "one-year clock" [50.00, 16.67, 7.14, 3.33, 1.61, 0.79, 0.39, 0.10]
```

The inflation chart is the same at 0%, 25%, and 50% unverified wins. Those
rates change the height of the supply chart, not this percentage.

Destroyed over the whole life, if the rate holds from the first paid block:

| Unverified wins | Created | Destroyed |
| --- | ---: | ---: |
| 0% | 5,255,994,999.931672 | 0 |
| 25% | 4,401,895,812.442776 | 854,099,187.488896 |
| 50% | 3,547,796,624.953879 | 1,708,198,374.977794 |
| About 3.23% (quarter-seat cap full, verified weight 10 on the other seats) | about 5,145,788,653 | about 110,206,347 |

Coins already created (the 624,345,000 estimate) were paid at 100%. A
from-the-first-block burn column pretends a slice of them was destroyed.
It was not. The gap is at most `0.65 × unverified rate × 624,345,000`
XFER, about 101 million at 25% unverified and about 203 million at 50%.
Small next to the billions still ahead, and only if the burn is imagined
backward onto coins that are already out.

## Bot guards

Unchanged from the previous decision, restated against this clock.

A bot cannot write mainnet or testnet blocks. Only the seed does
(`src/lottery.cpp:672`). What a bot can take is seats and the prize.

| Guard | Rule | Where it lives | Fork? |
| --- | --- | --- | --- |
| 10× weight | A verified account is drawn ten times as often as an unverified one. Each seat is its own draw, without replacement | Consensus. The class has to be in the stamp, or peers cannot replay the draw. Today the stamp signs id and handle only (`src/lottery.cpp:495`) | **Yes.** Same activation height |
| One account, one seat | Already true in memory for a live handle (`src/lottery.cpp:1104`). Add the same check on the handles committed in the block, and do not pay one account twice | Memory today. Consensus after activation. The numeric user id is sent as 0 (`src/lottery.cpp:1014`), so this is one handle, not one human | **Yes** for the consensus check |
| Unverified ≤ 1/4 of seats | Verified accounts are seated first. Unverified seats ≤ verified seats / 3, so they stay at or under a quarter of the committed list, and never over 256 of the 1,024 | Consensus, so a bad seed cannot skip it | **Yes** |
| 30 days and 10 followers | The seed refuses to stamp a younger or smaller unverified account. A starting bar. Bought aged accounts still pass | Seed only. Today’s lookup asks for `verified,verified_type` and nothing else (`src/xlookup.cpp:236`) | **No** |
| 25 / 10 / 65 | The pay rule above. Today any payout under the full subsidy is invalid (`src/lottery.cpp:1652`) | Consensus | **Yes** |
| Pot in the coinbase | The waiting 10% is an amount every node can recompute | Consensus | **Yes** |
| Winner cap of 8 | `min(year, 8, eligible accounts)` | Consensus. The code’s clamp is 1,024, which is too high for an annual winner step | **Yes** |

Age and follower minimums can be raised later without a fork. The pay math,
the 525,600 interval, the winner cap, the weight, the seat cap, and the
unique-handle check cannot.

Opening the list without this fork pays ordinary accounts the full 5,000,
because peers accept any list the seed signed
(`src/lottery.cpp:1611`). Wallet policy also refuses to heartbeat when the
session is not verified (`src/lottery.cpp:1166`,
`src/net_processing.cpp:3008`). Both have to change at the activation
height, not before.

## What has to be a fork, and in what order

One activation height, and the new rules apply to that block and every
block after it:

- `halvings = floor(height / 525,600)` instead of `floor(height / 2,100,000)`
- winner count = `min(year number, 8, eligible accounts)`, with empty seats
  burned rather than paid to the others
- coinbase may create less than the gross subsidy; the missing amount is
  the 65% burn plus any pot still waiting
- the stamp carries a class; peers check the weight, the even split, the
  25/10/65 amounts, unique handles, the quarter-seat cap, and the pot
- before that height, today’s checks stay as they are, including “outputs
  cover the full subsidy”

The code’s 2,100,000 halving does not get to fire if this activation is
before 525,600. After activation, height 2,100,000 is just another year-4
block.

Order:

1. This note. No parameter changes.
2. Implement later. Regtest’s interval is 150 (`src/chainparams.cpp:526`),
   which is where a halving and the mixed payout can be watched in tests.
   Testnet still has interval 2,100,000 (`src/chainparams.cpp:305`). Give
   testnet its own low activation height so it does not have to wait out
   525,600 mainnet blocks to see the rule.
3. Ship wallets that enforce the new rules only at and after the activation
   height.
4. Pick the mainnet height after testnet looks right. Floor: 20,160 blocks
   after the release. Ceiling: **525,599**, so block 525,600 is already
   under the new rule. On the 8 December estimate the tip is 124,869, so
   the window is open and it closes at the anniversary.
5. At that same height, and not before, the seed starts stamping ordinary
   accounts that pass the age and follower bar, and labels verified accounts
   in the new stamp.

## What could not be verified

- The live tip. **624,345,000 XFER at height 124,869** is the schedule at
  2026-12-08 00:25:00 UTC if no slot was missed. No explorer was queried
  and the seed was not contacted.
- Whether the seed’s X API access can read account age and follower counts.
  The code only requests `verified,verified_type`.
- How many verified accounts will run a node, and what share of seats
  unverified accounts will actually win. The 0%, 25%, and 50% columns are
  assumptions. The 3.23% figure is what the weights and the quarter-seat
  cap imply when that cap is full, not a measurement.
- A price or a hosting cost. This note does not claim that farming is
  unprofitable in money. At a 5,000 XFER block, one unverified win pays
  1,250 XFER. After the first halving that immediate pay is 312.5 XFER per
  unverified seat (25% of 1,250). In year 5 it is 15.625 XFER.
