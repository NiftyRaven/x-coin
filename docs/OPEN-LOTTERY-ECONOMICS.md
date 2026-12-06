# Opening the X Coin lottery

Design note only. It does not change consensus, chain parameters, validation,
the lottery producer, or peer-to-peer code. Figures that come from the code
are cited as `file:line`. Figures in the tables are the result of applying
that code’s formula. Anything that could not be checked against a live chain
or against X’s API is marked **Unverified**.

## The plan, in plain language

Open the drawing to any real X account, and do it in one step with the pay
cut. A verified winner (blue, business, or government check) is paid their
whole prize. An unverified winner is paid a quarter of their prize. A tenth
of that prize is held and paid to the next verified winner. The other 65% is
destroyed by never creating it.

Cut the wait between subsidy cuts in half. The prize today stays at 5,000
XFER for about four years, then halves. Under this plan it halves about every
two years. That is what “twice as many halvings” means here: the same style
of cut, on a clock that runs twice as fast. The subsidy is
`(5000 * COIN) >> halvings` (`src/validation.cpp:1368`). That value is already
0 on the 39th shift, so the prize hits zero after 39 cuts and there are 39
paid eras (shifts 0 through 38). The faster clock does not add cuts. It
finishes those 39 cuts in about 78 years instead of about 156, and the
lifetime pile ends near **10.50 billion XFER** instead of **21.00 billion**.

Keep the number of winners on the old, slower clock. Today the winner count
uses the same interval as the subsidy (`src/lottery.cpp:1350`). If that link
is left in place, the faster clock also splits each block among more people
sooner. Leave the winner steps where they are (one winner until height
2,100,000, then two, and so on).

Bots cannot take over block production. On mainnet and testnet only the seed
writes blocks (`src/lottery.cpp:672`). What a bot can take is the money. Stop
that with four guards:

1. The seed admits an unverified account only if that X account is at least
   30 days old and has at least 10 followers. Those two numbers are a starting
   bar. The seed can raise them later without another chain change.
2. One X account, one slot in the drawing. The node already keeps it that way
   in memory. Make it a chain rule too.
3. Verified accounts are drawn 10 times as often as unverified ones.
4. Unverified accounts may fill at most a quarter of the list that goes into
   a block. The block list holds at most 1,024 accounts today
   (`src/lottery.cpp:1498`). Without a reserved share, a wave of bots fills
   that list.

The pay rule, the faster subsidy clock, the separate winner clock, the draw
weights, the one-account rule, and the quarter-list cap are chain rules. They
need a **hard fork**: every wallet upgrades, and the new rules turn on at one
chosen block, the activation height. Old wallets reject blocks from that
height on. Checking age and followers stays on the seed, which already asks X
who is verified. That part does not need a fork.

Do not open the drawing before that block. The chain today checks that the
seed signed the list. It does not itself look up the blue check. If the seed
starts stamping ordinary accounts while the prize is still “pay the full
subsidy, equally,” those accounts are paid in full and existing wallets
accept the block.

Rollout order:

1. Agree this note.
2. Implement on a later change, with tests. Regtest already halves every 150
   blocks (`src/chainparams.cpp:526`), so a halving and the pay split can be
   watched there. Testnet uses the same 2,100,000-block clock as mainnet
   (`src/chainparams.cpp:305`), so a testnet soak will not reach a halving
   quickly.
3. Run the new rules on testnet first, with a low activation height.
4. Ship wallets that understand both the old rules and the new rules.
5. Pick a mainnet activation height at least 14 days of blocks (20,160)
   after that software is published, and **before height 1,050,000**. On the
   schedule below, height 1,050,000 is about 10 September 2028. Switching
   after that height misses the first early cut, and more of the 21 billion
   path is already locked in.
6. At that same height, the seed starts stamping ordinary accounts that pass
   the age and follower bar, and starts labeling verified accounts. Not before.

**Unverified:** nobody read a live block tip for this note. There is no
public explorer in the tree. The “coins so far” number below assumes every
minute since genesis produced a block.

## What the chain does today

XFER is paid once a minute to lottery winners drawn from online nodes. There
is no mining. The seed writes the block and pays the winners.

