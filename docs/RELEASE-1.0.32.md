# X Coin 1.0.32

Heavy wallet. The open-lottery rules below are consensus. Every node must upgrade before block 149,624.

## Wallet

Options has a color theme: Default, Light, Nifty Theme, Red & Black, Dracula, Nord, Solarized Dark, Gruvbox Dark, and Ocean Blue. The new colors are applied after the wallet restarts. The sidebar sections WALLET, ASSETS, REWARDS, NODE, and ADVANCED start open. The Default theme keeps the base sidebar width. The wallet reopens the last page.

## Open lottery

The new rules turn on together. Mainnet activation is block 149,624, which is 2026-12-25 05:00 UTC on the slot clock. Testnet activation is block 10,080. Regtest activation is block 120.

From that height, an X account at least 30 days old with at least 10 followers can join. Age and follower count are checked when the seed stamps the account. Each account has one seat. A verified account always gets a seat. Unverified seats are at most one quarter of the seats.

An unverified win pays 25% of that share now (`share / 4`). The 10% (`share / 10`) is paid to a verified winner in the same block when there is one, and is otherwise carried in the pot. The burn is 65% plus any rounding leftovers (`share - share/4 - share/10`). Those xferons are not minted. A verified win pays its full share. Fees stay on the first winner and are not part of that split.

Halvings count from block 0 (`height / interval`). After activation the interval is 1,051,200 blocks on main and test, so the first halving is block 1,051,200 (2,500 XFER). The subsidy is 1 xferon at block 40,996,799 and 0 after that block. Regtest keeps a 150-block interval. The mainnet max supply, the sum of those subsidies, is 10,511,994,999.863344 XFER. It replaces 20,999,994,999.727. After activation the block weight cap is 32,000,000.

Package with `package-xcoin-1.0.32.yml`.
