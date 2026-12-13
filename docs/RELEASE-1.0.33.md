# X Coin 1.0.33

Lottery join and docs update.

## Lottery join

`registeractivenode` accepts an unverified Sign in with X session once the open-lottery rules are active, when that account is at least 30 days old and has at least 10 followers. Before block 149,624 the same call still refuses an unverified session. Mainnet activation is block 149,624. Testnet activation is block 10,080. Regtest activation is block 120. The unverified-seat quarter and the line are unchanged. This is not a consensus change.

## Docs

The docs state the lottery rule before block 149,624 and from block 149,624. From block 149,624, `registeractivenode` accepts an eligible unverified account.

Package with `package-xcoin-1.0.33.yml`.