| Fact | Value | Where |
| --- | --- | --- |
| Unit | 1 XFER = 100,000,000 xferons | `src/amount.h:12`, `src/amount.h:15` |
| Block time | 60 seconds. Height `h` is genesis slot + `h` | `src/lottery.h:58`, `src/lottery.cpp:1300` |
| Mainnet spacing constant | 1 × 60 seconds | `src/chainparams.cpp:148` |
| Block subsidy | 0 at height 0. From height 1: 5,000 XFER, halved by integer right-shift | `src/validation.cpp:1354` |
| Halving interval, main and test | 2,100,000 blocks (comment: about 4 years) | `src/chainparams.cpp:138`, `src/chainparams.cpp:305` |
| Halving interval, regtest | 150 blocks | `src/chainparams.cpp:526` |
| Shift safety cap | Subsidy forced to 0 when the shift count is 64 or more. 5,000 XFER is already 0 at shift 39 | `src/validation.cpp:1365` |
| Sanity cap `MAX_MONEY` | 21,000,000,000 XFER. This is a validity check, not the minted total | `src/amount.h:18`, `src/amount.h:25` |
| Spendable lifetime, current formula | 20,999,994,999.727 XFER | `src/amount.h:21` |
| Winners per block | `1 + floor(height / interval)`. One winner until the first halving | `src/lottery.h:42`, `src/lottery.cpp:1350` |
| Mainnet genesis time | `1789197360` = 2026-09-12 07:16:00 UTC (03:16 America/New_York). Coinbase amount in the genesis transaction is 5,000 XFER | `src/chainparams.cpp:204`, `src/chainparams.cpp:208` |
| Genesis coins | Not added to the spendable set | `src/validation.cpp:2462` |
| Who may write main/test blocks | The seed only | `src/lottery.cpp:672` |
| Real-time pace on main | At most one block per wall-clock minute | `src/lottery.cpp:1842` |
| Catch-up pace on main | At least 2,000 ms between blocks while behind the clock | `src/lottery.h:64`, `src/lottery.cpp:1838` |

`GetBlockSubsidy` (`src/validation.cpp:1354`):

- height under 1 returns 0
- `halvings = height / nSubsidyHalvingInterval` (integer division)
- 64 or more halvings returns 0
- otherwise `subsidy = (5000 * COIN) >> halvings`

Recomputing that sum for mainnet (2,100,000 blocks per era, height 0 unpaid,
eras 0 through 38) matches the comment in `src/amount.h:22`:
**20,999,994,999.727 XFER**. The sampled check in `src/test/main_tests.cpp`
steps by 1,000 heights and is not this total.

The same sum with the interval cut to 1,050,000 is **10,499,994,999.8635 XFER**.
That number is not in the code. It is the model for schedule B.

### Halving schedule as written

Era `e` is the blocks whose `floor(height / 2,100,000)` equals `e`.
Subsidy is `5000 / 2^e` XFER, in integer xferons. Winner count is `e + 1`
while the two clocks stay tied. Era 0 has 2,099,999 paid blocks because
height 0 pays nothing. Later eras have 2,100,000 blocks. Subsidy hits 0 at
height 81,900,000 (era 39).

| Era | Heights | Subsidy (XFER) | Winners | Coins created in the era |
| --- | ---: | ---: | ---: | ---: |
| 0 | 1 – 2,099,999 | 5,000 | 1 | 10,499,995,000 |
| 1 | 2,100,000 – 4,199,999 | 2,500 | 2 | 5,250,000,000 |
| 2 | 4,200,000 – 6,299,999 | 1,250 | 3 | 2,625,000,000 |
| 3 | 6,300,000 – 8,399,999 | 625 | 4 | 1,312,500,000 |
| 4 | 8,400,000 – 10,499,999 | 312.5 | 5 | 656,250,000 |
| 5 | 10,500,000 – 12,599,999 | 156.25 | 6 | 328,125,000 |
| 6 | 12,600,000 – 14,699,999 | 78.125 | 7 | 164,062,500 |
| 7 | 14,700,000 – 16,799,999 | 39.0625 | 8 | 82,031,250 |
| 8–38 | continues | halves each era | +1 each era | shrinks to dust |
| 39+ | from 81,900,000 | 0 | still increases until the code caps the count at 1,024 | 0 |

The winner-count cap is `halvings` clamped at 1,023, then plus one
(`src/lottery.cpp:1357`), so the count stops growing at 1,024. By then the
subsidy has been 0 for a long time. Each winner’s share of a block is
`subsidy / winnerCount`, with leftover xferons going to the first winners
(`src/lottery.cpp:1421`). Fees are added entirely to the first winner
(`src/lottery.cpp:1543`, checked at `src/lottery.cpp:1667`). Fees are other
people’s coins moving, not new supply. The tables below ignore fees.

On the schedule (every slot filled):

| Event | Height | UTC |
| --- | ---: | --- |
| Genesis | 0 | 2026-09-12 07:16 |
| First halving, current interval | 2,100,000 | 2030-09-09 15:16 |
| Subsidy reaches 0, current interval | 81,900,000 | 2182-06-01 07:16 |
| First halving, interval cut in half | 1,050,000 | 2028-09-10 11:16 |
| Subsidy reaches 0, interval cut in half | 40,950,000 | 2104-07-22 19:16 |

