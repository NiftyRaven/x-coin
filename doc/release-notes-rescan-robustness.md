Wallet rescan
-------------

- A start-up rescan (`-rescan`, `-zapwallettxes`, or catching up after the wallet was away) that cannot read a
  block no longer marks the wallet as up to date: the wallet's best block stays before that block, so the next
  start scans from there again, and the start-up warns with the block's height (upstream #1082). A shutdown
  during the rescan leaves it the same way instead of marking the unscanned blocks as done.
- `rescanblockchain` names the block it failed at, and says so when it stopped because the node is shutting down.
- In Qt, Help, Debug window, Wallet Repair, "Rescan blockchain files" now runs `rescanblockchain` in place instead of restarting the wallet with `-rescan` (the restart raced with the
  start-up, which is what #1082 reported). The result shows in the console.

Electrum and ElectrumX need no counterpart.