2,100,000 minutes is 1,458.33 days, about 3.995 chain-years of 365 days.
1,050,000 minutes is 729.17 days, about 1.998 chain-years.

## Who can win, and where that rule lives

A winner is drawn like this.

1. A node heartbeats a payout script and an X handle. The node id is
   `Hash160` of that script (`src/lottery.h:36`).
2. The heartbeat is kept for 180 seconds (`src/lottery.h:61`).
3. One handle maps to one live node. A second heartbeat for a live handle
   is refused (`src/lottery.cpp:1104`).
4. The draw takes the ids that were already present when the minute opened
   (`src/lottery.cpp:1193`).
5. The seed is `SHA256(previous block hash || slot)` (`src/lottery.cpp:1362`).
6. Winners are a deterministic sample of that sorted list
   (`src/lottery.cpp:1394`). If the list is smaller than the winner count,
   everyone in the list wins.
7. The seed writes the list into the coinbase as `XHB1`, a stamp per id as
   `XVA1`, and its own block signature as `XSD1`
   (`src/lottery.cpp:1548` through `src/lottery.cpp:1553`).
8. Every node checks that the payouts match that draw and add up to at least
   the full subsidy (`src/lottery.cpp:1652`, called from
   `src/validation.cpp:4347`). A coinbase that pays more than subsidy plus
   fees is rejected (`src/validation.cpp:2803`).

The verified gate is four layers. Only the last one is a chain rule, and it
does not look at X.

| Layer | What it enforces | Fork to change? |
| --- | --- | --- |
| Wallet | The local session must be X-verified before this node heartbeats or calls itself eligible (`src/lottery.cpp:1068`, `src/lottery.cpp:1166`). Official verified means `verified == true`, or `verified_type` of `blue`, `business`, or `government` (`src/xsession.cpp:58`). | No. A wallet update. A custom wallet can still set the bit. |
| Peer policy | A heartbeat with the verified bit clear is ignored (`src/net_processing.cpp:3008`). `Registry::Heartbeat` also returns false when the bit is clear (`src/lottery.cpp:1089`). | No. Peers that do not upgrade keep dropping those heartbeats. The seed’s own list is what gets paid. |
| Seed / attestor | Before it stamps an id, the seed asks X `GET /2/users/by/username?user.fields=verified,verified_type` and stamps only an official verified account (`src/xlookup.cpp:236`, `src/lottery.cpp:760`). The stamp signs the payout id and the handle. It does not sign a verified bit (`src/lottery.cpp:495`). | No, for who gets a stamp. The seed is the policy. A stolen attestor key can stamp anyone. That trust already exists. |
| Consensus | On main and test, every id in `XHB1` must have a valid `XVA1` stamp from the baked attestor key, and the block must carry the seed’s `XSD1` signature (`src/lottery.cpp:1611`, `src/lottery.cpp:863`). The prize must be split equally across the drawn winners and the outputs must cover the full subsidy (`src/lottery.cpp:1652`). | **Yes**, for any change to the prize, the split, the halving interval, the draw weights, or a cap peers must enforce. |

`RequireXAttestation` is on for main and test because those networks have a
baked attestor key, and off for regtest because regtest mines on demand
(`src/lottery.cpp:467`).

The in-memory set drops the oldest heartbeat after 4,096 nodes
(`src/lottery.h:65`, `src/lottery.cpp:1131`). The coinbase parsers reject a
list longer than 1,024 (`src/lottery.cpp:843`, `src/lottery.cpp:879`,
`src/lottery.cpp:1498`). A block whose eligible set is larger than 1,024
cannot be committed with today’s rules. The numeric X user id is sent as 0
on the wire (`src/lottery.cpp:1014`, `src/net_processing.cpp:1869`), so the
chain cannot currently tell two handles that belong to one person apart.

## Coins issued so far (estimate)

**Unverified.** This is the schedule height if every slot from genesis
through 2026-12-06 08:04:00 UTC was filled and the chain is caught up to the
wall clock.

```
height = floor((1,796,544,240 − 1,789,197,360) / 60) = 122,448
```

Height 122,448 is still in era 0, so every paid block is 5,000 XFER:

```
122,448 × 5,000 = 612,240,000 XFER
```

That is about **2.92%** of the 20,999,994,999.727 lifetime total. About
1,977,552 blocks remain before the first halving on today’s clock (about
1,373 days, schedule date 2030-09-09). About 927,552 blocks remain before
height 1,050,000 (about 644 days, schedule date 2028-09-10).

If the producer started late or is still catching up, the live height is
lower and fewer coins exist. Catch-up is paced at one block every 2 seconds
(`src/lottery.h:64`), so a long outage does get repaired, but this note did
not observe the tip. Coins already created stay created. A later fork does
not claw them back. Because 612 million is small next to the billions still
ahead, switching before height 1,050,000 captures almost the whole supply
cut. The 612,240,000 XFER were paid at 100%. A from-genesis burn model
pretends some of them were burned. They were not. The yearly tables are the
from-genesis designs. The gap versus “burn starts at the activation height”
is at most a few hundred million XFER, which is the unburned part of this
estimate.

## The two clocks and the 25 / 10 / 65 split

**Schedule A.** Today’s interval, 2,100,000. Full subsidy is created and paid.

**Schedule B.** Interval 1,050,000 from the first paid block. Same 5,000 XFER
start, same right-shift, same 39 paid eras, each era half as long. Winner
count in the “if we only edit one constant” reading also steps twice as
often. The recommendation is to stop that coupling. Supply does not depend
on the winner count. The per-person prize does.

**The split.** Of each unverified winner’s share of the subsidy:

- 25% is paid to that winner now
- 10% goes to the snowball and is paid to a verified winner (still created)
- 65% is never created

A verified winner’s share is created and paid in full. Let `f` be the share
of winner slots that are verified. Assumed values: 100%, 50%, 20%. These are
assumptions, not measurements.

| | Created and eventually paid | Paid immediately | Snowball (delayed, still supply) | Never created |
| --- | ---: | ---: | ---: | ---: |
| Formula | `0.35 + 0.65 f` | `0.25 + 0.75 f` | `0.10 (1 − f)` | `0.65 (1 − f)` |
| `f = 100%` | 100% | 100% | 0 | 0 |
| `f = 50%` | 67.5% | 62.5% | 5% | 32.5% |
| `f = 20%` | 48% | 40% | 8% | 52% |

At one winner and a 5,000 XFER subsidy, an unverified win pays **1,250** now,
holds **500** for the next verified winner, and never creates **3,250**. A
verified win pays **5,000**. Expected creation per block is
`5000 × (0.35 + 0.65 f)`.

When `f` is constant from the first paid block, the yearly **inflation
percentage matches the parent schedule**. Burning a fixed share shrinks this
year’s new coins and last year’s pile by the same factor, so the percentage
is unchanged. The percentage falls when the subsidy is cut. The burn decides
how large the pile is. The halving clock decides how fast the percentage
comes down. The owner’s two goals need both.

Worked expectation at 5,000 XFER, one winner, constant `f`:

| Verified share of wins | New XFER created per block | Per day (1,440 blocks) | Per 365-day chain year |
| --- | ---: | ---: | ---: |
| 100% (today) | 5,000 | 7,200,000 | 2,628,000,000 |
| 50% | 3,375 | 4,860,000 | 1,773,900,000 |
| 20% | 2,400 | 3,456,000 | 1,261,440,000 |

Chain year means 525,600 blocks (365 × 1,440), not a calendar year with a
leap day. Year `N` ends at height `N × 525,600`. Year 1 ends 2027-09-12
07:16 UTC on this schedule. Tables round to the nearest XFER. Lifetime
totals are exact for the gross schedules and exact products for the splits
(per-block remainder dust is ignored in the split columns).

Snowball rules recommended with the fork:

- If the block has a verified winner, that winner (the first one in draw
  order) is paid this block’s snowball on top of their full share.
- If the block has none, the pot balance is written into the coinbase so
  every node agrees, and the next verified winner is paid it.
- If 1,440 blocks pass with no verified winner, the pot is destroyed. That
  stops a farm from building a jackpot and then qualifying one account to
  collect it.
- In xferons, floor the 25% and the 10%. The destroyed part is whatever is
  left of that share, so the three pieces sum to the share.
- Apply 25/10/65 to the subsidy only. Leave fees on the first winner, which
  is today’s rule. Fee volume was not measured. If fees ever become large
  next to the subsidy, put the same split on the fee add-on when the first
  winner is unverified. That would be part of the same fork.

Destroy coins by not creating them. Paying a burn address would add a UTXO
that can never be spent. The chain already has a global burn address
(`src/chainparams.cpp:273`); the lottery burn should not use it.

## Yearly supply and inflation

Inflation for year `N` is coins created during that year divided by coins
that existed at the start of the year. Year 1 has no percentage: the pile
starts at zero. Schedule A and schedule B are identical through height
1,049,999, because both are still paying 5,000 XFER. They separate at height
1,050,000, inside chain year 2 (1,200 blocks of year 2 are already at 2,500
on schedule B).

### Gross schedules (every winner paid in full, which is also `f = 100%`)

| Year | Height | A supply | A new | A inflation | B supply | B new | B inflation |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 525,600 | 2,628,000,000 | 2,628,000,000 | — | 2,628,000,000 | 2,628,000,000 | — |
| 2 | 1,051,200 | 5,256,000,000 | 2,628,000,000 | 100.00% | 5,252,997,500 | 2,624,997,500 | 99.89% |
| 3 | 1,576,800 | 7,884,000,000 | 2,628,000,000 | 50.00% | 6,566,997,500 | 1,314,000,000 | 25.01% |
| 4 | 2,102,400 | 10,505,997,500 | 2,621,997,500 | 33.26% | 7,877,996,250 | 1,310,998,750 | 19.96% |
| 5 | 2,628,000 | 11,819,997,500 | 1,314,000,000 | 12.51% | 8,534,996,250 | 657,000,000 | 8.34% |
| 6 | 3,153,600 | 13,133,997,500 | 1,314,000,000 | 11.12% | 9,189,745,625 | 654,749,375 | 7.67% |
| 7 | 3,679,200 | 14,447,997,500 | 1,314,000,000 | 10.00% | 9,518,245,625 | 328,500,000 | 3.57% |
| 8 | 4,204,800 | 15,755,996,250 | 1,307,998,750 | 9.05% | 9,845,245,312 | 326,999,688 | 3.44% |
| 9 | 4,730,400 | 16,412,996,250 | 657,000,000 | 4.17% | 10,009,495,312 | 164,250,000 | 1.67% |
| 10 | 5,256,000 | 17,069,996,250 | 657,000,000 | 4.00% | 10,172,807,656 | 163,312,344 | 1.63% |
| 11 | 5,781,600 | 17,726,996,250 | 657,000,000 | 3.85% | 10,254,932,656 | 82,125,000 | 0.81% |
| 12 | 6,307,200 | 18,379,495,625 | 652,499,375 | 3.68% | 10,336,495,078 | 81,562,422 | 0.80% |
| 13 | 6,832,800 | 18,707,995,625 | 328,500,000 | 1.79% | 10,377,557,578 | 41,062,500 | 0.40% |
| 14 | 7,358,400 | 19,036,495,625 | 328,500,000 | 1.76% | 10,418,291,914 | 40,734,336 | 0.39% |
| 15 | 7,884,000 | 19,364,995,625 | 328,500,000 | 1.73% | 10,438,823,164 | 20,531,250 | 0.20% |
| 16 | 8,409,600 | 19,690,495,312 | 325,499,688 | 1.68% | 10,459,166,895 | 20,343,730 | 0.19% |
| 17 | 8,935,200 | 19,854,745,312 | 164,250,000 | 0.83% | 10,469,432,520 | 10,265,625 | 0.10% |
| 18 | 9,460,800 | 20,018,995,312 | 164,250,000 | 0.83% | 10,479,592,666 | 10,160,146 | 0.10% |
| 19 | 9,986,400 | 20,183,245,312 | 164,250,000 | 0.82% | 10,484,725,479 | 5,132,812 | 0.05% |
| 20 | 10,512,000 | 20,345,620,156 | 162,374,844 | 0.80% | 10,489,799,692 | 5,074,214 | 0.05% |
| End | 81,900,000 / 40,950,000 | 20,999,994,999.727 | | | 10,499,994,999.8635 | | |

The first cut that a person feels is chain year 3: inflation about 50% on
today’s clock, about 25% if the interval is halved. Year 2 is still about a
doubling on both clocks, because the early halving lands at the end of that
year.

### Same clocks with the 25 / 10 / 65 split

Supply at each year if that verified share holds for every block from
genesis. Inflation percentages are the A or B column above. They do not
change with `f`.

| Year | A 100% | A 50% | A 20% | B 100% | B 50% | B 20% |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 2,628,000,000 | 1,773,900,000 | 1,261,440,000 | 2,628,000,000 | 1,773,900,000 | 1,261,440,000 |
| 2 | 5,256,000,000 | 3,547,800,000 | 2,522,880,000 | 5,252,997,500 | 3,545,773,312 | 2,521,438,800 |
| 3 | 7,884,000,000 | 5,321,700,000 | 3,784,320,000 | 6,566,997,500 | 4,432,723,312 | 3,152,158,800 |
| 4 | 10,505,997,500 | 7,091,548,312 | 5,042,878,800 | 7,877,996,250 | 5,317,647,469 | 3,781,438,200 |
| 5 | 11,819,997,500 | 7,978,498,313 | 5,673,598,800 | 8,534,996,250 | 5,761,122,469 | 4,096,798,200 |
| 6 | 13,133,997,500 | 8,865,448,312 | 6,304,318,800 | 9,189,745,625 | 6,203,078,297 | 4,411,077,900 |
| 7 | 14,447,997,500 | 9,752,398,312 | 6,935,038,800 | 9,518,245,625 | 6,424,815,797 | 4,568,757,900 |
| 8 | 15,755,996,250 | 10,635,297,469 | 7,562,878,200 | 9,845,245,312 | 6,645,540,586 | 4,725,717,750 |
| 10 | 17,069,996,250 | 11,522,247,469 | 8,193,598,200 | 10,172,807,656 | 6,866,645,168 | 4,882,947,675 |
| 12 | 18,379,495,625 | 12,406,159,547 | 8,822,157,900 | 10,336,495,078 | 6,977,134,178 | 4,961,517,638 |
| 16 | 19,690,495,312 | 13,291,084,336 | 9,451,437,750 | 10,459,166,895 | 7,059,937,654 | 5,020,400,109 |
| 20 | 20,345,620,156 | 13,733,293,605 | 9,765,897,675 | 10,489,799,692 | 7,080,614,792 | 5,035,103,852 |
| End | 20,999,994,999.727 | 14,174,996,624.816 | 10,079,997,599.869 | 10,499,994,999.8635 | 7,087,496,624.908 | 5,039,997,599.934 |

Coins created during each of the first eight chain years:

| Year | A any `f` inflation | A 100% new | A 50% new | A 20% new | B inflation | B 100% new | B 50% new | B 20% new |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | — | 2,628,000,000 | 1,773,900,000 | 1,261,440,000 | — | 2,628,000,000 | 1,773,900,000 | 1,261,440,000 |
| 2 | 100% | 2,628,000,000 | 1,773,900,000 | 1,261,440,000 | 99.89% | 2,624,997,500 | 1,771,873,312 | 1,259,998,800 |
| 3 | 50% | 2,628,000,000 | 1,773,900,000 | 1,261,440,000 | 25.01% | 1,314,000,000 | 886,950,000 | 630,720,000 |
| 4 | 33.26% | 2,621,997,500 | 1,769,848,312 | 1,258,558,800 | 19.96% | 1,310,998,750 | 884,924,156 | 629,279,400 |
| 5 | 12.51% | 1,314,000,000 | 886,950,000 | 630,720,000 | 8.34% | 657,000,000 | 443,475,000 | 315,360,000 |
| 6 | 11.12% | 1,314,000,000 | 886,950,000 | 630,720,000 | 7.67% | 654,749,375 | 441,955,828 | 314,279,700 |
| 7 | 10.00% | 1,314,000,000 | 886,950,000 | 630,720,000 | 3.57% | 328,500,000 | 221,737,500 | 157,680,000 |
| 8 | 9.05% | 1,307,998,750 | 882,899,156 | 627,839,400 | 3.44% | 326,999,688 | 220,724,789 | 156,959,850 |

Reading the recommendation off these rows: faster halvings plus a world
where about half of wins are verified ends near **7.09 billion** XFER, and
year-3 inflation is about 25% instead of 50%. The same clock with only 20%
of wins verified ends near **5.04 billion**. Today’s clock with no burn ends
near **21.00 billion**, and year 3 still adds 2.63 billion coins (50% on a
pile that is already 5.26 billion).

```mermaid
xychart-beta
    title "Supply, billion XFER"
    x-axis "chain year" [0, 1, 2, 3, 4, 5, 6, 8, 10, 12, 16, 20]
    y-axis "billion XFER" 0 --> 21
    line "today" [0, 2.628, 5.256, 7.884, 10.506, 11.820, 13.134, 15.756, 17.070, 18.379, 19.690, 20.346]
    line "faster halvings" [0, 2.628, 5.253, 6.567, 7.878, 8.535, 9.190, 9.845, 10.173, 10.336, 10.459, 10.490]
    line "faster, 50% verified" [0, 1.774, 3.546, 4.433, 5.318, 5.761, 6.203, 6.646, 6.867, 6.977, 7.060, 7.081]
    line "faster, 20% verified" [0, 1.261, 2.521, 3.152, 3.781, 4.097, 4.411, 4.726, 4.883, 4.962, 5.020, 5.035]
```

The 50% and 20% lines apply the split from genesis. They are schedule B
times 0.675 and 0.48.

```mermaid
xychart-beta
    title "Yearly inflation percent (unchanged by a constant burn share)"
    x-axis "chain year" [2, 3, 4, 5, 6, 8, 10, 12, 16, 20]
    y-axis "percent" 0 --> 100
    line "today" [100, 50, 33.26, 12.51, 11.12, 9.05, 4.00, 3.68, 1.68, 0.80]
    line "faster halvings" [99.89, 25.01, 19.96, 8.34, 7.67, 3.44, 1.63, 0.80, 0.19, 0.05]
```

### What one winner receives

While the clocks stay tied, era `e` pays `(5000 / 2^e) / (e + 1)` XFER to
each winner before the split. An unverified winner then keeps 25% of that.

| Era | Block subsidy | Winners if clocks stay tied | Each, before split | Unverified keeps |
| --- | ---: | ---: | ---: | ---: |
| 0 | 5,000 | 1 | 5,000 | 1,250 |
| 1 | 2,500 | 2 | 1,250 | 312.5 |
| 2 | 1,250 | 3 | 416.666667 | 104.166667 |
| 3 | 625 | 4 | 156.25 | 39.0625 |
| 4 | 312.5 | 5 | 62.5 | 15.625 |

If the winner clock stays on 2,100,000 while the subsidy interval becomes
1,050,000, there is still one winner through height 2,099,999. The unverified
prize at the first early halving is then 25% of 2,500 = **625 XFER**, not
312.5. That is the decoupling recommended above. Verified winners in that
stretch still receive the whole 2,500.

## Bot resistance

A bot “takes over the chain” only if it can write blocks or outvote the
seed. It cannot. `MayProduceBlock` is true for the seed, and false for
everyone else on main and test (`src/lottery.cpp:672`). The takeover that
matters is economic: many cheap accounts fill the 1,024 list and win the
subsidy.

The draw today is uniform (`src/lottery.cpp:1394`). One always-online node
among `N` eligible nodes wins `1/N` of blocks while there is one winner.
Expected coins per day at a 5,000 XFER subsidy:

| Situation | Expected XFER per day for one bot |
| --- | ---: |
| Full prize, equal draw, 500 in the list | 14,400 |
| 25% prize, equal draw, list full at 1,024 | about 1,758 |
| Guards below, illustration: 100 verified and 400 bots, cap and weight on | about 144 |
| Same guards, illustration: 20 verified and 1,000 bots | about 52 |

The 1,758 row is `0.25 × 5000 / 1024 × 1440`. A quarter prize makes farming
cheaper to attack and still leaves on the order of a thousand XFER a day per
bot while the subsidy is 5,000 and the list is full. Whether that is
profitable in money depends on the price of XFER and the cost of a server.
**Unverified:** this note has no price and no hosting cost, so it does not
claim farming is unprofitable in dollars. The coin math says the pay cut is
not enough on its own.

The illustrations assume a verified draw weight of 10, an unverified weight
of 1, and a list cap of unverified ≤ 25% of the committed list (so
unverified seats ≤ verified seats / 3). Headcounts are assumptions.

| Guard | What it does | Where it lives | Hard fork? |
| --- | --- | --- | --- |
| 25 / 10 / 65 pay | Unverified wins create 35% of that share (25% now, 10% later to a verified winner) and destroy 65%. | Consensus. The coinbase check today requires the full subsidy, split equally (`src/lottery.cpp:1652`). A new stamp class (proposed `XVA2`, or a class byte the attestor signs) tells peers which winners are verified. Peers check the amounts. They still do not call X. | **Yes.** Activation height. |
| Draw weight 10 for verified, 1 for unverified | A verified account is ten times as likely to be drawn as an unverified one. With one winner per block, which is the next several years, this is the lever that actually keeps bots from winning most blocks. A “at most 25% of winners this block” count does nothing useful while the winner count is 1: 25% of 1 rounds to 0. | Consensus, because every node re-runs `SelectWinners` on the committed list. The class bit has to be in the commitment. The seed assigns the class. | **Yes.** Same activation height. |
| Age ≥ 30 days and followers ≥ 10 | The seed refuses to stamp a younger or smaller account. Starting bar, raised later if farms buy aged accounts. Bought accounts still get through. The bar stops a script that creates accounts the same day. | Seed / attestor only. Today’s lookup requests `verified` and `verified_type` and nothing else (`src/xlookup.cpp:237`). `created_at` and follower count would be new fields on that request. | **No.** |
| One slot per X account | Already true in the seed’s memory: one live handle, one payout (`src/lottery.cpp:1104`). Consensus does not check that the handles in `XVA1` are unique. Add that check so a bad seed cannot pay one handle twice. | Memory today. Consensus after activation. It does not stop one person with many accounts. The user id is not on the wire. | **Yes** for the consensus check. The memory rule is already shipping. |
| One slot per node | Already true. The id is the payout script (`src/lottery.h:36`). Many computers with many accounts are many slots. | Already the id rule. | No extra fork. It does not stop farms. |
| Unverified ≤ 25% of the committed list | Of the ids written into the block, unverified ids are at most one quarter. Verified accounts that are actually online get in first. Bots fill only the remaining seats, and only up to that cap. This is the guard that matters before the draw, because the list itself cannot exceed 1,024. | Consensus, so a bad seed cannot skip it. A seed-only cap would work without a fork and would be only as strong as the seed. | **Yes.** Same activation height. |
| Rolling winner cap | At most one unverified winner in any four blocks, once someone wants a count cap while there is still one winner per block. Heavier than the weight plus the list cap. | Consensus, reading the class of recent coinbases. | **Yes**, if used. Not recommended for the first fork. The weight and the list cap cover this. |
| Pot expiry, 1,440 blocks | A snowball with no verified winner for a day is destroyed. | Consensus, with the pot balance in the coinbase. | **Yes.** Same activation height. |
| Do not raise the 1,024 list cap in this fork | A larger list is a larger bot net. Revisit only after the cap and the weights have run. | The 1,024 limit is already consensus (`src/lottery.cpp:1498`). Raising it is its own fork. | Leave it. |

Suggested committed-list build at the seed, also checked by peers after
activation: take verified accounts first, up to 768 seats (three quarters of
1,024). Then fill unverified accounts that passed the age and follower bar,
up to 256 seats, and never more than `floor(verified_count / 3)` when
verified accounts are fewer than 768. Sample inside each class if that class
is larger than its seats. Sampling has to be the same deterministic draw the
chain already uses, so every node agrees.

Empty list: today’s producer skips the block when there are no winners
(`src/lottery.cpp:1893`). Keep that. An empty minute creates no coins.

## What has to be a fork

One activation height gates every consensus change together:

- subsidy interval becomes 1,050,000 at and after that height (before it,
  2,100,000, which is a no-op until height 1,050,000 anyway, because no
  halving has happened)
- winner count keeps using 2,100,000
- coinbase may pay less than the gross subsidy; the missing amount is the
  burn plus any snowball carried forward
- stamp carries a class; peers check 25/10/65, the weight, unique handles,
  the unverified seat cap, and the pot balance
- fees stay on the first winner

Before that height the current checks stay byte-for-byte, including “outputs
cover the full subsidy.”

Age, follower minimum, and “which real X accounts exist” stay on the seed.
They can change later without a fork. Peers will never see those X fields.
They see the class the seed signed. That is the same trust as the blue check
today.

Wallet change in the same release, not a fork by itself: a signed-in account
that is real and not verified must be allowed to heartbeat. Until the
activation height, the seed still refuses to stamp it.

## Rollout

1. This note. No parameter changes.
2. A later implementation. Regtest (interval 150, attestation off unless a
   test turns it on) proves the split, the pot, a halving, and the seat cap.
   Testnet (interval 2,100,000, real seed lookup) soaks the stamp classes
   and the age/follower lookup against live X accounts.
3. Release wallets that enforce the new rules only at and after the
   activation height.
4. Choose the mainnet height after testnet looks right. Floor: 20,160 blocks
   (14 days) after the release is out. Ceiling: **1,049,999**, so the first
   early halving at 1,050,000 actually happens. On the 2026-12-06 schedule
   estimate the tip is 122,448, so this window is open. A 14-day notice from
   that estimate would be height 142,608, which is only a notice example,
   not a chosen height.
5. Open stamping of ordinary accounts at that height, not before.
6. Watch the verified share of wins. If it sits far below 20% because bots
   still pass the bar, raise the age and follower minimums on the seed.
   That does not take a fork. If the list cap and the weight are doing their
   job, most wins stay with verified accounts even when most accounts are
   not verified.

## What could not be verified

- The live tip and the true coins outstanding. **612,240,000 XFER at height
  122,448** is the schedule at 2026-12-06 08:04:00 UTC if no slot was
  missed. No explorer was queried and the seed was not contacted.
- Whether the seed’s X API access can read `created_at` and follower counts.
  The code only requests `verified,verified_type`.
- How many verified accounts will actually run a node, and what share of
  wins will be verified after the gate opens. The 100% / 50% / 20% columns
  are assumptions.
- A dollar price or a hosting cost, so “farming is unprofitable” is not a
  claim this note can make. The coin amounts are above.
- Leap days. Chain years are 365 days of blocks. The UTC dates for the
  halvings are 1,050,000 and 2,100,000 minutes after genesis and do include
  the real calendar.
